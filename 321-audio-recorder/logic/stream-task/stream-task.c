#include "stream-task/stream-task.h"
#include "platform/platform.h"
#include <stddef.h>
_Static_assert(sizeof(stream_header_t) == 6, "Frame header must be six bytes");
static stream_state_t state;
static stream_task_callback_t callback;
static uint8_t bits;
static uint64_t frames, samples;
void stream_task_init(stream_task_callback_t on_frame)
{
    state = STREAM_STATE_IDLE;
    callback = on_frame;
    bits = 16;
    frames = samples = 0;
}
bool stream_task_start(uint8_t value)
{
    if (state != STREAM_STATE_IDLE || !callback || !platform_stream_start(value)) return false;
    bits = value;
    frames = samples = 0;
    state = STREAM_STATE_RUN;
    return true;
}
void stream_task_stop(void)
{
    if (state == STREAM_STATE_RUN) platform_stream_stop();
    state = STREAM_STATE_IDLE;
}
void stream_task_handle(void)
{
    if (state != STREAM_STATE_RUN) return;
    uint32_t count;
    const uint8_t *data = platform_stream_next(&count);
    if (!data) return;
    stream_header_t header = {STREAM_SYNC_WORD, (uint16_t)frames, (uint16_t)count};
    callback(&header, data, count * (bits == 16 ? 2u : 1u));
    platform_stream_release();
    ++frames;
    samples += count;
}
stream_state_t stream_task_get_state(void) { return state; }
uint8_t stream_task_get_bits(void) { return bits; }
uint64_t stream_task_get_frames(void) { return frames; }
uint64_t stream_task_get_samples(void) { return samples; }
uint32_t stream_task_get_overruns(void) { return platform_stream_overruns(); }
