#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include "stick_adc.h"

#include "../gpio/gpio.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#define MOVING_INTERVAL_MS 8
#define STILL_INTERVAL_MS  16
#define STILL_SAMPLES      125

static int set_interval(struct stick_adc *adc, const unsigned int interval_ms) {
    if (adc->interval_ms == interval_ms) return 0;

    const struct timespec interval = {.tv_nsec = (long) interval_ms * 1000000L};
    const struct itimerspec timer = {.it_interval = interval, .it_value = interval};
    if (timerfd_settime(adc->timer_fd, 0, &timer, NULL) < 0) return -1;

    adc->interval_ms = interval_ms;
    return 0;
}

static int open_axes(struct stick_adc *adc, FILE *config) {
    char directory[256];
    if (fscanf(config, " %255s", directory) != 1) return -1;

    for (int i = 0; i < STICK_ADC_AXES; ++i) {
        unsigned int channel;
        if (fscanf(config, " %u:%d:%d", &channel, &adc->low[i], &adc->high[i]) != 3) return -1;
        if (adc->low[i] == adc->high[i]) return -1;

        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/in_voltage%u_raw", directory, channel);
        adc->fds[i] = open(path, O_RDONLY | O_CLOEXEC);
        if (adc->fds[i] < 0) return -1;
    }
    return 0;
}

static int open_mux(struct stick_adc *adc, FILE *config) {
    int pins[STICK_MUX_PINS];
    for (int i = 0; i < STICK_MUX_PINS; ++i)
        if (fscanf(config, " %d", &pins[i]) != 1) return i == 0 ? 0 : -1;
    for (int i = 0; i < STICK_ADC_AXES; ++i)
        if (fscanf(config, " %u", &adc->mux_select[i]) != 1) return -1;

    for (int i = 0; i < STICK_MUX_PINS; ++i) {
        if (gpio_export(pins[i]) < 0 || gpio_set_direction(pins[i], 1) < 0) return -1;

        char path[64];
        snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", pins[i]);
        adc->mux_fds[i] = open(path, O_WRONLY | O_CLOEXEC);
        if (adc->mux_fds[i] < 0) return -1;
        adc->mux_level[i] = -1;
    }
    return 0;
}

static int select_axis(struct stick_adc *adc, const int axis) {
    int changed = 0;
    for (int i = 0; i < STICK_MUX_PINS; ++i) {
        if (adc->mux_fds[i] < 0) continue;
        const int level = (int) (adc->mux_select[axis] >> i & 1u);
        if (level == adc->mux_level[i]) continue;
        if (pwrite(adc->mux_fds[i], level ? "1" : "0", 1, 0) != 1) return -1;
        adc->mux_level[i] = level;
        changed = 1;
    }
    return changed;
}

static int read_channel(const int fd, long *raw) {
    char text[16];
    const ssize_t length = pread(fd, text, sizeof(text) - 1, 0);
    if (length <= 0) return -1;
    text[length] = '\0';

    char *end;
    *raw = strtol(text, &end, 10);
    return end == text ? -1 : 0;
}

void stick_adc_initialise(struct stick_adc *adc) {
    *adc = (struct stick_adc) {.timer_fd = -1};
    for (int i = 0; i < STICK_ADC_AXES; ++i)
        adc->fds[i] = -1;
    for (int i = 0; i < STICK_MUX_PINS; ++i)
        adc->mux_fds[i] = -1;
}

int stick_adc_open(struct stick_adc *adc, const char *config_path, const char *mux_path) {
    FILE *config = fopen(config_path, "r");
    if (!config) return -1;

    int result = open_axes(adc, config);
    fclose(config);

    FILE *mux = result == 0 ? fopen(mux_path, "r") : NULL;
    if (mux) {
        result = open_mux(adc, mux);
        fclose(mux);
    }

    if (result == 0) {
        adc->timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (adc->timer_fd < 0 || set_interval(adc, MOVING_INTERVAL_MS) < 0) result = -1;
    }

    int value;
    for (int i = 0; result == 0 && i < STICK_ADC_AXES; ++i)
        result = stick_adc_read(adc, i, &value);

    if (result < 0) stick_adc_close(adc);
    return result;
}

int stick_adc_active(const struct stick_adc *adc) {
    return adc->timer_fd >= 0;
}

int stick_adc_due(struct stick_adc *adc) {
    if (!stick_adc_active(adc)) return 0;
    uint64_t ticks;
    return read(adc->timer_fd, &ticks, sizeof(ticks)) == (ssize_t) sizeof(ticks);
}

int stick_adc_read(struct stick_adc *adc, const int axis, int *value) {
    long raw;
    const int switched = select_axis(adc, axis);
    if (switched < 0 || (switched && read_channel(adc->fds[axis], &raw) < 0)) return -1;
    if (read_channel(adc->fds[axis], &raw) < 0) return -1;

    const long scaled = (raw - adc->low[axis]) * STICK_ADC_MAX / (adc->high[axis] - adc->low[axis]);
    *value = scaled < 0 ? 0 : scaled > STICK_ADC_MAX ? STICK_ADC_MAX : (int) scaled;
    return 0;
}

void stick_adc_pace(struct stick_adc *adc, const int moving) {
    if (moving)
        adc->still = 0;
    else if (adc->still < STILL_SAMPLES)
        adc->still++;

    set_interval(adc, adc->still < STILL_SAMPLES ? MOVING_INTERVAL_MS : STILL_INTERVAL_MS);
}

void stick_adc_close(struct stick_adc *adc) {
    if (adc->timer_fd >= 0) close(adc->timer_fd);
    for (int i = 0; i < STICK_ADC_AXES; ++i) {
        if (adc->fds[i] >= 0) close(adc->fds[i]);
    }
    for (int i = 0; i < STICK_MUX_PINS; ++i) {
        if (adc->mux_fds[i] >= 0) close(adc->mux_fds[i]);
    }
    stick_adc_initialise(adc);
}
