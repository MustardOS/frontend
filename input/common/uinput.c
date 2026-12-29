#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "../runtime.h"
#include "uinput.h"

struct gamepad {
    int fd;
    size_t pending_count;
    struct input_event pending[64];
    gamepad_event_observer observer;
    void *observer_context;
    char sysname[64];
    const unsigned short *keys;
    size_t key_count;
    int has_hat;
    signed char key_physical[KEY_CNT];
    signed char key_remote[KEY_CNT];
    signed char key_sent[KEY_CNT];
    int hat_physical[2];
    int hat_remote[2];
    int hat_sent[2];
    int stick_present[4];
    unsigned short stick_code[4];
    int stick_min[4];
    int stick_max[4];
    int stick_physical[4];
    int stick_remote[4];
    int stick_sent[4];
    unsigned int stick_invert;
    int physical_locked;
};

static void record_local_activity(void) {
    static long long last_activity;
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return;

    const long long milliseconds = (long long) now.tv_sec * 1000 + now.tv_nsec / 1000000;
    if (milliseconds - last_activity < 100) return;
    char value[32];
    const int length = snprintf(value, sizeof(value), "%lld\n", milliseconds);
    if (length <= 0 || (size_t) length >= sizeof(value)) return;

    const int descriptor = open(MUINPUT_STATE_DIR "/local_activity", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (descriptor < 0) return;
    ssize_t written;
    do {
        written = write(descriptor, value, (size_t) length);
    } while (written < 0 && errno == EINTR);
    close(descriptor);
    if (written == (ssize_t) length) last_activity = milliseconds;
}

static int stick_index(const unsigned short code) {
    switch (code) {
        case ABS_X:
            return 0;
        case ABS_Y:
            return 1;
        case ABS_RX:
        case ABS_Z:
            return 2;
        case ABS_RY:
        case ABS_RZ:
            return 3;
        default:
            return -1;
    }
}

static int stick_centre(const struct gamepad *gp, const int index) {
    return gp->stick_min[index] + (gp->stick_max[index] - gp->stick_min[index] + 1) / 2;
}

static int flush_events(struct gamepad *gp) {
    if (!gp || gp->pending_count == 0) {
        return 1;
    }

    const char *data = (const char *) gp->pending;
    size_t left = gp->pending_count * sizeof(gp->pending[0]);
    gp->pending_count = 0;

    while (left > 0) {
        const ssize_t written = write(gp->fd, data, left);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            perror("write uinput batch");
            return 0;
        }
        data += written;
        left -= (size_t) written;
    }
    return 1;
}

static int set_ioctl_bit(const int fd, const unsigned long request, const unsigned long value, const char *label) {
    if (ioctl(fd, request, value) == 0) {
        return 1;
    }
    fprintf(stderr, "%s: %s\n", label, strerror(errno));
    return 0;
}

static int set_abs(const int fd, const struct gamepad_abs_desc *axis, const int supports_setup_ioctl) {
    struct uinput_abs_setup abs = {
        .code = axis->code,
        .absinfo = {
            .minimum = axis->min,
            .maximum = axis->max,
            .fuzz = axis->fuzz,
            .flat = axis->flat,
            .resolution = axis->resolution,
        },
    };
    if (!set_ioctl_bit(fd, UI_SET_ABSBIT, axis->code, "UI_SET_ABSBIT")) {
        return 0;
    }
    if (!supports_setup_ioctl) {
        return 1;
    }
    if (ioctl(fd, UI_ABS_SETUP, &abs) < 0) {
        perror("UI_ABS_SETUP");
        return 0;
    }
    return 1;
}

static int write_legacy_setup(const int fd, const struct gamepad_desc *desc) {
    struct uinput_user_dev setup = {0};
    setup.id = desc->id;
    setup.ff_effects_max = desc->ff_effects_max;
    snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "%s", desc->name);

    for (size_t i = 0; i < desc->axis_count; ++i) {
        const struct gamepad_abs_desc *axis = &desc->axes[i];
        // The legacy setup struct is only sized for the standard axis codes
        if (axis->code >= ABS_CNT) {
            fprintf(stderr, "axis code 0x%x is out of range for the legacy uinput setup\n", axis->code);
            return 0;
        }
        setup.absmin[axis->code] = axis->min;
        setup.absmax[axis->code] = axis->max;
        setup.absfuzz[axis->code] = axis->fuzz;
        setup.absflat[axis->code] = axis->flat;
    }

    ssize_t written;
    do {
        written = write(fd, &setup, sizeof(setup));
    } while (written < 0 && errno == EINTR);
    if (written != (ssize_t) sizeof(setup)) {
        if (written < 0)
            perror("write uinput legacy setup");
        else
            fprintf(stderr, "short write of uinput legacy setup\n");
        return 0;
    }
    return 1;
}

struct gamepad *gamepad_initialise(const struct gamepad_desc *desc) {
    if (!desc || !desc->name) {
        return NULL;
    }

    const int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        perror("open /dev/uinput");
        return NULL;
    }

    int uinput_version = 0;
    const int supports_setup_ioctl = ioctl(fd, UI_GET_VERSION, &uinput_version) == 0 && uinput_version >= 5;

    if (desc->key_count > 0) {
        if (!set_ioctl_bit(fd, UI_SET_EVBIT, EV_KEY, "UI_SET_EVBIT EV_KEY")) {
            close(fd);
            return NULL;
        }
        for (size_t i = 0; i < desc->key_count; ++i) {
            if (!set_ioctl_bit(fd, UI_SET_KEYBIT, desc->keys[i], "UI_SET_KEYBIT")) {
                close(fd);
                return NULL;
            }
        }
    }

    if (desc->axis_count > 0) {
        if (!set_ioctl_bit(fd, UI_SET_EVBIT, EV_ABS, "UI_SET_EVBIT EV_ABS")) {
            close(fd);
            return NULL;
        }
        for (size_t i = 0; i < desc->axis_count; ++i) {
            if (!set_abs(fd, &desc->axes[i], supports_setup_ioctl)) {
                close(fd);
                return NULL;
            }
        }
    }

    if (desc->switch_count > 0) {
        if (!set_ioctl_bit(fd, UI_SET_EVBIT, EV_SW, "UI_SET_EVBIT EV_SW")) {
            close(fd);
            return NULL;
        }
        for (size_t i = 0; i < desc->switch_count; ++i) {
            if (!set_ioctl_bit(fd, UI_SET_SWBIT, desc->switches[i], "UI_SET_SWBIT")) {
                close(fd);
                return NULL;
            }
        }
    }

    if (desc->ff_effects_max > 0 && desc->enable_ff_rumble) {
        if (!set_ioctl_bit(fd, UI_SET_EVBIT, EV_FF, "UI_SET_EVBIT EV_FF")) {
            close(fd);
            return NULL;
        }

        const unsigned short default_ff[] = {FF_RUMBLE};
        const unsigned short *ff_effects = desc->ff_effects ? desc->ff_effects : default_ff;
        const size_t ff_count = desc->ff_effects && desc->ff_effect_count > 0
                                    ? desc->ff_effect_count
                                    : sizeof(default_ff) / sizeof(default_ff[0]);

        for (size_t i = 0; i < ff_count; ++i) {
            if (!set_ioctl_bit(fd, UI_SET_FFBIT, ff_effects[i], "UI_SET_FFBIT")) {
                close(fd);
                return NULL;
            }
        }
    }

    if (supports_setup_ioctl) {
        struct uinput_setup setup = {0};
        setup.id = desc->id;
        setup.ff_effects_max = desc->ff_effects_max;
        snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "%s", desc->name);

        if (ioctl(fd, UI_DEV_SETUP, &setup) < 0) {
            perror("UI_DEV_SETUP");
            close(fd);
            return NULL;
        }
    } else if (!write_legacy_setup(fd, desc)) {
        close(fd);
        return NULL;
    }
    if (ioctl(fd, UI_DEV_CREATE) < 0) {
        perror("UI_DEV_CREATE");
        close(fd);
        return NULL;
    }

    struct gamepad *gp = calloc(1, sizeof(*gp));
    if (!gp) {
        perror("calloc");
        ioctl(fd, UI_DEV_DESTROY);
        close(fd);
        return NULL;
    }
    gp->fd = fd;
    gp->keys = desc->keys;
    gp->key_count = desc->key_count;
    for (size_t i = 0; i < desc->axis_count; ++i) {
        if (desc->axes[i].code == ABS_HAT0X || desc->axes[i].code == ABS_HAT0Y) gp->has_hat = 1;
        const int stick = stick_index(desc->axes[i].code);
        if (stick < 0) continue;
        gp->stick_present[stick] = 1;
        gp->stick_code[stick] = desc->axes[i].code;
        gp->stick_min[stick] = desc->axes[i].min;
        gp->stick_max[stick] = desc->axes[i].max;
        gp->stick_physical[stick] = gp->stick_remote[stick] = gp->stick_sent[stick] = stick_centre(gp, stick);
    }
#ifdef UI_GET_SYSNAME
    if (ioctl(fd, UI_GET_SYSNAME(sizeof(gp->sysname)), gp->sysname) < 0) {
        gp->sysname[0] = '\0';
    }
#endif
    return gp;
}

static void emit_event(struct gamepad *gp, const unsigned short type, const unsigned short code, const int value) {
    if (!gp) {
        return;
    }
    if (gp->pending_count == sizeof(gp->pending) / sizeof(gp->pending[0]) && !flush_events(gp)) {
        return;
    }

    struct input_event *ev = &gp->pending[gp->pending_count++];
    *ev = (struct input_event) {
        .type = type,
        .code = code,
        .value = value,
    };
    if (gp->observer) {
        gp->observer(ev, gp->observer_context);
    }
}

static int hat_index(const unsigned short code) {
    if (code == ABS_HAT0X) return 0;
    if (code == ABS_HAT0Y) return 1;
    return -1;
}

static void send_key(struct gamepad *gp, const unsigned short code) {
    const int value = !gp->physical_locked && gp->key_physical[code] ? gp->key_physical[code] : gp->key_remote[code];
    if (value == gp->key_sent[code]) return;
    gp->key_sent[code] = (signed char) value;
    emit_event(gp, EV_KEY, code, value);
}

static void send_hat(struct gamepad *gp, const int index) {
    const int value = !gp->physical_locked && gp->hat_physical[index] ? gp->hat_physical[index] : gp->hat_remote[index];
    if (value == gp->hat_sent[index]) return;
    gp->hat_sent[index] = value;
    emit_event(gp, EV_ABS, index ? ABS_HAT0Y : ABS_HAT0X, value);
}

void gamepad_emit_key(struct gamepad *gp, const unsigned short code, const int value) {
    if (!gp || code >= KEY_CNT || value == 2) {
        emit_event(gp, EV_KEY, code, value);
        return;
    }
    if (!gp->physical_locked && value == 1) record_local_activity();
    gp->key_physical[code] = (signed char) (value != 0);
    send_key(gp, code);
}

static int physical_stick(const struct gamepad *gp, const int index) {
    const int centre = stick_centre(gp, index);
    if (gp->physical_locked) return centre;
    if (!(gp->stick_invert >> index & 1u)) return gp->stick_physical[index];
    return 2 * centre - gp->stick_physical[index];
}

static void send_stick(struct gamepad *gp, const int index) {
    const int centre = stick_centre(gp, index);
    const int physical = physical_stick(gp, index);
    const int remote = gp->stick_remote[index];
    const int value = abs(remote - centre) > abs(physical - centre) ? remote : physical;
    if (value == gp->stick_sent[index]) return;
    gp->stick_sent[index] = value;
    emit_event(gp, EV_ABS, gp->stick_code[index], value);
}

static void send_sticks(struct gamepad *gp) {
    for (int i = 0; i < 4; ++i)
        if (gp->stick_present[i]) send_stick(gp, i);
}

void gamepad_emit_abs(struct gamepad *gp, const unsigned short code, const int value) {
    const int stick = gp ? stick_index(code) : -1;
    if (stick >= 0 && gp->stick_present[stick]) {
        const int centre = stick_centre(gp, stick);
        const int range = gp->stick_max[stick] - gp->stick_min[stick];
        if (!gp->physical_locked && range > 0 && abs(value - centre) > range / 20) record_local_activity();
        gp->stick_physical[stick] = value;
        send_stick(gp, stick);
        return;
    }

    const int index = hat_index(code);
    if (!gp || index < 0) {
        emit_event(gp, EV_ABS, code, value);
        return;
    }
    if (!gp->physical_locked && value != 0) record_local_activity();
    gp->hat_physical[index] = value;
    send_hat(gp, index);
}

int gamepad_has_key(const struct gamepad *gp, const unsigned short code) {
    if (!gp || !gp->keys) return 0;
    for (size_t i = 0; i < gp->key_count; ++i) {
        if (gp->keys[i] == code) return 1;
    }
    return 0;
}

static unsigned int key_rank(const unsigned short code, const int buttons_first) {
    return buttons_first && code < BTN_JOYSTICK ? (unsigned int) code + KEY_CNT : code;
}

int gamepad_key_at_index(const struct gamepad *gp, const size_t index, const int buttons_first, unsigned short *code) {
    if (!gp || !gp->keys) return 0;
    for (size_t i = 0; i < gp->key_count; ++i) {
        size_t lower = 0;
        for (size_t j = 0; j < gp->key_count; ++j) {
            if (key_rank(gp->keys[j], buttons_first) < key_rank(gp->keys[i], buttons_first)) ++lower;
        }
        if (lower == index) {
            *code = gp->keys[i];
            return 1;
        }
    }
    return 0;
}

int gamepad_has_hat(const struct gamepad *gp) {
    return gp && gp->has_hat;
}

int gamepad_remote_key(struct gamepad *gp, const unsigned short code, const int pressed) {
    if (!gamepad_has_key(gp, code)) return 0;
    gp->key_remote[code] = (signed char) (pressed != 0);
    const signed char before = gp->key_sent[code];
    send_key(gp, code);
    return before != gp->key_sent[code];
}

int gamepad_remote_hat(struct gamepad *gp, const unsigned short code, const int value) {
    const int index = hat_index(code);
    if (!gamepad_has_hat(gp) || index < 0) return 0;
    gp->hat_remote[index] = value;
    const int before = gp->hat_sent[index];
    send_hat(gp, index);
    return before != gp->hat_sent[index];
}

int gamepad_has_stick_axis(const struct gamepad *gp, const unsigned short code) {
    const int index = stick_index(code);
    return gp && index >= 0 && gp->stick_present[index];
}

int gamepad_remote_stick(struct gamepad *gp, const unsigned short code, const int value) {
    const int index = stick_index(code);
    if (!gp || index < 0 || !gp->stick_present[index]) return 0;

    const int centre = stick_centre(gp, index);
    const long span = value >= 0 ? gp->stick_max[index] - centre : centre - gp->stick_min[index];
    gp->stick_remote[index] = centre + (int) ((long) value * span / 32767);

    const int before = gp->stick_sent[index];
    send_stick(gp, index);
    return before != gp->stick_sent[index];
}

int gamepad_lock_physical(struct gamepad *gp, const int locked) {
    if (!gp || gp->physical_locked == (locked != 0)) return 0;
    gp->physical_locked = locked != 0;

    const size_t before = gp->pending_count;
    for (size_t i = 0; i < gp->key_count; ++i)
        if (gp->keys[i] < KEY_CNT) send_key(gp, gp->keys[i]);
    if (gp->has_hat) {
        send_hat(gp, 0);
        send_hat(gp, 1);
    }
    send_sticks(gp);
    return gp->pending_count != before;
}

void gamepad_invert_sticks(struct gamepad *gp, const unsigned int axes) {
    if (!gp || gp->stick_invert == axes) return;
    gp->stick_invert = axes;
    send_sticks(gp);
    gamepad_sync(gp);
}

void gamepad_emit_sw(struct gamepad *gp, const unsigned short code, const int value) {
    emit_event(gp, EV_SW, code, value);
}

void gamepad_sync(struct gamepad *gp) {
    emit_event(gp, EV_SYN, SYN_REPORT, 0);
    flush_events(gp);
}

void gamepad_destroy(struct gamepad *gp) {
    if (!gp) {
        return;
    }
    ioctl(gp->fd, UI_DEV_DESTROY);
    close(gp->fd);
    free(gp);
}

int gamepad_get_fd(struct gamepad *gp) {
    if (!gp) {
        return -1;
    }
    return gp->fd;
}

int gamepad_read_event(struct gamepad *gp, struct input_event *ev) {
    if (!gp || !ev) {
        return -1;
    }
    const ssize_t r = read(gp->fd, ev, sizeof(*ev));
    if (r < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        perror("read uinput");
        return -1;
    }
    if (r == 0) {
        return 0;
    }
    if (r != (ssize_t) sizeof(*ev)) {
        fprintf(stderr, "short read from uinput\n");
        return -1;
    }
    return 1;
}

void gamepad_set_event_observer(struct gamepad *gp, const gamepad_event_observer observer, void *context) {
    if (!gp) {
        return;
    }
    gp->observer = observer;
    gp->observer_context = context;
}

int gamepad_get_event_path(struct gamepad *gp, char *path, const size_t path_size) {
    if (!gp || !path || path_size == 0 || !gp->sysname[0]) {
        return -1;
    }

    char sysfs_path[128];
    if (snprintf(sysfs_path, sizeof(sysfs_path), "/sys/class/input/%s", gp->sysname) >= (int) sizeof(sysfs_path)) {
        return -1;
    }

    DIR *directory = opendir(sysfs_path);
    if (!directory) {
        return -1;
    }

    int result = -1;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, "event", 5) != 0) {
            continue;
        }
        const int length = snprintf(path, path_size, "/dev/input/%s", entry->d_name);
        if (length > 0 && (size_t) length < path_size) {
            result = 0;
        }
        break;
    }
    closedir(directory);
    return result;
}
