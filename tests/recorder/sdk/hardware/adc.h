#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { volatile uint32_t fifo; } adc_hw_t;
extern adc_hw_t *adc_hw;
void adc_init(void);
void adc_gpio_init(unsigned pin);
void adc_set_temp_sensor_enabled(bool enabled);
void adc_select_input(unsigned channel);
uint16_t adc_read(void);
void adc_fifo_drain(void);
void adc_fifo_setup(bool enable, bool dreq, unsigned threshold, bool error, bool shift);
void adc_set_clkdiv(float divider);
void adc_run(bool enabled);
