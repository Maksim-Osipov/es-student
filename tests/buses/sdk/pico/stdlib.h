#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef unsigned int uint;
enum { GPIO_OUT = 1, GPIO_FUNC_SPI, GPIO_FUNC_I2C, GPIO_FUNC_NULL,
       PICO_DEFAULT_LED_PIN = 25, PICO_ERROR_TIMEOUT = -1 };

void stdio_init_all(void);
int getchar_timeout_us(uint32_t timeout_us);
void gpio_init(uint pin);
void gpio_put(uint pin, bool value);
void gpio_set_dir(uint pin, bool out);
bool gpio_get(uint pin);
void gpio_set_function(uint pin, uint function);
void gpio_disable_pulls(uint pin);
void gpio_pull_down(uint pin);
void gpio_pull_up(uint pin);
void busy_wait_us_32(uint32_t us);
uint64_t get_absolute_time(void);
uint32_t to_ms_since_boot(uint64_t time);
