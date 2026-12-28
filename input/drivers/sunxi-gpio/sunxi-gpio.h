#pragma once
#include <stddef.h>
#include <stdint.h>

#define SUNXI_GPIO_INPUT  0
#define SUNXI_GPIO_OUTPUT 1

int sunxi_gpio_initialise(void);

void sunxi_gpio_close(void);

int sunxi_gpio_input(uint32_t pin);

int sunxi_gpio_set_cfgpin(uint32_t pin, uint32_t val);

int sunxi_gpio_watch(const int *pins, size_t count);

int sunxi_gpio_watch_fd(void);

void sunxi_gpio_watch_clear(void);
