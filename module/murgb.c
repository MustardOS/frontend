#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <common/base/options.h>
#include <common/display/colour.h>
#include <common/config/config.h>
#include <common/storage/fileio.h>
#include <common/runtime/init.h>
#include <common/platform/rgb.h>
#include <common/tooling/rgb_args.h>
#include <common/base/strutil.h>
#include <common/display/theme_base.h>

struct mux_config config;
char mux_module[MAX_BUFFER_SIZE];

#define MUOS_CONFIG_PATH "/opt/muos/config/"

#define LED_PATH_SIZE 256

static char led_sys[LED_PATH_SIZE];
static char joy_sys[LED_PATH_SIZE];
static char ser_dev[LED_PATH_SIZE];
static char mcu_dev[LED_PATH_SIZE];

#define SER_BRI 60
#define MCU_BRI 255
#define JOY_BRI 100

#define LOCK_FILE    RUN_PATH "murgb.lock"
#define LOCK_TRIES   60
#define LOCK_WAIT_US 50000

static void die(const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);

    va_end(ap);
    fputc('\n', stderr);

    exit(1);
}

static int clamp(const int v, const int max) {
    if (v < 0) return 0;
    if (v > max) return max;

    return v;
}

static int parse_int(const char *s, const char *what) {
    if (!s || !*s) die("Error: %s is required", what);

    char *end;

    const long v = strtol(s, &end, 10);
    if (*end) die("Error: %s must be numeric (got '%s')", what, s);

    return (int) v;
}

static void wait_for_turn(void) {
    const int fd = open(LOCK_FILE, O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (fd < 0) return;

    for (int i = 0; i < LOCK_TRIES && flock(fd, LOCK_EX | LOCK_NB) != 0; i++)
        usleep(LOCK_WAIT_US);
}

static void load_led_path(char *dest, const char *key) {
    char *text = read_line_char_from(key, 1);
    snprintf(dest, LED_PATH_SIZE, "%s", text ? text : "");
    free(text);
}

static void load_led_paths(void) {
    load_led_path(led_sys, CONF_DEVICE_PATH "led/path_sysfs");
    load_led_path(joy_sys, CONF_DEVICE_PATH "led/path_joypad");
    load_led_path(ser_dev, CONF_DEVICE_PATH "led/path_serial");
    load_led_path(mcu_dev, CONF_DEVICE_PATH "led/path_mcu");
}

static int dir_exists(const char *path) {
    if (!*path) return 0;
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int char_dev_exists(const char *path) {
    if (!*path) return 0;
    struct stat st;
    return stat(path, &st) == 0 && S_ISCHR(st.st_mode);
}

static int write_string(const char *path, const char *value) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;

    const int n = fputs(value, f);
    fclose(f);

    return n < 0 ? -1 : 0;
}

static int sysfs_writable(const char *leaf) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", led_sys, leaf);

    return access(path, W_OK) == 0;
}

static int sysfs_write(const char *leaf, const char *value) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", led_sys, leaf);

    if (access(path, W_OK) != 0) return -1;

    return write_string(path, value);
}

static int sysfs_write_int(const char *leaf, const int v) {
    char buf[32];
    snprintf(buf, sizeof buf, "%d\n", v);

    return sysfs_write(leaf, buf);
}

static int joypad_writable(void) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", joy_sys, "led_set");

    return access(path, W_OK) == 0;
}

static int joypad_write(const char *leaf, const char *value) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", joy_sys, leaf);

    if (access(path, W_OK) != 0) return -1;

    return write_string(path, value);
}

static int joypad_write_int(const char *leaf, const int v) {
    char buf[32];
    snprintf(buf, sizeof buf, "%d\n", v);

    return joypad_write(leaf, buf);
}

static int joypad_level_from_byte(const int brightness) {
    return clamp((clamp(brightness, MCU_BRI) * JOY_BRI + MCU_BRI / 2) / MCU_BRI, JOY_BRI);
}

static int joypad_commit(void) {
    if (joypad_writable()) joypad_write_int("led_set", 1);

    return 0;
}

static int led_key_is(const char *path, const char *value) {
    char *text = read_line_char_from(path, 1);
    const int match = text && strcmp(text, value) == 0;
    free(text);
    return match;
}

static backend_t detect_device_backend(void) {
    if (led_key_is(CONF_DEVICE_PATH "led/backend", "serial")) return be_serial;
    if (led_key_is(CONF_DEVICE_PATH "led/backend", "joypad")) return be_joypad;
    if (led_key_is(CONF_DEVICE_PATH "led/backend", "sysfs")) return be_sysfs;

    return be_auto;
}

static backend_t detect_backend(const backend_t requested) {
    if (requested != be_auto) return requested;

    const backend_t from_device = detect_device_backend();

    if (from_device == be_joypad && dir_exists(joy_sys) && joypad_writable()) return be_joypad;
    if (from_device == be_sysfs && dir_exists(led_sys)) return be_sysfs;
    if (from_device == be_serial && char_dev_exists(ser_dev)) return be_serial;

    if (dir_exists(joy_sys) && joypad_writable()) return be_joypad;
    if (dir_exists(led_sys)) return be_sysfs;
    if (char_dev_exists(ser_dev)) return be_serial;

    die("Error: no supported LED backend found (missing %s, %s and %s)", joy_sys, led_sys, ser_dev);

    return be_auto;
}

#define LEDC_RAW_TOTAL 23

#define BRICK_F2_LED 8
#define BRICK_F1_LED 9

#define BRICK_PRO_RSTICK1_LED_LO 14
#define BRICK_PRO_RSTICK1_LED_HI 15
#define BRICK_PRO_RSTICK2_LED_LO 16
#define BRICK_PRO_RSTICK2_LED_HI 17

#define BRICK_PRO_SHOULDER_L1_LED 18
#define BRICK_PRO_SHOULDER_L2_LED 19
#define BRICK_PRO_SHOULDER_R2_LED 20
#define BRICK_PRO_SHOULDER_R1_LED 21

#define BRICK_SHOULDER_L1_LED 10
#define BRICK_SHOULDER_L2_LED 11
#define BRICK_SHOULDER_R2_LED 12
#define BRICK_SHOULDER_R1_LED 13

static void swap_rg(int *r, int *g) {
    const int t = *r;
    *r = *g;
    *g = t;
}

static int scale_channel(const int v, const int brightness_raw) {
    return clamp(clamp(v, MCU_BRI) * clamp(brightness_raw, MCU_BRI) / MCU_BRI, MCU_BRI);
}

static void write_raw_zone_frame(
    const int rs1_r, const int rs1_g, const int rs1_b, const int rs2_r, const int rs2_g, const int rs2_b,
    const int shoulder_rgb[4][3], const int shoulder_led[4]
) {
    char frame[LEDC_RAW_TOTAL * 7 + 1];
    char *p = frame;

    for (int i = 0; i < LEDC_RAW_TOTAL; i++) {
        int r = 0, g = 0, b = 0;

        if (i >= BRICK_PRO_RSTICK1_LED_LO && i <= BRICK_PRO_RSTICK1_LED_HI) {
            r = rs1_r;
            g = rs1_g;
            b = rs1_b;
        } else if (i >= BRICK_PRO_RSTICK2_LED_LO && i <= BRICK_PRO_RSTICK2_LED_HI) {
            r = rs2_r;
            g = rs2_g;
            b = rs2_b;
        } else {
            for (int k = 0; k < 4; k++) {
                if (i != shoulder_led[k]) continue;
                r = shoulder_rgb[k][0];
                g = shoulder_rgb[k][1];
                b = shoulder_rgb[k][2];
                break;
            }
        }

        p += snprintf(p, 8, "%02X%02X%02X ", clamp(r, MCU_BRI), clamp(g, MCU_BRI), clamp(b, MCU_BRI));
    }

    sysfs_write("frame_hex", frame);
}

static void write_brick_raw_frame(const int f1_rgb[3], const int f2_rgb[3], const int shoulder_rgb[4][3]) {
    static const int led_index[6] = {BRICK_F2_LED,          BRICK_F1_LED,          BRICK_SHOULDER_L1_LED,
                                     BRICK_SHOULDER_L2_LED, BRICK_SHOULDER_R2_LED, BRICK_SHOULDER_R1_LED};
    const int *const rgb[6] = {f2_rgb, f1_rgb, shoulder_rgb[0], shoulder_rgb[1], shoulder_rgb[2], shoulder_rgb[3]};

    char frame[LEDC_RAW_TOTAL * 7 + 1];
    char *p = frame;

    for (int i = 0; i < LEDC_RAW_TOTAL; i++) {
        int r = 0, g = 0, b = 0;

        for (int k = 0; k < 6; k++) {
            if (i != led_index[k]) continue;
            r = rgb[k][0];
            g = rgb[k][1];
            b = rgb[k][2];
            break;
        }

        p += snprintf(p, 8, "%02X%02X%02X ", clamp(r, MCU_BRI), clamp(g, MCU_BRI), clamp(b, MCU_BRI));
    }

    sysfs_write("frame_hex", frame);
}

static void hex3(char *out, int r, int g, int b);

static int serial_fd = -1;

static int mcu_already_powered(void) {
    FILE *f = fopen(mcu_dev, "r");
    if (!f) return 0;

    char buf[8] = {0};
    const char *got = fgets(buf, sizeof buf, f);
    fclose(f);

    return got && buf[0] == '1';
}

static void serial_prepare(void) {
    const int mcu_was_on = mcu_already_powered();

    if (access(mcu_dev, W_OK) == 0) write_string(mcu_dev, "1\n");

    serial_fd = open(ser_dev, O_WRONLY | O_NOCTTY);
    if (serial_fd < 0) die("Error: cannot open %s: %s", ser_dev, strerror(errno));

    struct termios tio;
    if (tcgetattr(serial_fd, &tio) == 0) {
        cfmakeraw(&tio);

        cfsetispeed(&tio, B115200);
        cfsetospeed(&tio, B115200);

        tio.c_cflag |= CLOCAL | CREAD | CS8;
        tio.c_cflag &= ~(PARENB | CSTOPB);
        tio.c_lflag &= ~(ICANON | ECHO | ISIG);
        tio.c_oflag &= ~OPOST;

        tcsetattr(serial_fd, TCSANOW, &tio);
    }

    if (!mcu_was_on) sleep(1);
}

static uint8_t checksum_u8(const uint8_t *bytes, const size_t n) {
    unsigned sum = 0;
    for (size_t i = 0; i < n; i++)
        sum += bytes[i];
    return (uint8_t) (sum & 0xff);
}

static void serial_write_bytes(const uint8_t *bytes, const size_t n) {
    if (serial_fd < 0) return;

    const ssize_t w = write(serial_fd, bytes, n);
    (void) w;
}

static void serial_send_static(
    const int brightness, const int rr, const int rg, const int rb, const int lr, const int lg, const int lb
) {
    uint8_t buf[51];
    size_t i = 0;

    buf[i++] = 1;
    buf[i++] = (uint8_t) clamp(brightness, MCU_BRI);

    for (int k = 0; k < 8; k++) {
        buf[i++] = (uint8_t) clamp(rr, MCU_BRI);
        buf[i++] = (uint8_t) clamp(rg, MCU_BRI);
        buf[i++] = (uint8_t) clamp(rb, MCU_BRI);
    }

    for (int k = 0; k < 8; k++) {
        buf[i++] = (uint8_t) clamp(lr, MCU_BRI);
        buf[i++] = (uint8_t) clamp(lg, MCU_BRI);
        buf[i++] = (uint8_t) clamp(lb, MCU_BRI);
    }

    buf[i] = checksum_u8(buf, i);
    serial_write_bytes(buf, i + 1);
}

static int effect_map_sysfs(const int mode) {
    return mode == 1 ? 4 : -1;
}

static int env_int(const char *name, const int fallback) {
    const char *v = getenv(name);

    if (!v || !*v) return fallback;

    char *end;
    const long n = strtol(v, &end, 10);

    return *end ? fallback : (int) n;
}

static void hex3(char *out, const int r, const int g, const int b) {
    snprintf(out, 16, "%02X%02X%02X ", clamp(r, MCU_BRI), clamp(g, MCU_BRI), clamp(b, MCU_BRI));
}

static int apply_sysfs(int mode, int brightness_raw, int argc, char **argv, const flags_t *fl);

static int apply_serial(int mode, int brightness, int argc, char **argv);

static int apply_joypad(int mode, int brightness, int argc, char **argv);

static int read_config_int(const char *leaf, const int fallback) {
    char path[512];
    snprintf(path, sizeof path, "%s%s", MUOS_CONFIG_PATH, leaf);

    FILE *f = fopen(path, "r");
    if (!f) return fallback;

    char buf[32];
    char *got = fgets(buf, sizeof buf, f);
    fclose(f);

    if (!got) return fallback;

    char *end;
    const long v = strtol(buf, &end, 10);
    if (end == buf) return fallback;

    return (int) v;
}

static void dispatch_off(void) {
    const backend_t use = detect_backend(be_auto);
    flags_t fl;

    fl.dur_all = fl.dur_l = fl.dur_r = fl.dur_m = fl.dur_f1 = fl.dur_f2 = -1;
    fl.cyc_all = fl.cyc_l = fl.cyc_r = fl.cyc_m = fl.cyc_f1 = fl.cyc_f2 = INT32_MIN;

    if (use == be_joypad) {
        if (!dir_exists(joy_sys)) die("Error: JOYPAD backend selected but %s not present.", joy_sys);

        joypad_write_int("led_switch", 0);
        joypad_commit();

        return;
    }

    if (use == be_sysfs) {
        if (!dir_exists(led_sys)) die("Error: SYSFS backend selected but %s not present.", led_sys);

        char *zero_argv[] = {
            "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0", "0",
        };

        apply_sysfs(1, 0, 15, zero_argv, &fl);
        return;
    }

    if (!char_dev_exists(ser_dev)) die("Error: SERIAL backend selected but %s not present.", ser_dev);

    char *zero_argv[] = {"0", "0", "0", "0", "0", "0"};
    apply_serial(1, 0, 6, zero_argv);

    if (serial_fd >= 0) {
        close(serial_fd);
        serial_fd = -1;
    }

    if (access(mcu_dev, W_OK) == 0) write_string(mcu_dev, "0\n");
}

static backend_t restore_backend_from_config(const int saved) {
    switch (saved) {
        case 1:
            return be_sysfs;
        case 2:
            return be_serial;
        case 3:
            return be_joypad;
        default:
            return be_auto;
    }
}

typedef struct {
    int backend;
    rgb_colour_t col_l, col_r, col_m, col_f1, col_f2, col_rs1, col_rs2;
    rgb_colour_t col_shl1, col_shl2, col_shr2, col_shr1;
    int bright_l, bright_r, bright_m, bright_f1, bright_f2, bright_rs1, bright_rs2;
    int bright_shl1, bright_shl2, bright_shr2, bright_shr1;
} rgb_restore_state_t;

static void trim_trailing_cr(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
}

static int get_theme_rgb_path(char *rgb_path) {
    const char *base = get_theme_base();

    char active_path[MAX_BUFFER_SIZE];
    const char *active_parts[] = {base, "active.txt"};
    if (!path_join_checked(active_path, sizeof(active_path), active_parts, 2)) return 0;

    if (file_exist(active_path)) {
        char *line = read_line_char_from(active_path, 1);
        char alt[MAX_BUFFER_SIZE];
        const int copied = str_copy_checked(alt, sizeof(alt), line ? line : "");
        free(line);
        if (!copied) return 0;
        trim_trailing_cr(alt);

        const char *alternate_parts[] = {base, "alternate", "rgb", alt};
        if (!path_join_checked(rgb_path, MAX_BUFFER_SIZE, alternate_parts, 4)) return 0;
        return dir_exists(rgb_path);
    }

    const char *default_parts[] = {base, "rgb"};
    if (!path_join_checked(rgb_path, MAX_BUFFER_SIZE, default_parts, 2)) return 0;
    return dir_exists(rgb_path);
}

static void load_saved_rgb_state(rgb_restore_state_t *st) {
    st->backend = read_config_int("settings/rgb/backend", 0);

    st->col_l = *rgb_colour_at(read_config_int("settings/rgb/colour_l", 0));
    st->bright_l = read_config_int("settings/rgb/bright_l", 255);

    st->col_r = *rgb_colour_at(read_config_int("settings/rgb/colour_r", 0));
    st->bright_r = read_config_int("settings/rgb/bright_r", 255);

    st->col_m = *rgb_colour_at(read_config_int("settings/rgb/colour_m", 0));
    st->bright_m = read_config_int("settings/rgb/bright_m", 255);

    st->col_f1 = *rgb_colour_at(read_config_int("settings/rgb/colour_f1", 0));
    st->bright_f1 = read_config_int("settings/rgb/bright_f1", 255);

    st->col_f2 = *rgb_colour_at(read_config_int("settings/rgb/colour_f2", 0));
    st->bright_f2 = read_config_int("settings/rgb/bright_f2", 255);

    st->col_rs1 = *rgb_colour_at(read_config_int("settings/rgb/colour_rs1", 0));
    st->bright_rs1 = read_config_int("settings/rgb/bright_rs1", 255);

    st->col_rs2 = *rgb_colour_at(read_config_int("settings/rgb/colour_rs2", 0));
    st->bright_rs2 = read_config_int("settings/rgb/bright_rs2", 255);

    st->col_shl1 = *rgb_colour_at(read_config_int("settings/rgb/colour_shl1", 0));
    st->bright_shl1 = read_config_int("settings/rgb/bright_shl1", 255);

    st->col_shl2 = *rgb_colour_at(read_config_int("settings/rgb/colour_shl2", 0));
    st->bright_shl2 = read_config_int("settings/rgb/bright_shl2", 255);

    st->col_shr2 = *rgb_colour_at(read_config_int("settings/rgb/colour_shr2", 0));
    st->bright_shr2 = read_config_int("settings/rgb/bright_shr2", 255);

    st->col_shr1 = *rgb_colour_at(read_config_int("settings/rgb/colour_shr1", 0));
    st->bright_shr1 = read_config_int("settings/rgb/bright_shr1", 255);
}

static int dispatch_wire_command(
    const backend_t use, const int wire_mode, const int bright_byte, const int n, char **argv_buf, const flags_t *fl
) {
    if (use == be_joypad) {
        if (!dir_exists(joy_sys)) die("Error: JOYPAD backend selected but %s not present!", joy_sys);
        return apply_joypad(wire_mode, bright_byte, n, argv_buf);
    }

    if (use == be_sysfs) {
        if (!dir_exists(led_sys)) die("Error: SYSFS backend selected but %s not present!", led_sys);
        return apply_sysfs(wire_mode, bright_byte, n, argv_buf, fl);
    }

    if (!char_dev_exists(ser_dev)) die("Error: SERIAL backend selected but %s not present!", ser_dev);
    const int rc = apply_serial(wire_mode, bright_byte, n, argv_buf);

    if (serial_fd >= 0) {
        close(serial_fd);
        serial_fd = -1;
    }

    return rc;
}

static void load_theme_rgb_state(rgb_restore_state_t *st) {
    char rgb_path[MAX_BUFFER_SIZE];
    rgb_colour_t col_l = rgb_colours[0];
    rgb_colour_t col_r = rgb_colours[0];

    if (get_theme_rgb_path(rgb_path)) {
        char path[MAX_BUFFER_SIZE];
        const char *left_parts[] = {rgb_path, "colour_l"};
        const char *right_parts[] = {rgb_path, "colour_r"};

        if (path_join_checked(path, sizeof(path), left_parts, 2))
            read_rgb_colour_from_file(path, &col_l, &rgb_colours[0]);

        if (path_join_checked(path, sizeof(path), right_parts, 2)) read_rgb_colour_from_file(path, &col_r, &col_l);
    }

    const int bright_theme = read_config_int("settings/rgb/bright_theme", 255);

    st->backend = read_config_int("settings/rgb/backend", 0);

    st->col_l = col_l;
    st->col_m = col_l;
    st->col_f1 = col_l;
    st->col_shl1 = col_l;
    st->col_shl2 = col_l;

    st->col_r = col_r;
    st->col_f2 = col_r;
    st->col_rs1 = col_r;
    st->col_rs2 = col_r;
    st->col_shr2 = col_r;
    st->col_shr1 = col_r;

    st->bright_l = st->bright_r = st->bright_m = st->bright_f1 = st->bright_f2 = bright_theme;
    st->bright_rs1 = st->bright_rs2 = st->bright_shl1 = st->bright_shl2 = bright_theme;
    st->bright_shr2 = st->bright_shr1 = bright_theme;
}

static int dispatch_restore(void) {
    const int saved_mode = read_config_int("settings/rgb/mode", RGB_MODE_OFF);

    if (saved_mode == RGB_MODE_OFF) {
        dispatch_off();
        return 0;
    }

    rgb_restore_state_t st;
    if (saved_mode == RGB_MODE_THEME_SUPPLIED) {
        load_theme_rgb_state(&st);
    } else {
        load_saved_rgb_state(&st);
    }

    backend_t use = detect_backend(restore_backend_from_config(st.backend));

    if (use == be_serial && led_key_is(CONF_DEVICE_PATH "led/mirror_lr", "1")) {
        st.col_r = st.col_l;
        st.bright_r = st.bright_l;
    }

    flags_t fl;
    fl.dur_all = fl.dur_l = fl.dur_r = fl.dur_m = fl.dur_f1 = fl.dur_f2 = -1;
    fl.cyc_all = fl.cyc_l = fl.cyc_r = fl.cyc_m = fl.cyc_f1 = fl.cyc_f2 = INT32_MIN;

    char num_buf[33][8];
    char *argv_buf[33];
    int n = 0;

#define PUSH(v)                                                                                                        \
    do {                                                                                                               \
        snprintf(num_buf[n], sizeof num_buf[n], "%d", (v));                                                            \
        argv_buf[n] = num_buf[n];                                                                                      \
        n++;                                                                                                           \
    } while (0)
#define PUSH_ZONE(col, bri)                                                                                            \
    do {                                                                                                               \
        PUSH(scale_channel((col).r, (bri)));                                                                           \
        PUSH(scale_channel((col).g, (bri)));                                                                           \
        PUSH(scale_channel((col).b, (bri)));                                                                           \
    } while (0)

    if (use == be_sysfs) {
        PUSH_ZONE(st.col_l, st.bright_l);
        PUSH_ZONE(st.col_r, st.bright_r);
        PUSH_ZONE(st.col_m, st.bright_m);
        PUSH_ZONE(st.col_f1, st.bright_f1);
        PUSH_ZONE(st.col_f2, st.bright_f2);
        PUSH_ZONE(st.col_rs1, st.bright_rs1);
        PUSH_ZONE(st.col_rs2, st.bright_rs2);
        PUSH_ZONE(st.col_shl1, st.bright_shl1);
        PUSH_ZONE(st.col_shl2, st.bright_shl2);
        PUSH_ZONE(st.col_shr2, st.bright_shr2);
        PUSH_ZONE(st.col_shr1, st.bright_shr1);
    } else if (use == be_serial) {
        PUSH_ZONE(st.col_r, st.bright_r);
        PUSH_ZONE(st.col_l, st.bright_l);
    } else {
        PUSH_ZONE(st.col_l, st.bright_l);
        PUSH_ZONE(st.col_r, st.bright_r);
    }

#undef PUSH_ZONE
#undef PUSH

    return dispatch_wire_command(use, 1, MCU_BRI, n, argv_buf, &fl);
}

static int apply_sysfs(const int mode, const int brightness_raw, const int argc, char **argv, const flags_t *fl) {
    if (effect_map_sysfs(mode) < 0) die("Invalid mode for SYSFS: %d (1)", mode);
    const int bri = clamp(brightness_raw * SER_BRI / MCU_BRI, SER_BRI);

    if (argc < 3) {
        fprintf(
            stderr, "SYSFS usage: murgb -b sysfs 1 <brightness 0-255> "
                    "<L_r L_g L_b> [<R_r R_g R_b>] [M_r M_g M_b] [F1_r F1_g F1_b] [F2_r F2_g F2_b] "
                    "[RS1_r RS1_g RS1_b] [RS2_r RS2_g RS2_b] "
                    "[SHL1_r SHL1_g SHL1_b] [SHL2_r SHL2_g SHL2_b] [SHR2_r SHR2_g SHR2_b] [SHR1_r SHR1_g SHR1_b]\n"
        );
        return 1;
    }

    const int lr = parse_int(argv[0], "L_r");
    const int lg = parse_int(argv[1], "L_g");
    const int lb = parse_int(argv[2], "L_b");

    const int rr = argc >= 6 ? parse_int(argv[3], "R_r") : lr;
    const int rg = argc >= 6 ? parse_int(argv[4], "R_g") : lg;
    const int rb = argc >= 6 ? parse_int(argv[5], "R_b") : lb;

    const int mr = argc >= 9 ? parse_int(argv[6], "M_r") : lr;
    const int mg = argc >= 9 ? parse_int(argv[7], "M_g") : lg;
    const int mb = argc >= 9 ? parse_int(argv[8], "M_b") : lb;

    const int f1_r = argc >= 12 ? parse_int(argv[9], "F1_r") : lr;
    const int f1_g = argc >= 12 ? parse_int(argv[10], "F1_g") : lg;
    const int f1_b = argc >= 12 ? parse_int(argv[11], "F1_b") : lb;

    const int f2_r = argc >= 15 ? parse_int(argv[12], "F2_r") : rr;
    const int f2_g = argc >= 15 ? parse_int(argv[13], "F2_g") : rg;
    const int f2_b = argc >= 15 ? parse_int(argv[14], "F2_b") : rb;

    const int rs1_r = argc >= 18 ? parse_int(argv[15], "RS1_r") : rr;
    const int rs1_g = argc >= 18 ? parse_int(argv[16], "RS1_g") : rg;
    const int rs1_b = argc >= 18 ? parse_int(argv[17], "RS1_b") : rb;

    const int rs2_r = argc >= 21 ? parse_int(argv[18], "RS2_r") : rs1_r;
    const int rs2_g = argc >= 21 ? parse_int(argv[19], "RS2_g") : rs1_g;
    const int rs2_b = argc >= 21 ? parse_int(argv[20], "RS2_b") : rs1_b;

    const int shl1_r = argc >= 24 ? parse_int(argv[21], "SHL1_r") : f1_r;
    const int shl1_g = argc >= 24 ? parse_int(argv[22], "SHL1_g") : f1_g;
    const int shl1_b = argc >= 24 ? parse_int(argv[23], "SHL1_b") : f1_b;

    const int shl2_r = argc >= 27 ? parse_int(argv[24], "SHL2_r") : shl1_r;
    const int shl2_g = argc >= 27 ? parse_int(argv[25], "SHL2_g") : shl1_g;
    const int shl2_b = argc >= 27 ? parse_int(argv[26], "SHL2_b") : shl1_b;

    const int shr2_r = argc >= 30 ? parse_int(argv[27], "SHR2_r") : f2_r;
    const int shr2_g = argc >= 30 ? parse_int(argv[28], "SHR2_g") : f2_g;
    const int shr2_b = argc >= 30 ? parse_int(argv[29], "SHR2_b") : f2_b;

    const int shr1_r = argc >= 33 ? parse_int(argv[30], "SHR1_r") : shr2_r;
    const int shr1_g = argc >= 33 ? parse_int(argv[31], "SHR1_g") : shr2_g;
    const int shr1_b = argc >= 33 ? parse_int(argv[32], "SHR1_b") : shr2_b;

    char hex_l[16];
    char hex_r[16];
    char hex_m[16];
    char hex_f1[16];
    char hex_f2[16];

    const int tui_brick_pro = led_key_is(CONF_DEVICE_PATH "led/frame", "brick-pro");
    const int tui_brick = led_key_is(CONF_DEVICE_PATH "led/frame", "brick");
    const int channel_grb = led_key_is(CONF_DEVICE_PATH "led/channel_order", "grb");

    int hex_lr_r = lr, hex_lr_g = lg;
    int hex_rr_r = rr, hex_rr_g = rg;
    if (channel_grb) {
        swap_rg(&hex_lr_r, &hex_lr_g);
        swap_rg(&hex_rr_r, &hex_rr_g);
    }

    hex3(hex_l, hex_lr_r, hex_lr_g, lb);
    hex3(hex_r, hex_rr_r, hex_rr_g, rb);
    hex3(hex_m, mr, mg, mb);
    hex3(hex_f1, f1_r, f1_g, f1_b);
    hex3(hex_f2, f2_r, f2_g, f2_b);

    sysfs_write_int("max_scale", bri);

    const int same_lr = strcmp(hex_l, hex_r) == 0;
    if (same_lr && sysfs_writable("effect_rgb_hex_lr")) {
        sysfs_write("effect_rgb_hex_lr", hex_l);
    } else {
        sysfs_write("effect_rgb_hex_l", hex_l);
        sysfs_write("effect_rgb_hex_r", hex_r);
    }

    sysfs_write("effect_rgb_hex_m", hex_m);
    sysfs_write("effect_rgb_hex_f1", hex_f1);
    sysfs_write("effect_rgb_hex_f2", hex_f2);

    const int dur_all = fl->dur_all >= 0 ? fl->dur_all : env_int("LED_DUR", 1000);

    const int dur_l = fl->dur_l >= 0 ? fl->dur_l : env_int("LED_DUR_L", dur_all);
    const int dur_r = fl->dur_r >= 0 ? fl->dur_r : env_int("LED_DUR_R", dur_all);
    const int dur_m = fl->dur_m >= 0 ? fl->dur_m : env_int("LED_DUR_M", dur_all);
    const int dur_f1 = fl->dur_f1 >= 0 ? fl->dur_f1 : env_int("LED_DUR_F1", dur_all);
    const int dur_f2 = fl->dur_f2 >= 0 ? fl->dur_f2 : env_int("LED_DUR_F2", dur_all);

    const int cyc_all = fl->cyc_all != INT32_MIN ? fl->cyc_all : env_int("LED_CYCLES", -1);
    const int cyc_l = fl->cyc_l != INT32_MIN ? fl->cyc_l : env_int("LED_CYCLES_L", cyc_all);
    const int cyc_r = fl->cyc_r != INT32_MIN ? fl->cyc_r : env_int("LED_CYCLES_R", cyc_all);
    const int cyc_m = fl->cyc_m != INT32_MIN ? fl->cyc_m : env_int("LED_CYCLES_M", cyc_all);
    const int cyc_f1 = fl->cyc_f1 != INT32_MIN ? fl->cyc_f1 : env_int("LED_CYCLES_F1", cyc_all);
    const int cyc_f2 = fl->cyc_f2 != INT32_MIN ? fl->cyc_f2 : env_int("LED_CYCLES_F2", cyc_all);

    if (sysfs_writable("effect_duration_lr") && dur_l == dur_r) {
        sysfs_write_int("effect_duration_lr", dur_l);
    } else {
        sysfs_write_int("effect_duration_l", dur_l);
        sysfs_write_int("effect_duration_r", dur_r);
    }

    sysfs_write_int("effect_duration_m", dur_m);
    sysfs_write_int("effect_duration_f1", dur_f1);
    sysfs_write_int("effect_duration_f2", dur_f2);

    if (sysfs_writable("effect_cycles_lr") && cyc_l == cyc_r) {
        sysfs_write_int("effect_cycles_lr", cyc_l);
    } else {
        sysfs_write_int("effect_cycles_l", cyc_l);
        sysfs_write_int("effect_cycles_r", cyc_r);
    }

    sysfs_write_int("effect_cycles_m", cyc_m);
    sysfs_write_int("effect_cycles_f1", cyc_f1);
    sysfs_write_int("effect_cycles_f2", cyc_f2);

    const int effect = effect_map_sysfs(mode);

    if (tui_brick) {
        sysfs_write_int("effect_l", 0);
        sysfs_write_int("effect_r", 0);
        sysfs_write_int("effect_f1", 0);
        sysfs_write_int("effect_f2", 0);
    } else if (same_lr && sysfs_writable("effect_lr")) {
        sysfs_write_int("effect_lr", effect);
    } else {
        sysfs_write_int("effect_l", effect);
        sysfs_write_int("effect_r", effect);
    }

    sysfs_write_int("effect_m", effect);

    if (!tui_brick) {
        sysfs_write_int("effect_f1", effect);
        sysfs_write_int("effect_f2", effect);
    }

    sysfs_write("effect_enable", "1\n");

    if (tui_brick_pro || tui_brick) {
        const int shoulder_rgb[4][3] = {
            {scale_channel(shl1_r, brightness_raw), scale_channel(shl1_g, brightness_raw),
             scale_channel(shl1_b, brightness_raw)},
            {scale_channel(shl2_r, brightness_raw), scale_channel(shl2_g, brightness_raw),
             scale_channel(shl2_b, brightness_raw)},
            {scale_channel(shr2_r, brightness_raw), scale_channel(shr2_g, brightness_raw),
             scale_channel(shr2_b, brightness_raw)},
            {scale_channel(shr1_r, brightness_raw), scale_channel(shr1_g, brightness_raw),
             scale_channel(shr1_b, brightness_raw)},
        };

        if (tui_brick_pro) {
            static const int pro_shoulder_led[4] = {
                BRICK_PRO_SHOULDER_L1_LED, BRICK_PRO_SHOULDER_L2_LED, BRICK_PRO_SHOULDER_R2_LED,
                BRICK_PRO_SHOULDER_R1_LED
            };

            int sc_rs1_r = scale_channel(rs1_r, brightness_raw);
            int sc_rs1_g = scale_channel(rs1_g, brightness_raw);
            const int sc_rs1_b = scale_channel(rs1_b, brightness_raw);
            swap_rg(&sc_rs1_r, &sc_rs1_g);

            int sc_rs2_r = scale_channel(rs2_r, brightness_raw);
            int sc_rs2_g = scale_channel(rs2_g, brightness_raw);
            const int sc_rs2_b = scale_channel(rs2_b, brightness_raw);
            swap_rg(&sc_rs2_r, &sc_rs2_g);

            write_raw_zone_frame(
                sc_rs1_r, sc_rs1_g, sc_rs1_b, sc_rs2_r, sc_rs2_g, sc_rs2_b, shoulder_rgb, pro_shoulder_led
            );
        } else {
            const int f1_rgb[3] = {
                scale_channel(f1_r, brightness_raw), scale_channel(f1_g, brightness_raw),
                scale_channel(f1_b, brightness_raw)
            };
            const int f2_rgb[3] = {
                scale_channel(f2_r, brightness_raw), scale_channel(f2_g, brightness_raw),
                scale_channel(f2_b, brightness_raw)
            };

            write_brick_raw_frame(f1_rgb, f2_rgb, shoulder_rgb);
        }
    }

    printf("LED mode %d applied (SYSFS) brightness=%d\n", mode, bri);

    return 0;
}

static int apply_joypad(const int mode, const int brightness, const int argc, char **argv) {
    if (mode != 1) die("Invalid mode for JOYPAD: %d (1)", mode);

    const int level = joypad_level_from_byte(brightness);

    if (level <= 0) {
        joypad_write_int("led_switch", 0);
        joypad_commit();

        printf("LED off (JOYPAD)\n");

        return 0;
    }

    if (argc < 3) {
        fprintf(stderr, "JOYPAD usage: murgb -b joypad 1 <brightness> <R G B>\n");
        return 1;
    }

    const int lr = clamp(parse_int(argv[0], "R"), MCU_BRI);
    const int lg = clamp(parse_int(argv[1], "G"), MCU_BRI);
    const int lb = clamp(parse_int(argv[2], "B"), MCU_BRI);

    const int lr2 = argc >= 6 ? clamp(parse_int(argv[3], "R2"), MCU_BRI) : lr;
    const int lg2 = argc >= 6 ? clamp(parse_int(argv[4], "G2"), MCU_BRI) : lg;
    const int lb2 = argc >= 6 ? clamp(parse_int(argv[5], "B2"), MCU_BRI) : lb;

    const int enabled = lr || lg || lb || lr2 || lg2 || lb2;

    if (!enabled) {
        joypad_write_int("led_switch", 0);
        joypad_commit();

        printf("LED off (JOYPAD)\n");

        return 0;
    }

    joypad_write_int("led_switch", 1);
    joypad_write_int("led_level", level);
    joypad_write_int("led_sync_colour", 0);

    joypad_write_int("custum_rgb_r", lr);
    joypad_write_int("custum_rgb_g", lg);
    joypad_write_int("custum_rgb_b", lb);

    joypad_write_int("Led_rgb_r1", lr);
    joypad_write_int("Led_rgb_g1", lg);
    joypad_write_int("Led_rgb_b1", lb);

    joypad_write_int("Led_rgb_r2", lr2);
    joypad_write_int("Led_rgb_g2", lg2);
    joypad_write_int("Led_rgb_b2", lb2);

    joypad_write_int("led_mode", 1);
    joypad_commit();

    printf("LED mode %d set with brightness %d (JOYPAD)\n", mode, level);

    return 0;
}

static int apply_serial(const int mode, const int brightness, const int argc, char **argv) {
    if (mode != 1) die("Invalid mode for SERIAL: %d (1)", mode);

    const int bri = clamp(brightness, MCU_BRI);
    serial_prepare();

    if (argc != 6) {
        fprintf(
            stderr, "SERIAL usage: murgb -b serial 1 <brightness> "
                    "<right_r> <right_g> <right_b> <left_r> <left_g> <left_b>\n"
        );
        return 1;
    }

    const int rr = parse_int(argv[0], "right_r");
    const int rg = parse_int(argv[1], "right_g");
    const int rb = parse_int(argv[2], "right_b");

    const int lr = parse_int(argv[3], "left_r");
    const int lg = parse_int(argv[4], "left_g");
    const int lb = parse_int(argv[5], "left_b");

    serial_send_static(bri, rr, rg, rb, lr, lg, lb);
    printf("LED mode %d set with brightness %d (SERIAL)\n", mode, bri);

    return 0;
}

static void usage(void) {
    fputs(
        "Usage:\n"
        "  murgb [-b auto|sysfs|serial|joypad] [--dur MS] [--dur-l MS] [--dur-r MS]\n"
        "        [--dur-m MS] [--dur-f1 MS] [--dur-f2 MS]\n"
        "        [--cycles N] [--cycles-l N] [--cycles-r N] [--cycles-m N]\n"
        "        [--cycles-f1 N] [--cycles-f2 N]\n"
        "        <mode> <brightness> [args...]\n"
        "\n"
        "  murgb off       Blank the lights.  Persistent settings are kept\n"
        "                  intact for a later `restore`.  Takes no other args.\n"
        "  murgb restore   Re-apply whatever the muxrgb frontend last saved\n"
        "                  (read from " MUOS_CONFIG_PATH "settings/rgb/).\n"
        "                  Useful for boot, suspend resume, etc.  Takes no\n"
        "                  other args.\n"
        "\nBackends (paths from " CONF_DEVICE_PATH "led/path_*):\n"
        "  AUTO   : prefer JOYPAD if present, else SYSFS, else SERIAL\n",
        stderr
    );
}

int main(const int argc, char **argv) {
    murgb_args args;
    if (murgb_args_parse(argc, argv, &args) != 0) {
        if (args.invalid_argument) fprintf(stderr, "Invalid argument: %s\n", args.invalid_argument);
        usage();
        return 1;
    }
    if (args.command == rgb_command_help) {
        usage();
        return 0;
    }

    load_config(&config);
    load_led_paths();
    if ((args.command == rgb_command_off || args.command == rgb_command_restore)
        && read_config_int("settings/rgb/mode", RGB_MODE_OFF) == RGB_MODE_EXTERNAL)
        return 0;

    wait_for_turn();

    if (args.command == rgb_command_off) {
        dispatch_off();
        return 0;
    }
    if (args.command == rgb_command_restore) return dispatch_restore();

    const backend_t use = detect_backend(args.backend);

    return dispatch_wire_command(use, args.mode, args.brightness, args.value_count, args.values, &args.flags);
}
