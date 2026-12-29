#pragma once

#include <stdint.h>

#define STICK_ADC_AXES 4
#define STICK_ADC_MAX  4095
#define STICK_MUX_PINS 2

struct stick_adc {
    int timer_fd;
    int fds[STICK_ADC_AXES];
    int low[STICK_ADC_AXES];
    int high[STICK_ADC_AXES];
    int mux_fds[STICK_MUX_PINS];
    int mux_level[STICK_MUX_PINS];
    unsigned int mux_select[STICK_ADC_AXES];
    unsigned int still;
    unsigned int interval_ms;
};

void stick_adc_initialise(struct stick_adc *adc);
int stick_adc_open(struct stick_adc *adc, const char *config_path, const char *mux_path);
int stick_adc_active(const struct stick_adc *adc);
int stick_adc_due(struct stick_adc *adc);
int stick_adc_read(struct stick_adc *adc, int axis, int *value);
void stick_adc_pace(struct stick_adc *adc, int moving);
void stick_adc_close(struct stick_adc *adc);
