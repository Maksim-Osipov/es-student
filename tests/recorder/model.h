#pragma once
#include <stdbool.h>
#include <stdint.h>
extern uint64_t model_now, model_boot_us;
extern bool model_microphone, model_abort_violation, model_pins[30];
extern bool model_fail_timer;
extern unsigned model_reboots;
extern float model_adc_divider;
extern bool model_adc_shift;
extern void (*model_reset_callback)(void);
extern void (*model_raw_sink)(const char *, int);
void model_reset(void);
void model_advance(uint64_t target);
unsigned model_active_dma(void);
