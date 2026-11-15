#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "platform/platform.h"
typedef void (*edge_task_callback_t)(platform_line_mode_t mode, bool ok, uint32_t rise_us, uint32_t fall_us);
void edge_task_init(void);
bool edge_task_start(platform_line_mode_t mode, edge_task_callback_t on_done);
void edge_task_handle(void);
bool edge_task_busy(void);
