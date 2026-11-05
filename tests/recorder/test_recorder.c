#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include "model.h"
#include "platform/platform.h"
#include "block-task/block-task.h"
#include "stream-task/stream-task.h"

static unsigned blocks, frames;
static uint32_t expected_block;
static void block_done(const uint16_t *data, uint32_t count, uint32_t time_us)
{
    assert(data && count == expected_block);
    assert(fabs((double)time_us - (double)count * 1e6 / 44100) < 4);
    for (uint32_t i = 0; i < count; ++i) assert(data[i] <= 4095);
    ++blocks;
}
static void frame_done(const stream_header_t *header, const uint8_t *data, uint32_t bytes)
{
    assert(header->sync_word == 0x5aa5 && header->number == (uint16_t)frames);
    assert(bytes == 1024 && data != NULL);
    assert(header->count == (stream_task_get_bits() == 16 ? 512 : 1024));
    ++frames;
}
static void init(void)
{
    model_reset();
    platform_init();
    block_task_init();
    stream_task_init(frame_done);
    blocks = frames = 0;
}
static void pump(uint64_t us)
{
    uint64_t end = model_now + us;
    while (model_now < end) {
        model_advance(model_now + 10);
        block_task_handle();
        stream_task_handle();
    }
}
int main(void)
{
    init();
    assert(!platform_blink_start(9) && !platform_blink_start(60001));
    assert(platform_blink_start(100));
    model_advance(model_now + 550000);
    assert(platform_blink_stop() == 5 && !model_pins[25]);
    model_fail_timer = true;
    assert(!platform_capture_start(10, 125) && !platform_adc_busy());
    model_fail_timer = false;
    assert(!platform_capture_done());
    assert(platform_capture_start(2000, 23));
    assert(!platform_block_start(10) && !platform_stream_start(16));
    model_advance(model_now + 47000);
    assert(platform_capture_done() && !platform_adc_busy());
    platform_capture_t capture;
    platform_capture_get(&capture);
    assert(capture.count == 2000 && capture.min_interval_us == 23 && capture.max_interval_us == 23);
    assert(capture.handler_percent > 8 && capture.handler_percent < 10);
    assert(!platform_block_start(0) && !platform_block_start(8193));
    expected_block = 8192;
    assert(block_task_start(expected_block, block_done));
    assert(!block_task_start(10, block_done));
    pump(186000);
    assert(blocks == 1 && !platform_adc_busy() && model_active_dma() == 0);
    assert(!platform_tone_set(19) && !platform_tone_set(20001));
    assert(platform_tone_set(440));
    for (unsigned round = 0; round < 12; ++round) {
        frames = 0;
        uint8_t bits = round % 2 ? 8 : 16;
        assert(stream_task_start(bits));
        assert(model_adc_shift == (bits == 8));
        assert(fabs(48000000.0 / (1.0 + model_adc_divider) - 44100) < 1);
        assert(!stream_task_start(bits) && !platform_capture_start(1, 10));
        pump(200000);
        assert(frames == (bits == 8 ? 8u : 17u));
        assert(stream_task_get_frames() == frames && stream_task_get_overruns() == 0);
        stream_task_stop();
        assert(!model_abort_violation && model_active_dma() == 0 && !platform_adc_busy());
        unsigned before = frames;
        pump(50000);
        assert(frames == before);
        expected_block = 1000;
        assert(block_task_start(expected_block, block_done));
        pump(23000);
        assert(model_active_dma() == 0 && !platform_adc_busy());
    }
    // A stalled sender must report an overrun rather than claim an intact stream.
    assert(platform_stream_start(16));
    model_advance(model_now + 50000);
    assert(platform_stream_overruns() > 0);
    platform_stream_stop();
    // Timer capture timestamps are 32-bit differences and survive rollover.
    model_advance(model_boot_us + UINT64_C(0xffffffff) - 100);
    assert(platform_capture_start(10, 23));
    model_advance(model_now + 240);
    platform_capture_get(&capture);
    assert(capture.min_interval_us == 23 && capture.max_interval_us == 23);
    assert(!platform_watchdog_enable(0) && !platform_watchdog_enable(8389));
    model_reset_callback = platform_init;
    assert(platform_watchdog_enable(2000));
    for (unsigned i = 0; i < 30; ++i) {
        model_advance(model_now + 100000);
        platform_watchdog_feed();
    }
    assert(model_reboots == 0);
    assert(platform_blink_start(250));
    model_advance(model_now + 2100000); // IRQs run but do not feed the watchdog.
    uint32_t restarts;
    assert(model_reboots == 1 && platform_watchdog_caused_reset(&restarts) && restarts == 1);
    assert(platform_watchdog_enable(10));
    model_advance(model_now + 11000);
    assert(platform_watchdog_caused_reset(&restarts) && restarts == 2);
    puts("PASS: timer capture, DMA chaining/stop/restart, 8/16-bit frames, overruns, wraparound, watchdog");
    return 0;
}
