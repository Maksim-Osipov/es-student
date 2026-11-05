#include "block-task/block-task.h"
#include "platform/platform.h"
#include <stddef.h>
static block_task_callback_t callback;
static uint32_t count;
void block_task_init(void) { callback = NULL; count = 0; }
bool block_task_start(uint32_t size, block_task_callback_t on_block)
{
    if (callback || !on_block || !platform_block_start(size)) return false;
    callback = on_block;
    count = size;
    return true;
}
void block_task_handle(void)
{
    if (!callback || !platform_block_done()) return;
    block_task_callback_t ready = callback;
    uint32_t size = count;
    callback = NULL;
    ready(platform_block_samples(), size, platform_block_time_us());
}
