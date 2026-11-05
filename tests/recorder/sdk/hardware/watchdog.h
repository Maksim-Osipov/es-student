#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { uint32_t scratch[8]; } watchdog_hw_t;
extern watchdog_hw_t *watchdog_hw;
bool watchdog_enable_caused_reboot(void);
void watchdog_enable(uint32_t ms, bool pause_debug);
void watchdog_update(void);
