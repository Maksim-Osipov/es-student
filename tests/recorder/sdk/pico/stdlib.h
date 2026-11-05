#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef unsigned uint;
#define GPIO_IN false
#define GPIO_OUT true
#define GPIO_FUNC_PWM 4
#define PICO_ERROR_TIMEOUT (-1)
typedef struct repeating_timer { int slot; } repeating_timer_t;
bool add_repeating_timer_us(int64_t delay, bool (*callback)(repeating_timer_t *), void *user, repeating_timer_t *timer);
bool add_repeating_timer_ms(int32_t delay, bool (*callback)(repeating_timer_t *), void *user, repeating_timer_t *timer);
bool cancel_repeating_timer(repeating_timer_t *timer);
uint64_t time_us_64(void);
uint32_t time_us_32(void);
void stdio_init_all(void);
int getchar_timeout_us(uint32_t timeout);
void gpio_init(uint pin);
void gpio_set_dir(uint pin, bool output);
void gpio_put(uint pin, bool value);
bool gpio_get(uint pin);
void gpio_pull_up(uint pin);
void gpio_set_function(uint pin, uint function);
