#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <common/platform/battery.h>
#include <common/storage/fileio.h>
#include <common/ui/common.h>
#include <common/runtime/init.h>
#include <common/config/config.h>
#include <common/platform/device.h>
#include <common/display/theme.h>
#include <common/base/options.h>
#include <common/runtime/log.h>

#define BATTERY_DEVICE_CONFIG "/opt/muos/device/config/battery"
#define BATTERY_RUN_DIRECTORY "/run/muos/battery"

#define BATTERY_CAPACITY_FILE BATTERY_RUN_DIRECTORY "/capacity"
#define BATTERY_VOLTAGE_FILE  BATTERY_RUN_DIRECTORY "/voltage"
#define BATTERY_CHARGING_FILE BATTERY_RUN_DIRECTORY "/charging"

#define BATTERY_VOLT_MIN BATTERY_DEVICE_CONFIG "/volt_min"
#define BATTERY_VOLT_MAX BATTERY_DEVICE_CONFIG "/volt_max"

#define BATTERY_CURVE_FILE BATTERY_DEVICE_CONFIG "/curve"

#define BATTERY_CAPACITY_PREFIX "capacity_"
#define BATTERY_CHARGING_PREFIX "capacity_charging_"

#define BATTERY_CURVE_POINTS         10
#define BATTERY_LOAD_COMPENSATION_MV 20
#define BATTERY_VOLTAGE_DEADBAND_MV  8

#define BATTERY_I2C_PREFIX  "i2c:"
#define BATTERY_I2C_TIMEOUT 5

#define BATTERY_SAR_PREFIX "sar:"
#define BATTERY_SAR_DEVICE "/dev/sar"
#define BATTERY_SAR_START  _IO('a', 0)
#define BATTERY_SAR_READ   _IO('a', 1)

#define BATTERY_ZERO_VOLTAGE "0.00 V"
#define BATTERY_GOOD_VOLTAGE "%.2f V"

#define BATTERY_PERCENT_JUMP      4
#define BATTERY_PERCENT_STEP_UP   2
#define BATTERY_PERCENT_STEP_DOWN 1
#define BATTERY_REPORTED_STEP     2
#define BATTERY_REVERSE_SAMPLES   4

#define BATTERY_ZERO_GAP_MAX     30
#define BATTERY_REPORTED_GAP_MAX 60

#define BATTERY_VOLTAGE_SAMPLES 5
#define BATTERY_WARMUP_CYCLES   3

typedef struct {
    int mv;
} battery_curve_point_t;

static int battery_daemon_mode = 0;

static char daemon_voltage_path[256];
static char daemon_capacity_path[256];
static char daemon_charger_path[256];
static char daemon_charge_counter_path[256];
static char daemon_charge_full_path[256];
static char daemon_status_path[256];

static int battery_volt_min = 0;
static int battery_volt_max = 0;

static const char *voltage_path;
static const char *capacity_path;

static int battery_percent;
static int battery_percent_valid;

static char voltage_string[10] = BATTERY_ZERO_VOLTAGE;

static int last_ui_percent = -1;
static int last_ui_charging = -1;

static int last_written_capacity = -1;
static int last_written_voltage = -1;
static int last_written_charging = -1;

static int filtered_voltage_mv = 0;
static int last_percent_source_mv = -1;
static int battery_warmup = BATTERY_WARMUP_CYCLES;
static int reported_reverse_percent = -1;
static int reported_reverse_count = 0;

static int voltage_samples[BATTERY_VOLTAGE_SAMPLES];
static int voltage_sample_index = 0;
static int voltage_sample_count = 0;

static battery_curve_point_t battery_curve[BATTERY_CURVE_POINTS];

int battery_is_available(void) {
    return device.battery.capacity[0] != '\0' || device.battery.voltage[0] != '\0';
}

static unsigned char *battery_lookup = NULL;
static int battery_lookup_size = 0;
static int battery_curve_valid = 0;

static int load_curve_file(const char *path, battery_curve_point_t *curve) {
    if (!*path) return 0;

    char *data = read_all_char_from(path);
    if (!data) return 0;

    const char *p = data;
    int i = 0;

    while (*p && i < BATTERY_CURVE_POINTS) {
        char *end;
        const long mv = strtol(p, &end, 10);

        if (p == end) {
            while (*p && *p != '\n')
                p++;
            if (*p) p++;
            continue;
        }

        curve[i].mv = (int) mv;
        i++;
        p = end;
    }

    free(data);

    if (i != BATTERY_CURVE_POINTS) return 0;
    for (i = 1; i < BATTERY_CURVE_POINTS; i++)
        if (curve[i].mv >= curve[i - 1].mv) return 0;

    return 1;
}

void battery_set_daemon_mode(const int enable) {
    battery_daemon_mode = enable;
}

static void load_daemon_battery_config(void) {
    daemon_charger_path[0] = '\0';
    daemon_capacity_path[0] = '\0';
    daemon_voltage_path[0] = '\0';
    daemon_charge_counter_path[0] = '\0';
    daemon_charge_full_path[0] = '\0';
    daemon_status_path[0] = '\0';

    char *battery_file = read_line_char_from(BATTERY_DEVICE_CONFIG "/charger", 1);
    if (*battery_file) snprintf(daemon_charger_path, sizeof(daemon_charger_path), "%s", battery_file);
    if (*battery_file) free(battery_file);

    battery_file = read_line_char_from(BATTERY_DEVICE_CONFIG "/capacity", 1);
    if (*battery_file) snprintf(daemon_capacity_path, sizeof(daemon_capacity_path), "%s", battery_file);
    if (*battery_file) free(battery_file);

    battery_file = read_line_char_from(BATTERY_DEVICE_CONFIG "/voltage", 1);
    if (*battery_file) snprintf(daemon_voltage_path, sizeof(daemon_voltage_path), "%s", battery_file);
    if (*battery_file) free(battery_file);

    char *separator = strrchr(daemon_capacity_path, '/');
    if (separator) {
        const int directory_length = (int) (separator - daemon_capacity_path);
        snprintf(
            daemon_charge_counter_path, sizeof(daemon_charge_counter_path), "%.*s/charge_counter", directory_length,
            daemon_capacity_path
        );
        snprintf(
            daemon_charge_full_path, sizeof(daemon_charge_full_path), "%.*s/charge_full", directory_length,
            daemon_capacity_path
        );
        snprintf(daemon_status_path, sizeof(daemon_status_path), "%.*s/status", directory_length, daemon_capacity_path);
    }
}

static void write_capacity_file(const int percent) {
    if (!battery_daemon_mode) return;
    if (percent == last_written_capacity) return;

    write_text_to_file(BATTERY_CAPACITY_FILE, "w", INT, percent);
    last_written_capacity = percent;
}

static void write_voltage_file(const int mv) {
    if (!battery_daemon_mode) return;
    if (mv == last_written_voltage) return;

    write_text_to_file(BATTERY_VOLTAGE_FILE, "w", INT, mv);
    last_written_voltage = mv;
}

static void write_charging_file(const int charging) {
    if (!battery_daemon_mode) return;
    if (charging == last_written_charging) return;

    write_text_to_file(BATTERY_CHARGING_FILE, "w", INT, charging);
    last_written_charging = charging;
}

static int clamp_percent(const int p) {
    if (p < 0) return 0;
    if (p > 100) return 100;

    return p;
}

static int abs_int(const int v) {
    return v < 0 ? -v : v;
}

static int is_i2c_source(const char *source) {
    return source && strncmp(source, BATTERY_I2C_PREFIX, strlen(BATTERY_I2C_PREFIX)) == 0;
}

static int read_i2c_source(const char *source, unsigned long long *value) {
    int bus, address, reg, mask, scale = 1;
    const int fields =
        sscanf(source + strlen(BATTERY_I2C_PREFIX), "%i:%i:%i:%i:%i", &bus, &address, &reg, &mask, &scale);
    if (fields < 4 || bus < 0 || address < 0 || address > 0x7F || reg < 0 || reg > 0xFF) return 0;

    char path[32];
    snprintf(path, sizeof(path), "/dev/i2c-%d", bus);
    const int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    ioctl(fd, I2C_TIMEOUT, BATTERY_I2C_TIMEOUT);

    __u8 wanted = (__u8) reg;
    __u8 answer = 0;
    struct i2c_msg messages[] = {
        {.addr = (__u16) address, .len = 1, .buf = &wanted},
        {.addr = (__u16) address, .flags = I2C_M_RD, .len = 1, .buf = &answer},
    };
    struct i2c_rdwr_ioctl_data transfer = {.msgs = messages, .nmsgs = A_SIZE(messages)};
    const int done = ioctl(fd, I2C_RDWR, &transfer) == (int) A_SIZE(messages);
    close(fd);

    if (done) *value = (unsigned long long) (answer & mask) * (unsigned long long) scale;
    return done;
}

static int is_sar_source(const char *source) {
    return source && strncmp(source, BATTERY_SAR_PREFIX, strlen(BATTERY_SAR_PREFIX)) == 0;
}

static int read_sar_source(const char *source, unsigned long long *value) {
    int channel, offset, scale, lowest = 0;
    const int fields = sscanf(source + strlen(BATTERY_SAR_PREFIX), "%i:%i:%i:%i", &channel, &offset, &scale, &lowest);
    if (fields < 3 || channel < 0 || scale <= 0) return 0;

    const int fd = open(BATTERY_SAR_DEVICE, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return 0;

    struct {
        int channel;
        int level;
    } reading = {.channel = channel};
    const int done = ioctl(fd, BATTERY_SAR_START, NULL) >= 0 && ioctl(fd, BATTERY_SAR_READ, &reading) >= 0;
    close(fd);

    if (!done || reading.level < lowest || reading.level <= offset) return 0;
    *value = (unsigned long long) (reading.level - offset) * (unsigned long long) scale;
    return 1;
}

static int read_source(const char *source, unsigned long long *value) {
    if (!source || !*source) return 0;
    if (is_i2c_source(source)) return read_i2c_source(source, value);
    if (is_sar_source(source)) return read_sar_source(source, value);
    if (access(source, R_OK) != 0) return 0;

    *value = read_all_long_from(source);
    return 1;
}

static int is_charging(void) {
    if (battery_daemon_mode && *daemon_status_path) {
        char *status = read_all_char_from(daemon_status_path);
        if (status) {
            const int charging = strncmp(status, "Charging", 8) == 0 || strncmp(status, "Full", 4) == 0;
            const int known =
                charging || strncmp(status, "Discharging", 11) == 0 || strncmp(status, "Not charging", 12) == 0;
            free(status);
            if (known) return charging;
        }
    }

    unsigned long long power = 0;
    return read_source(battery_daemon_mode ? daemon_charger_path : device.battery.charger, &power) && power;
}

static void set_voltage_string(const int mv) {
    snprintf(voltage_string, sizeof(voltage_string), BATTERY_GOOD_VOLTAGE, (double) mv / 1000.0);
}

static int percent_to_glyph(int percent) {
    percent = clamp_percent(percent);
    if (percent >= 95) return 100;

    return percent / 10 * 10;
}

static void set_battery_state(const int mv, const int percent) {
    battery_percent = clamp_percent(percent);
    battery_percent_valid = 1;
    set_voltage_string(mv);

    write_capacity_file(battery_percent);
    write_voltage_file(mv);
}

static void set_battery_state_unknown(void) {
    battery_percent = 0;
    battery_percent_valid = 0;

    filtered_voltage_mv = 0;
    last_percent_source_mv = -1;

    voltage_sample_index = 0;
    voltage_sample_count = 0;

    battery_warmup = BATTERY_WARMUP_CYCLES;

    set_voltage_string(0);

    write_capacity_file(0);
    write_voltage_file(0);
    write_charging_file(0);
}

static void build_battery_lookup(void) {
    free(battery_lookup);

    battery_lookup = NULL;
    battery_lookup_size = 0;

    if (!battery_curve_valid || battery_volt_max <= battery_volt_min) return;

    battery_lookup_size = battery_volt_max - battery_volt_min + 1;
    battery_lookup = malloc((size_t) battery_lookup_size);

    if (!battery_lookup) {
        LOG_ERROR("battery", "Failed to allocate battery lookup");
        battery_lookup_size = 0;
        return;
    }

    for (int mv = battery_volt_min; mv <= battery_volt_max; mv++) {
        int percent = 0;

        if (mv >= battery_curve[0].mv) {
            percent = 100;
        } else if (mv <= battery_curve[BATTERY_CURVE_POINTS - 1].mv) {
            percent =
                (mv - battery_volt_min) * 10 / (battery_curve[BATTERY_CURVE_POINTS - 1].mv - battery_volt_min + 1);
        } else {
            for (int i = 0; i < BATTERY_CURVE_POINTS - 1; i++) {
                const int high_mv = battery_curve[i].mv;
                const int low_mv = battery_curve[i + 1].mv;

                if (mv <= high_mv && mv >= low_mv) {
                    const int low_pct = 100 - (i + 1) * 10;
                    const int span_mv = high_mv - low_mv;

                    if (span_mv <= 0) {
                        percent = low_pct;
                    } else {
                        const int high_pct = 100 - i * 10;
                        const int span_pct = high_pct - low_pct;
                        const int pos_mv = mv - low_mv;

                        percent = low_pct + (pos_mv * span_pct + span_mv / 2) / span_mv;
                    }

                    break;
                }
            }
        }

        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;

        battery_lookup[mv - battery_volt_min] = (unsigned char) percent;
    }

    LOG_INFO("battery", "Battery lookup built (%d entries)", battery_lookup_size);
}

static void init_battery_paths(void) {
    load_daemon_battery_config();

    if (battery_daemon_mode) {
        voltage_path = daemon_voltage_path;
        capacity_path = daemon_capacity_path;
    } else {
        voltage_path = BATTERY_VOLTAGE_FILE;
        capacity_path = BATTERY_CAPACITY_FILE;
    }

    LOG_INFO("battery", "Voltage Path: %s", voltage_path ? voltage_path : "Not Available");
    LOG_INFO("battery", "Capacity Path: %s", capacity_path ? capacity_path : "Not Available");
}

static void init_battery_curves(void) {
    battery_curve_valid = load_curve_file(BATTERY_CURVE_FILE, battery_curve);
    if (!battery_curve_valid) LOG_ERROR("battery", "Battery curve failed to load");

    battery_volt_min = read_line_int_from(BATTERY_VOLT_MIN, 1);
    battery_volt_max = read_line_int_from(BATTERY_VOLT_MAX, 1);

    if (battery_volt_min <= 0) battery_volt_min = 3300;
    if (battery_volt_max <= 0) battery_volt_max = 4100;

    LOG_INFO("battery", "Voltage Min: %d", battery_volt_min);
    LOG_INFO("battery", "Voltage Max: %d", battery_volt_max);
}

static int read_voltage_mv(void) {
    if (!voltage_path || !*voltage_path) return 0;

    unsigned long long raw = 0;
    if (!read_source(voltage_path, &raw) || raw == 0) return 0;

    if (battery_daemon_mode) return (int) (raw / 1000ULL);
    return (int) raw;
}

static int read_capacity_percent(int *percent) {
    if (!percent || !capacity_path || !*capacity_path) return 0;

    if (is_i2c_source(capacity_path)) {
        unsigned long long level;
        if (!read_i2c_source(capacity_path, &level) || level > 100) return 0;
        *percent = (int) level;
        return 1;
    }

    char *text = read_all_char_from(capacity_path);
    if (!text || !*text) {
        free(text);
        return 0;
    }

    char *end;
    const long value = strtol(text, &end, 10);
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
        end++;

    const int valid = end != text && !*end && value >= 0 && value <= 100;
    if (valid) *percent = (int) value;

    free(text);
    return valid;
}

static int read_charge_percent(int *percent) {
    if (!battery_daemon_mode || !percent || !*daemon_charge_counter_path || !*daemon_charge_full_path) return 0;

    const unsigned long long charge = read_all_long_from(daemon_charge_counter_path);
    const unsigned long long full = read_all_long_from(daemon_charge_full_path);
    if (!full) return 0;

    const unsigned long long value = (charge * 100ULL + full / 2ULL) / full;
    *percent = clamp_percent((int) value);
    return 1;
}

typedef struct {
    int (*read)(int *percent);
    const char *name;
    int untrusted;
} battery_gauge_t;

static battery_gauge_t battery_gauges[] = {
    {read_capacity_percent, "capacity", 0},
    {read_charge_percent, "charge", 0},
};

static void swap_int(int *a, int *b) {
    const int t = *a;
    *a = *b;
    *b = t;
}

static int median_voltage(const int mv) {
    int a, b, c, d, e; // Now I know my ABCs...

    voltage_samples[voltage_sample_index++] = mv;
    if (voltage_sample_index >= BATTERY_VOLTAGE_SAMPLES) voltage_sample_index = 0;
    if (voltage_sample_count < BATTERY_VOLTAGE_SAMPLES) voltage_sample_count++;
    if (voltage_sample_count < BATTERY_VOLTAGE_SAMPLES) return mv;

    a = voltage_samples[0];
    b = voltage_samples[1];
    c = voltage_samples[2];
    d = voltage_samples[3];
    e = voltage_samples[4];

    if (a > b) swap_int(&a, &b);
    if (d > e) swap_int(&d, &e);
    if (a > c) swap_int(&a, &c);
    if (b > c) swap_int(&b, &c);
    if (a > d) swap_int(&a, &d);
    if (c > d) swap_int(&c, &d);
    if (b > e) swap_int(&b, &e);
    if (b > c) swap_int(&b, &c);

    return c;
}

static int voltage_to_percent(int mv, const int charging) {
    if (!charging) mv += BATTERY_LOAD_COMPENSATION_MV;
    if (!battery_lookup || battery_lookup_size <= 0) return 0;

    if (mv < battery_volt_min) mv = battery_volt_min;
    if (mv > battery_volt_max) mv = battery_volt_max;

    return battery_lookup[mv - battery_volt_min];
}

static int gauge_is_wrong(const int percent, const int charging) {
    const int gap = voltage_to_percent(filtered_voltage_mv, charging) - percent;
    if (percent == 0) return gap >= BATTERY_ZERO_GAP_MAX;
    return !charging && gap >= BATTERY_REPORTED_GAP_MAX;
}

static int read_gauge_percent(int *percent, const int charging, const int mv) {
    for (size_t i = 0; i < A_SIZE(battery_gauges); i++) {
        battery_gauge_t *gauge = &battery_gauges[i];
        if (gauge->untrusted || !gauge->read(percent)) continue;
        if (mv <= 0 || !gauge_is_wrong(*percent, charging)) return 1;

        gauge->untrusted = 1;
        battery_percent_valid = 0;
        LOG_WARN("battery", "Reported %s is %d%% at %d mV and will be ignored", gauge->name, *percent, mv);
    }

    return 0;
}

static int stabilise_percent(int raw_percent, const int charging) {
    raw_percent = clamp_percent(raw_percent);

    if (!battery_percent_valid) {
        battery_percent_valid = 1;
        return raw_percent;
    }

    if (!charging && raw_percent > battery_percent) raw_percent = battery_percent;
    if (abs_int(raw_percent - battery_percent) <= BATTERY_PERCENT_JUMP) return battery_percent;

    if (charging) {
        if (raw_percent > battery_percent + BATTERY_PERCENT_STEP_UP) return battery_percent + BATTERY_PERCENT_STEP_UP;
        if (raw_percent < battery_percent - BATTERY_PERCENT_STEP_DOWN)
            return battery_percent - BATTERY_PERCENT_STEP_DOWN;

        return raw_percent;
    }

    if (raw_percent < battery_percent - BATTERY_PERCENT_STEP_DOWN) return battery_percent - BATTERY_PERCENT_STEP_DOWN;
    if (raw_percent > battery_percent + BATTERY_PERCENT_STEP_UP) return battery_percent + BATTERY_PERCENT_STEP_UP;

    return raw_percent;
}

static int stabilise_reported_percent(int raw_percent, const int charging) {
    raw_percent = clamp_percent(raw_percent);
    if (!battery_percent_valid) return raw_percent;

    const int reverse = (!charging && raw_percent > battery_percent) || (charging && raw_percent < battery_percent);
    if (reverse) {
        if (raw_percent == reported_reverse_percent) {
            reported_reverse_count++;
        } else {
            reported_reverse_percent = raw_percent;
            reported_reverse_count = 1;
        }

        if (reported_reverse_count < BATTERY_REVERSE_SAMPLES) return battery_percent;
        reported_reverse_count = 0;
    } else {
        reported_reverse_percent = -1;
        reported_reverse_count = 0;
    }

    if (raw_percent > battery_percent + BATTERY_REPORTED_STEP) return battery_percent + BATTERY_REPORTED_STEP;
    if (raw_percent < battery_percent - BATTERY_REPORTED_STEP) return battery_percent - BATTERY_REPORTED_STEP;

    return raw_percent;
}

void battery_reset(void) {
    battery_percent = 0;
    battery_percent_valid = 0;

    last_ui_percent = -1;
    last_ui_charging = -1;

    last_written_capacity = -1;
    last_written_voltage = -1;
    last_written_charging = -1;

    filtered_voltage_mv = 0;
    last_percent_source_mv = -1;
    battery_warmup = BATTERY_WARMUP_CYCLES;
    reported_reverse_percent = -1;
    reported_reverse_count = 0;

    voltage_sample_index = 0;
    voltage_sample_count = 0;

    set_voltage_string(0);
}

void battery_init(void) {
    create_directories(BATTERY_RUN_DIRECTORY, 0);

    init_battery_paths();
    init_battery_curves();

    build_battery_lookup();

    battery_reset();
    battery_update();

    if (battery_daemon_mode) {
        int gauge = -1;
        (void) read_capacity_percent(&gauge);
        LOG_INFO(
            "battery", "First reading: gauge %d%%, voltage %d mV, shown as %d%%, charging %d", gauge, read_voltage_mv(),
            battery_percent, is_charging()
        );
    }
}

void battery_update(void) {
    const int charging = is_charging();
    write_charging_file(charging);

    int mv = read_voltage_mv();

    if (mv > 0) {
        write_voltage_file(mv);
        mv = median_voltage(mv);
        filtered_voltage_mv = mv;
        set_voltage_string(filtered_voltage_mv);
    }

    int reported_percent;
    if (read_gauge_percent(&reported_percent, charging, mv)) {
        set_battery_state(mv > 0 ? filtered_voltage_mv : 0, stabilise_reported_percent(reported_percent, charging));
        return;
    }

    if (mv <= 0) {
        set_battery_state_unknown();
        return;
    }

    if (battery_warmup > 0) {
        battery_warmup--;
        if (battery_percent_valid) {
            write_capacity_file(battery_percent);
            write_voltage_file(filtered_voltage_mv);
            return;
        }
    }

    if (last_percent_source_mv >= 0
        && abs_int(filtered_voltage_mv - last_percent_source_mv) < BATTERY_VOLTAGE_DEADBAND_MV) {
        if (battery_percent_valid) {
            write_capacity_file(battery_percent);
            write_voltage_file(filtered_voltage_mv);
            return;
        }
    }

    int percent = voltage_to_percent(filtered_voltage_mv, charging);
    percent = stabilise_percent(percent, charging);

    last_percent_source_mv = filtered_voltage_mv;
    set_battery_state(filtered_voltage_mv, percent);
}

const char *battery_get_voltage(void) {
    return voltage_string;
}

static int battery_daemon_pending(void) {
    return !battery_daemon_mode && access(BATTERY_CAPACITY_FILE, R_OK) != 0;
}

int battery_get_capacity(void) {
    if (battery_daemon_pending()) {
        if (!battery_percent_valid) battery_update();
        if (battery_percent_valid) return battery_percent;
    }

    const unsigned long long val = read_all_long_from(BATTERY_CAPACITY_FILE);
    return clamp_percent((int) val);
}

int battery_get_low_threshold(void) {
    return clamp_percent(config.settings.power.low_battery);
}

int battery_is_low(void) {
    return battery_get_capacity() <= battery_get_low_threshold();
}

int battery_is_charging(void) {
    if (battery_daemon_pending()) return is_charging();
    return read_all_long_from(BATTERY_CHARGING_FILE) ? 1 : 0;
}

int battery_is_unplugged(void) {
    unsigned long long power = 0;
    return read_source(device.battery.charger, &power) && !power;
}

char *battery_get_capacity_glyph(void) {
    static char capacity[MAX_BUFFER_SIZE];

    const int percent = battery_get_capacity();
    const int glyph = percent_to_glyph(percent);

    const char *prefix = battery_is_charging() ? BATTERY_CHARGING_PREFIX : BATTERY_CAPACITY_PREFIX;

    snprintf(capacity, sizeof(capacity), "%s%d", prefix, glyph);
    return capacity;
}

void battery_capacity_task(const mux_timer_t *timer) {
    (void) timer;

    if (!battery_is_available()) return;
    if (!ui_sta_capacity || !mux_exists(ui_sta_capacity)) return;

    const int percent = battery_get_capacity();
    const int charging = battery_is_charging();

    if (percent == last_ui_percent && charging == last_ui_charging) return;

    last_ui_percent = percent;
    last_ui_charging = charging;

    update_battery_capacity(ui_sta_capacity, &theme);
    update_battery_percent_label(ui_lbl_battery_percent, &theme);
}
