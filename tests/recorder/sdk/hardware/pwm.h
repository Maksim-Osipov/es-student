#pragma once
#include <stdbool.h>
#include <stdint.h>
unsigned pwm_gpio_to_slice_num(unsigned pin);
void pwm_set_clkdiv(unsigned slice, float divider);
void pwm_set_wrap(unsigned slice, uint16_t wrap);
void pwm_set_gpio_level(unsigned pin, uint16_t level);
void pwm_set_enabled(unsigned slice, bool enabled);
