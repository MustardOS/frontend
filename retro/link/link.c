#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <common/compat/sdl.h>
#include <common/platform/device.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <common/base/options.h>
#include "../core/runahead.h"
#include "../core/subsystem.h"
#include "../netplay/address.h"
#include "../netplay/netplay.h"
#include "../ui/options.h"
#include "link.h"

typedef struct {
    const char *mode_key;
    const char *mode_off;
    const char *mode_host;
    const char *mode_join;
    const char *port_key;
    const char *address_prefix;
    int address_digits;
    const char *reveal_key;
} link_provider;

static const link_provider providers[] = {
    {
        .mode_key = "gambatte_gb_link_mode",
        .mode_off = "Not Connected",
        .mode_host = "Network Server",
        .mode_join = "Network Client",
        .port_key = "gambatte_gb_link_network_port",
        .address_prefix = "gambatte_gb_link_network_server_ip_",
        .address_digits = 12,
        .reveal_key = "gambatte_show_gb_link_settings",
    },
};

#define PROVIDER_COUNT                   ((int) (sizeof(providers) / sizeof(providers[0])))
#define DIRECT_LINK_STATE                RUN_PATH "network/link"
#define DIRECT_LINK_POLL_MS              500
#define LINK_CONTROL_MAGIC               "PKGL"
#define LINK_CONTROL_VERSION             1
#define LINK_CONTROL_PACKET_SIZE         8
#define LINK_CONTROL_SEND_MS             100
#define LINK_CONTROL_TIMEOUT_MS          1500
#define LINK_ELECTION_MAGIC              "PKGE"
#define LINK_ELECTION_VERSION            1
#define LINK_ELECTION_PACKET_SIZE        12
#define LINK_ELECTION_SEND_MS            100
#define LINK_ELECTION_HOST_DELAY_MS      500
#define LINK_ELECTION_START_TOLERANCE_MS 250

static int local_pending = 0;
static int direct_pending = 0;
static int direct_suppressed = 0;
static int direct_connected = 0;
static int direct_paired = 0;
static int direct_role = link_mode_off;
static int direct_netplay_owned = 0;
static uint32_t direct_poll_at = 0;
static uint32_t direct_started_at = 0;
static char direct_address[LINK_HOST_LEN] = "";
static char direct_host[LINK_HOST_LEN] = "";
static char direct_peer[LINK_HOST_LEN] = "";
static uint8_t direct_self_mac[6];
static uint8_t direct_peer_mac[6];

static int election_fd = -1;
static uint16_t election_port = 0;
static char election_address[LINK_HOST_LEN] = "";
static char election_peer_address[LINK_HOST_LEN] = "";
static struct sockaddr_in election_peer;
static uint32_t election_opened_at = 0;
static uint32_t election_next_tx = 0;

static int control_fd = -1;
static enum link_mode control_role = link_mode_off;
static uint16_t control_port = 0;
static char control_host[LINK_HOST_LEN] = "";
static struct sockaddr_in control_peer;
static int control_peer_known = 0;
static int control_connected = 0;
static int control_local_menu = 0;
static int control_peer_menu = 0;
static uint32_t control_last_rx = 0;
static uint32_t control_next_tx = 0;

struct direct_link_report {
    char status[16];
    char mac[18];
    char peer_mac[18];
    char address[LINK_HOST_LEN];
    char peer_address[LINK_HOST_LEN];
};

static void direct_store_field(struct direct_link_report *report, const char *key, const char *value) {
    struct {
        const char *key;
        char *target;
        size_t length;
    } fields[] = {
        {"status", report->status, sizeof(report->status)},
        {"mac", report->mac, sizeof(report->mac)},
        {"peer_mac", report->peer_mac, sizeof(report->peer_mac)},
        {"address", report->address, sizeof(report->address)},
        {"peer_address", report->peer_address, sizeof(report->peer_address)},
    };

    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        if (strcmp(key, fields[i].key) != 0) continue;
        snprintf(fields[i].target, fields[i].length, "%s", value);
        return;
    }
}

static int direct_read_report(struct direct_link_report *report) {
    memset(report, 0, sizeof(*report));

    FILE *file = fopen(DIRECT_LINK_STATE, "r");
    if (!file) return 0;

    char line[160];
    while (fgets(line, sizeof(line), file)) {
        char *separator = strchr(line, '=');
        if (!separator) continue;

        *separator = '\0';
        char *value = separator + 1;
        value[strcspn(value, "\r\n")] = '\0';
        direct_store_field(report, line, value);
    }

    fclose(file);
    return 1;
}

static int direct_parse_mac(const char *text, uint8_t out[6]) {
    unsigned int octet[6];
    int consumed = 0;
    if (!text
        || sscanf(
               text, "%2x:%2x:%2x:%2x:%2x:%2x%n", &octet[0], &octet[1], &octet[2], &octet[3], &octet[4], &octet[5],
               &consumed
           ) != 6
        || text[consumed] != '\0')
        return 0;

    for (int i = 0; i < 6; i++)
        out[i] = (uint8_t) octet[i];
    return 1;
}

static int direct_valid_address(const char *text) {
    struct in_addr address;
    return text && inet_pton(AF_INET, text, &address) == 1;
}

static const char *mode_value(const link_provider *p, enum link_mode mode);

int link_local_supported(void) {
    return subsystem_count > 0;
}

int link_local_pending(void) {
    return local_pending;
}

static int focus_slot = 0;

int link_local_active(void) {
    return subsystem_pending_count() > 0;
}

int link_get_focus(void) {
    return focus_slot;
}

void link_set_focus(const int slot) {
    if (slot < 0 || slot > 1 || !link_local_active()) return;

    focus_slot = slot;
    if (!options_set("sameboy_audio_output", slot == 0 ? "Game Boy #1" : "Game Boy #2"))
        LOG_WARN(mux_module, "Core would not move its sound to Game Boy #%d", slot + 1);
    LOG_INFO(mux_module, "Game Link focus moved to Game Boy #%d", slot + 1);
}

void link_toggle_focus(void) {
    link_set_focus(focus_slot == 0 ? 1 : 0);
}

static int single_screen = 0;

int link_single_screen_setting(void) {
    return single_screen;
}

int link_single_screen(void) {
    return single_screen && link_local_active();
}

void link_single_screen_set(const int enabled) {
    single_screen = enabled ? 1 : 0;
}

int link_split_is_horizontal(void) {
    const char *layout = options_get_value("sameboy_screen_layout");
    return layout && strcmp(layout, "left-right") == 0;
}

const char *link_local_ident(void) {
    return subsystem_count > 0 ? subsystem_list[0].ident : "";
}

static const link_provider *active_provider(void) {
    for (int i = 0; i < PROVIDER_COUNT; i++) {
        if (options_find(providers[i].mode_key) >= 0) return &providers[i];
    }

    return NULL;
}

static int direct_set_core_mode(const enum link_mode mode, const char *host) {
    const link_provider *p = active_provider();
    if (!p) {
        if (!netplay_core_managed()) return 0;
        if (mode == link_mode_off) {
            if (direct_netplay_owned && netplay_is_active()) netplay_disconnect();
            direct_netplay_owned = 0;
            direct_role = mode;
            direct_host[0] = '\0';
            return 1;
        }
        if (direct_netplay_owned) {
            if (netplay_is_active()) netplay_disconnect();
            direct_netplay_owned = 0;
        }
        if (netplay_is_active()) return 0;

        const int result = mode == link_mode_host   ? netplay_direct_host(NETPLAY_DEFAULT_PORT)
                           : mode == link_mode_join ? netplay_direct_join(host, NETPLAY_DEFAULT_PORT)
                                                    : -1;
        if (result != 0) return 0;

        direct_netplay_owned = 1;
        direct_role = mode;
        snprintf(direct_host, sizeof(direct_host), "%s", host ? host : "");
        return 1;
    }

    if (mode == link_mode_join && (!host || !link_set_host(host))) return 0;
    if (!options_set(p->mode_key, mode_value(p, mode))) return 0;

    direct_role = mode;
    snprintf(direct_host, sizeof(direct_host), "%s", host ? host : "");
    return 1;
}

static void election_close(void) {
    if (election_fd >= 0) close(election_fd);
    election_fd = -1;
    election_port = 0;
    election_address[0] = '\0';
    election_peer_address[0] = '\0';
    memset(&election_peer, 0, sizeof(election_peer));
    election_opened_at = 0;
    election_next_tx = 0;
}

static void direct_refresh(void) {
    struct direct_link_report report;
    const int report_read = direct_read_report(&report);

    uint8_t self[6];
    uint8_t peer[6];
    const int paired = report_read && strcmp(report.status, "paired") == 0 && direct_parse_mac(report.mac, self)
                       && direct_parse_mac(report.peer_mac, peer) && memcmp(self, peer, sizeof(self)) != 0
                       && direct_valid_address(report.address) && direct_valid_address(report.peer_address);

    if (!direct_pending) {
        if (!paired || direct_suppressed || link_get_mode() != link_mode_off) return;
        direct_pending = 1;
        runahead_invalidate();
        LOG_INFO(mux_module, "Game Link automatically selected Direct Link for the paired peer");
    }

    if (!paired) {
        direct_connected = 0;
        direct_paired = 0;
        direct_address[0] = '\0';
        direct_host[0] = '\0';
        direct_peer[0] = '\0';
        memset(direct_self_mac, 0, sizeof(direct_self_mac));
        memset(direct_peer_mac, 0, sizeof(direct_peer_mac));
        election_close();
        if (direct_role != link_mode_off && direct_set_core_mode(link_mode_off, NULL))
            LOG_INFO(mux_module, "Direct Link peer disappeared; Game Link is waiting for it to return");
        return;
    }

    const int changed = !direct_connected || strcmp(direct_address, report.address) != 0
                        || strcmp(direct_peer, report.peer_address) != 0
                        || memcmp(direct_self_mac, self, sizeof(self)) != 0
                        || memcmp(direct_peer_mac, peer, sizeof(peer)) != 0;
    if (!changed) return;

    direct_connected = 1;
    direct_paired = 0;
    snprintf(direct_address, sizeof(direct_address), "%s", report.address);
    snprintf(direct_peer, sizeof(direct_peer), "%s", report.peer_address);
    memcpy(direct_self_mac, self, sizeof(direct_self_mac));
    memcpy(direct_peer_mac, peer, sizeof(direct_peer_mac));
    election_close();

    if (direct_role != link_mode_off && !direct_set_core_mode(link_mode_off, NULL)) {
        direct_connected = 0;
        direct_paired = 0;
        LOG_WARN(mux_module, "Could not reset Game Link while the Direct Link peer changed");
        return;
    }

    LOG_INFO(mux_module, "Direct Link peer found; determining which Pickles session started first");
}

void link_direct_init(void) {
    election_close();
    direct_pending = 0;
    direct_connected = 0;
    direct_paired = 0;
    direct_role = link_mode_off;
    direct_netplay_owned = 0;
    direct_poll_at = 0;
    direct_started_at = SDL_GetTicks();
    direct_address[0] = '\0';
    direct_host[0] = '\0';
    direct_peer[0] = '\0';
    memset(direct_self_mac, 0, sizeof(direct_self_mac));
    memset(direct_peer_mac, 0, sizeof(direct_peer_mac));

    const enum link_mode saved_mode = link_get_mode();
    direct_suppressed = saved_mode != link_mode_off;
    direct_refresh();
    direct_poll_at = SDL_GetTicks() + DIRECT_LINK_POLL_MS;
}

int link_direct_is_paired(void) {
    return direct_pending && direct_paired;
}

void link_direct_get_host(char *out, const int len) {
    if (len <= 0) return;
    snprintf(out, (size_t) len, "%s", direct_paired ? direct_host : "");
}

static uint16_t election_wanted_port(void) {
    const int game_port = link_get_port();
    if (game_port <= 0 || game_port > 65535) return netplay_core_managed() ? (uint16_t) (NETPLAY_DEFAULT_PORT + 2) : 0;
    return (uint16_t) (game_port <= 65533 ? game_port + 2 : game_port - 2);
}

static int election_open(const uint16_t port) {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;

    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
        close(fd);
        return 0;
    }

    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(port)};
    struct sockaddr_in peer = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, direct_address, &local.sin_addr) != 1 || inet_pton(AF_INET, direct_peer, &peer.sin_addr) != 1
        || bind(fd, (const struct sockaddr *) &local, sizeof(local)) != 0) {
        close(fd);
        return 0;
    }

    election_fd = fd;
    election_port = port;
    snprintf(election_address, sizeof(election_address), "%s", direct_address);
    snprintf(election_peer_address, sizeof(election_peer_address), "%s", direct_peer);
    election_peer = peer;
    election_opened_at = SDL_GetTicks();
    election_next_tx = 0;
    LOG_INFO(mux_module, "Direct Link Pickles election opened on UDP %u", port);
    return 1;
}

static void election_configure(void) {
    const uint16_t port = election_wanted_port();
    if (!direct_pending || !direct_connected || !port) {
        if (election_fd >= 0) election_close();
        return;
    }

    if (election_fd >= 0 && port == election_port && strcmp(direct_address, election_address) == 0
        && strcmp(direct_peer, election_peer_address) == 0)
        return;

    election_close();
    if (!election_open(port))
        LOG_WARN(mux_module, "Could not open Direct Link Pickles election on UDP %u: %s", port, strerror(errno));
}

static enum link_mode election_role(const uint32_t now, const uint32_t peer_age) {
    const uint32_t local_age = now - direct_started_at;
    if (local_age > peer_age + LINK_ELECTION_START_TOLERANCE_MS) return link_mode_host;
    if (peer_age > local_age + LINK_ELECTION_START_TOLERANCE_MS) return link_mode_join;

    return memcmp(direct_self_mac, direct_peer_mac, sizeof(direct_self_mac)) < 0 ? link_mode_host : link_mode_join;
}

static void election_apply_role(enum link_mode role) {
    const char *host = role == link_mode_host ? direct_address : direct_peer;
    if (direct_paired && direct_role == role && strcmp(direct_host, host) == 0) {
        if (!direct_netplay_owned) return;

        netplay_info info;
        netplay_get_info(&info);
        if (info.status != netplay_status_failed) return;
    }

    if (!direct_set_core_mode(role, host)) {
        direct_paired = 0;
        LOG_WARN(mux_module, "Could not apply the elected Direct Link role to this core");
        return;
    }

    direct_paired = 1;
    LOG_INFO(
        mux_module, "Direct Link configured Game Link as %s at %s; the first Pickles session is the host",
        role == link_mode_host ? "host" : "client", host
    );
}

static void election_receive(const uint32_t now) {
    for (int count = 0; count < 8; count++) {
        uint8_t packet[LINK_ELECTION_PACKET_SIZE];
        struct sockaddr_in source;
        socklen_t source_len = sizeof(source);
        const ssize_t received =
            recvfrom(election_fd, packet, sizeof(packet), MSG_DONTWAIT, (struct sockaddr *) &source, &source_len);
        if (received < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                LOG_WARN(mux_module, "Direct Link Pickles election receive failed: %s", strerror(errno));
            break;
        }

        if (received != LINK_ELECTION_PACKET_SIZE || memcmp(packet, LINK_ELECTION_MAGIC, 4) != 0
            || packet[4] != LINK_ELECTION_VERSION || packet[5] > link_mode_join || packet[6] != 0 || packet[7] != 0
            || source_len != sizeof(source) || source.sin_family != AF_INET
            || source.sin_addr.s_addr != election_peer.sin_addr.s_addr || source.sin_port != election_peer.sin_port)
            continue;

        uint32_t encoded_age;
        memcpy(&encoded_age, packet + 8, sizeof(encoded_age));
        enum link_mode role = election_role(now, ntohl(encoded_age));
        const enum link_mode peer_role = (enum link_mode) packet[5];

        if (direct_role == link_mode_off && peer_role != link_mode_off) {
            role = peer_role == link_mode_host ? link_mode_join : link_mode_host;
        } else if (direct_role != link_mode_off && peer_role != link_mode_off) {
            if (direct_role != peer_role)
                role = (enum link_mode) direct_role;
            else
                role = memcmp(direct_self_mac, direct_peer_mac, sizeof(direct_self_mac)) < 0 ? link_mode_host
                                                                                             : link_mode_join;
        }

        election_apply_role(role);
    }
}

static void election_send(const uint32_t now) {
    if (!MU_TICKS_PASSED(now, election_next_tx)) return;

    uint8_t packet[LINK_ELECTION_PACKET_SIZE] = {'P', 'K', 'G', 'E', LINK_ELECTION_VERSION, (uint8_t) direct_role, 0, 0,
                                                 0,   0,   0,   0};
    const uint32_t encoded_age = htonl(now - direct_started_at);
    memcpy(packet + 8, &encoded_age, sizeof(encoded_age));

    const ssize_t sent = sendto(
        election_fd, packet, sizeof(packet), MSG_DONTWAIT, (const struct sockaddr *) &election_peer,
        sizeof(election_peer)
    );
    if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
        LOG_WARN(mux_module, "Direct Link Pickles election send failed: %s", strerror(errno));
    election_next_tx = now + LINK_ELECTION_SEND_MS;
}

static void election_tick(const uint32_t now) {
    election_configure();
    if (election_fd < 0) return;

    election_receive(now);
    if (!direct_paired && MU_TICKS_PASSED(now, election_opened_at + LINK_ELECTION_HOST_DELAY_MS))
        election_apply_role(link_mode_host);
    election_send(now);
}

static void control_close(void) {
    if (control_fd >= 0) close(control_fd);
    control_fd = -1;
    control_role = link_mode_off;
    control_port = 0;
    control_host[0] = '\0';
    memset(&control_peer, 0, sizeof(control_peer));
    control_peer_known = 0;
    control_connected = 0;
    control_peer_menu = 0;
    control_last_rx = 0;
    control_next_tx = 0;
}

static enum link_mode control_wanted_role(void) {
    const enum link_mode mode = link_get_mode();
    if (mode == link_mode_direct) return direct_paired ? (enum link_mode) direct_role : link_mode_off;
    return mode == link_mode_host || mode == link_mode_join ? mode : link_mode_off;
}

static uint16_t control_wanted_port(void) {
    const int game_port = link_get_port();
    if (game_port <= 0 || game_port > 65535) return 0;
    return (uint16_t) (game_port == 65535 ? 65534 : game_port + 1);
}

static void control_wanted_host(char out[LINK_HOST_LEN], const enum link_mode role) {
    out[0] = '\0';
    if (role != link_mode_join) return;
    if (link_get_mode() == link_mode_direct)
        snprintf(out, LINK_HOST_LEN, "%s", direct_host);
    else
        link_get_host(out, LINK_HOST_LEN);
}

static int control_open(const enum link_mode role, const uint16_t port, const char *host) {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;

    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
        close(fd);
        return 0;
    }

    struct sockaddr_in peer = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (role == link_mode_host) {
        const int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        peer.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(fd, (const struct sockaddr *) &peer, sizeof(peer)) != 0) {
            close(fd);
            return 0;
        }
        memset(&peer, 0, sizeof(peer));
    } else if (!host || inet_pton(AF_INET, host, &peer.sin_addr) != 1) {
        close(fd);
        return 0;
    }

    control_fd = fd;
    control_role = role;
    control_port = port;
    snprintf(control_host, sizeof(control_host), "%s", host ? host : "");
    control_peer = peer;
    control_peer_known = role == link_mode_join;
    control_next_tx = 0;
    LOG_INFO(
        mux_module, "Game Link pause channel opened as %s on UDP %u", role == link_mode_host ? "host" : "client", port
    );
    return 1;
}

static void control_configure(void) {
    const enum link_mode role = control_wanted_role();
    const uint16_t port = control_wanted_port();
    char host[LINK_HOST_LEN];
    control_wanted_host(host, role);

    if (role == link_mode_off || !port || (role == link_mode_join && !host[0])) {
        if (control_fd >= 0) control_close();
        return;
    }

    if (control_fd >= 0 && role == control_role && port == control_port && strcmp(host, control_host) == 0) return;
    control_close();
    if (!control_open(role, port, host))
        LOG_WARN(mux_module, "Could not open the Game Link pause channel on UDP %u: %s", port, strerror(errno));
}

static int control_source_allowed(const struct sockaddr_in *source, const uint32_t now) {
    if (control_role == link_mode_join)
        return source->sin_addr.s_addr == control_peer.sin_addr.s_addr && source->sin_port == control_peer.sin_port;

    if (link_get_mode() == link_mode_direct) {
        struct in_addr expected;
        if (inet_pton(AF_INET, direct_peer, &expected) != 1 || source->sin_addr.s_addr != expected.s_addr) return 0;
    }

    if (control_peer_known && !MU_TICKS_PASSED(now, control_last_rx + LINK_CONTROL_TIMEOUT_MS))
        return source->sin_addr.s_addr == control_peer.sin_addr.s_addr && source->sin_port == control_peer.sin_port;
    return 1;
}

static void control_receive(const uint32_t now) {
    for (int count = 0; count < 8; count++) {
        uint8_t packet[LINK_CONTROL_PACKET_SIZE];
        struct sockaddr_in source;
        socklen_t source_len = sizeof(source);
        const ssize_t received =
            recvfrom(control_fd, packet, sizeof(packet), MSG_DONTWAIT, (struct sockaddr *) &source, &source_len);
        if (received < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                LOG_WARN(mux_module, "Game Link pause channel receive failed: %s", strerror(errno));
            break;
        }

        const uint8_t wanted_role = control_role == link_mode_host ? link_mode_join : link_mode_host;
        if (received != LINK_CONTROL_PACKET_SIZE || memcmp(packet, LINK_CONTROL_MAGIC, 4) != 0
            || packet[4] != LINK_CONTROL_VERSION || packet[5] > 1 || packet[6] != wanted_role || packet[7] != 0
            || source_len != sizeof(source) || source.sin_family != AF_INET || !control_source_allowed(&source, now))
            continue;

        control_peer = source;
        control_peer_known = 1;
        control_connected = 1;
        control_peer_menu = packet[5];
        control_last_rx = now;
    }
}

static void control_send(const uint32_t now) {
    if (!control_peer_known || !MU_TICKS_PASSED(now, control_next_tx)) return;

    const uint8_t packet[LINK_CONTROL_PACKET_SIZE] = {
        'P', 'K', 'G', 'L', LINK_CONTROL_VERSION, control_local_menu != 0, (uint8_t) control_role, 0
    };
    const ssize_t sent = sendto(
        control_fd, packet, sizeof(packet), MSG_DONTWAIT, (const struct sockaddr *) &control_peer, sizeof(control_peer)
    );
    if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
        LOG_WARN(mux_module, "Game Link pause channel send failed: %s", strerror(errno));
    control_next_tx = now + LINK_CONTROL_SEND_MS;
}

static void control_tick(const uint32_t now) {
    control_configure();
    if (control_fd < 0) return;

    if (control_role == link_mode_join) control_send(now);
    control_receive(now);
    if (control_role == link_mode_host) control_send(now);

    if (control_connected && MU_TICKS_PASSED(now, control_last_rx + LINK_CONTROL_TIMEOUT_MS)) {
        control_connected = 0;
        control_peer_menu = 0;
        if (control_role == link_mode_host) control_peer_known = 0;
    }
}

void link_tick(const unsigned int now, const int local_menu_open) {
    control_local_menu = local_menu_open != 0;

    if (!direct_poll_at || MU_TICKS_PASSED(now, direct_poll_at)) {
        direct_refresh();
        direct_poll_at = now + DIRECT_LINK_POLL_MS;
    }

    election_tick(now);
    control_tick(now);
}

int link_menu_paused(void) {
    return control_connected && (control_local_menu || control_peer_menu);
}

int link_peer_menu_open(void) {
    return control_connected && control_peer_menu;
}

static const char *mode_value(const link_provider *p, const enum link_mode mode) {
    switch (mode) {
        case link_mode_host:
            return p->mode_host;
        case link_mode_join:
            return p->mode_join;
        default:
            return p->mode_off;
    }
}

static void digit_key(const link_provider *p, char *out, const int digit) {
    snprintf(out, 96, "%s%d", p->address_prefix, digit + 1);
}

int link_is_supported(void) {
    return active_provider() != NULL || netplay_core_managed() || link_local_supported();
}

int link_is_engaged(void) {
    const enum link_mode mode = link_get_mode();
    return mode == link_mode_host || mode == link_mode_join || (mode == link_mode_direct && direct_paired);
}

const char *link_mode_name(const enum link_mode mode) {
    if (mode == link_mode_direct) return "Direct Link";

    const link_provider *p = active_provider();
    return p ? mode_value(p, mode) : "";
}

enum link_mode link_get_mode(void) {
    if (direct_pending) return link_mode_direct;
    if (local_pending) return link_mode_local;

    const link_provider *p = active_provider();
    if (!p) return link_mode_off;

    const char *value = options_get_value(p->mode_key);
    if (!value) return link_mode_off;

    if (strcmp(value, p->mode_host) == 0) return link_mode_host;
    if (strcmp(value, p->mode_join) == 0) return link_mode_join;

    return link_mode_off;
}

int link_mode_available(const enum link_mode mode) {
    switch (mode) {
        case link_mode_host:
        case link_mode_join:
            return device.board.has_network && active_provider() != NULL;
        case link_mode_direct:
            return device.board.has_network && (active_provider() != NULL || netplay_core_managed());
        case link_mode_local:
            return link_local_supported();
        default:
            return 1;
    }
}

int link_set_mode(const enum link_mode mode) {
    if (mode >= link_mode_count || !link_mode_available(mode)) return 0;

    if (mode != link_mode_off) runahead_invalidate();

    if (mode == link_mode_direct) {
        if (direct_netplay_owned) direct_set_core_mode(link_mode_off, NULL);
        election_close();
        local_pending = 0;
        direct_pending = 1;
        direct_suppressed = 0;
        direct_connected = 0;
        direct_paired = 0;
        direct_role = link_mode_off;
        direct_address[0] = '\0';
        direct_host[0] = '\0';
        direct_peer[0] = '\0';
        memset(direct_self_mac, 0, sizeof(direct_self_mac));
        memset(direct_peer_mac, 0, sizeof(direct_peer_mac));

        const link_provider *p = active_provider();
        if (p && !options_set(p->mode_key, p->mode_off)) return 0;
        if (!p && !netplay_core_managed()) return 0;

        direct_refresh();
        direct_poll_at = SDL_GetTicks() + DIRECT_LINK_POLL_MS;
        LOG_INFO(mux_module, "Game Link mode set to Direct Link");
        return 1;
    }

    if (direct_netplay_owned) direct_set_core_mode(link_mode_off, NULL);
    election_close();
    direct_pending = 0;
    direct_suppressed = 1;
    direct_connected = 0;
    direct_paired = 0;
    direct_role = link_mode_off;
    direct_address[0] = '\0';
    direct_host[0] = '\0';
    direct_peer[0] = '\0';
    memset(direct_self_mac, 0, sizeof(direct_self_mac));
    memset(direct_peer_mac, 0, sizeof(direct_peer_mac));
    local_pending = mode == link_mode_local;

    const link_provider *p = active_provider();
    if (p) {
        const enum link_mode network = mode == link_mode_local ? link_mode_off : mode;
        if (!options_set(p->mode_key, mode_value(p, network))) return 0;
    }

    LOG_INFO(
        mux_module, "Game Link mode set to %s", local_pending ? "two players on this device" : link_mode_name(mode)
    );
    return 1;
}

void link_get_host(char *out, const int len) {
    if (len <= 0) return;
    out[0] = '\0';

    const link_provider *p = active_provider();
    if (!p || p->address_digits < 4 || p->address_digits % 4 != 0) return;

    char padded[64];
    if (p->address_digits >= (int) sizeof(padded)) return;

    for (int i = 0; i < p->address_digits; i++) {
        char key[96];
        digit_key(p, key, i);

        const char *value = options_get_value(key);
        padded[i] = value && value[0] >= '0' && value[0] <= '9' ? value[0] : '0';
    }
    padded[p->address_digits] = '\0';

    const int width = p->address_digits / 4;
    int octet[4] = {0};

    for (int i = 0; i < 4; i++) {
        for (int d = 0; d < width; d++)
            octet[i] = octet[i] * 10 + (padded[i * width + d] - '0');
    }

    snprintf(out, len, "%d.%d.%d.%d", octet[0], octet[1], octet[2], octet[3]);
}

int link_set_host(const char *host) {
    const link_provider *p = active_provider();
    if (!p || p->address_digits < 4 || p->address_digits % 4 != 0) return 0;

    char padded[64];
    if (p->address_digits >= (int) sizeof(padded)) return 0;

    int octet[4];
    if (!host || sscanf(host, "%d.%d.%d.%d", &octet[0], &octet[1], &octet[2], &octet[3]) != 4) return 0;

    for (int i = 0; i < 4; i++) {
        if (octet[i] < 0 || octet[i] > 255) return 0;
    }

    const int width = p->address_digits / 4;
    for (int i = 0; i < 4; i++)
        snprintf(padded + i * width, sizeof(padded) - (size_t) (i * width), "%0*d", width, octet[i]);

    for (int i = 0; i < p->address_digits; i++) {
        char key[96];
        digit_key(p, key, i);

        const char digit[2] = {padded[i], '\0'};
        if (!options_set(key, digit)) return 0;
    }

    LOG_INFO(mux_module, "Game Link host set to %s", host);
    return 1;
}

int link_get_port(void) {
    const link_provider *p = active_provider();
    if (!p) return 0;

    const char *value = options_get_value(p->port_key);
    if (!value) return 0;

    int port = 0;
    return sscanf(value, "%d", &port) == 1 ? port : 0;
}

int link_set_port(const int port) {
    const link_provider *p = active_provider();
    if (!p || port <= 0 || port > 65535) return 0;

    char value[8];
    snprintf(value, sizeof(value), "%d", port);

    return options_set(p->port_key, value);
}

int link_align_port(void) {
    const link_provider *p = active_provider();
    if (!p) return 0;

    const int index = options_find(p->port_key);
    if (index < 0 || options_list[index].value_count <= 0) return 0;

    const char *first = options_list[index].values[0];
    if (!options_set(p->port_key, first)) return 0;

    LOG_INFO(mux_module, "Game Link port aligned to %s", first);
    return 1;
}

void link_reveal_settings(void) {
    const link_provider *p = active_provider();
    if (p && p->reveal_key && !options_set(p->reveal_key, "enabled"))
        LOG_WARN(mux_module, "Core would not reveal its link settings");
}
