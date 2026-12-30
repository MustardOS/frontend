#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include "stick_serial.h"

#include <limits.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

#define FRAME_SIZE  6
#define FIRST_VALUE 1
#define LAST_VALUE  4
#define READ_SIZE   256

void stick_serial_initialise(struct stick_serial *stick) {
    *stick = (struct stick_serial) {.fd = -1};
}

int stick_serial_open(struct stick_serial *stick, const char *config_path) {
    FILE *config = fopen(config_path, "r");
    if (!config) return -1;

    char port[PATH_MAX];
    unsigned int baud;
    int result = fscanf(config, " %4095s %u", port, &baud) == 2 ? 0 : -1;
    while (result == 0 && stick->axes < STICK_SERIAL_AXES) {
        const int axis = stick->axes;
        const int fields = fscanf(config, " %u:%d:%d", &stick->offset[axis], &stick->low[axis], &stick->high[axis]);
        if (fields == EOF) break;
        if (fields != 3 || stick->offset[axis] < FIRST_VALUE || stick->offset[axis] > LAST_VALUE
            || stick->low[axis] == stick->high[axis])
            result = -1;
        else
            stick->axes++;
    }
    fclose(config);

    if (result == 0 && stick->axes > 0) stick->fd = serial_open_nonblocking(port);
    if (stick->fd < 0 || serial_config_speed(stick->fd, baud) < 0) {
        stick_serial_close(stick);
        return -1;
    }

    tcflush(stick->fd, TCIFLUSH);
    return 0;
}

int stick_serial_active(const struct stick_serial *stick) {
    return stick->fd >= 0;
}

int stick_serial_fill(struct stick_serial *stick) {
    if (!stick_serial_active(stick)) return 0;

    uint8_t data[READ_SIZE];
    const ssize_t length = serial_poll_read(stick->fd, data, sizeof(data));
    if (length < 0) return -1;

    rb_push(&stick->buffer, data, (size_t) length);
    return (int) length;
}

int stick_serial_next(struct stick_serial *stick, int values[STICK_SERIAL_AXES]) {
    uint8_t frame[FRAME_SIZE];
    if (!rb_try_extract_frame_variantC(&stick->buffer, frame)) return 0;

    for (int i = 0; i < stick->axes; ++i) {
        const int raw = frame[stick->offset[i]];
        const int scaled = (raw - stick->low[i]) * STICK_SERIAL_MAX / (stick->high[i] - stick->low[i]);
        values[i] = scaled < 0 ? 0 : scaled > STICK_SERIAL_MAX ? STICK_SERIAL_MAX : scaled;
    }
    return 1;
}

void stick_serial_close(struct stick_serial *stick) {
    if (stick->fd >= 0) close(stick->fd);
    stick_serial_initialise(stick);
}
