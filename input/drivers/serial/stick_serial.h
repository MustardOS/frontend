#pragma once

#include "serial.h"

#define STICK_SERIAL_AXES 4
#define STICK_SERIAL_MAX  4095

struct stick_serial {
    int fd;
    int axes;
    unsigned int offset[STICK_SERIAL_AXES];
    int low[STICK_SERIAL_AXES];
    int high[STICK_SERIAL_AXES];
    struct ring_buffer buffer;
};

void stick_serial_initialise(struct stick_serial *stick);
int stick_serial_open(struct stick_serial *stick, const char *config_path);
int stick_serial_active(const struct stick_serial *stick);
int stick_serial_fill(struct stick_serial *stick);
int stick_serial_next(struct stick_serial *stick, int values[STICK_SERIAL_AXES]);
void stick_serial_close(struct stick_serial *stick);
