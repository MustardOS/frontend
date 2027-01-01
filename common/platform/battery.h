#pragma once

#include <mux/mux.h>

void battery_set_daemon_mode(int enable);

int battery_is_available(void);

void battery_init(void);

void battery_reset(void);

void battery_update(void);

const char *battery_get_voltage(void);

int battery_get_capacity(void);

int battery_get_low_threshold(void);

int battery_is_low(void);

int battery_is_charging(void);

int battery_is_unplugged(void);

char *battery_get_capacity_glyph(void);

void battery_capacity_task(const mux_timer_t *timer);
