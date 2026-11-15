#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "model.h"
#include "platform/platform.h"
#include "edge-task/edge-task.h"
#include "uart-task/uart-task.h"
#include "block-task/block-task.h"
static unsigned edge_calls, uart_calls, block_calls;
static bool edge_ok, reverse_after_callback;
static uint32_t rise, fall, errors;
static uint8_t received[64];
static size_t received_size;
static void edge_done(platform_line_mode_t mode, bool ok, uint32_t up, uint32_t down)
{
    (void)mode;
    assert(!edge_task_busy());
    ++edge_calls; edge_ok = ok; rise = up; fall = down;
}
static void uart_done(const uint8_t *data, size_t size, uint32_t flags)
{
    assert(!uart_task_busy());
    ++uart_calls;
    received_size = size;
    memcpy(received, data, size);
    errors = flags;
    if (reverse_after_callback) {
        reverse_after_callback = false;
        assert(uart_task_start(PLATFORM_UART1, PLATFORM_UART0, data, size, uart_done));
    }
}
static void block_done(const uint16_t *samples, uint32_t count, uint32_t time_us)
{
    assert(count == 4096 && time_us == 8192);
    unsigned start;
    for (start = 1; start < count; ++start) if (samples[start - 1] >= 2048 && samples[start] < 2048) break;
    assert(start > 1 && start < count);
    unsigned code = 0;
    for (unsigned bit = 0; bit < 8; ++bit) {
        unsigned at = start + (unsigned)((bit + 1.5) * 500000.0 / 9600);
        if (samples[at] >= 2048) code |= 1u << bit;
    }
    assert(code == 'U');
    ++block_calls;
}
static void init(void)
{
    uart_model_reset();
    platform_init();
    edge_task_init(); uart_task_init(); block_task_init();
    edge_calls = uart_calls = block_calls = 0;
    reverse_after_callback = false;
}
static void pump(uint64_t us)
{
    uint64_t until = uart_model_now + us;
    while (uart_model_now < until) {
        edge_task_handle(); uart_task_handle(); block_task_handle();
        uart_model_advance(uart_model_now + 8);
    }
}
int main(void)
{
    init();
    platform_line_set(PLATFORM_LINE_OPEN_DRAIN, true);
    assert(!uart_model_dir[22] && !uart_model_out[22] && uart_model_pullup[22]);
    platform_line_set(PLATFORM_LINE_OPEN_DRAIN, false);
    assert(uart_model_dir[22] && !uart_model_out[22]);
    platform_line_set(PLATFORM_LINE_PUSH_PULL, false);
    assert(!uart_model_pullup[22]);
    assert(edge_task_start(PLATFORM_LINE_PUSH_PULL, edge_done));
    assert(!edge_task_start(PLATFORM_LINE_OPEN_DRAIN, edge_done));
    pump(50000);
    assert(edge_calls == 1 && edge_ok && rise > 3000 && rise < 5700 && fall > 3000 && fall < 5700);
    assert(edge_task_start(PLATFORM_LINE_OPEN_DRAIN, edge_done));
    pump(1200000);
    assert(edge_calls == 2 && edge_ok && rise > 131000 && rise < 438000 && fall > 3000 && fall < 5700);
    uart_model_disconnected = true;
    assert(edge_task_start(PLATFORM_LINE_PUSH_PULL, edge_done));
    pump(2000100);
    assert(edge_calls == 3 && !edge_ok && !edge_task_busy() && !uart_model_out[22]);
    uart_model_disconnected = false;

    uart_model_wires = MODEL_NO_WIRES;
    platform_uart_loop_set(true);
    assert(uart_task_start(PLATFORM_UART0, PLATFORM_UART0, (const uint8_t *)"ping", 4, uart_done));
    assert(!uart_task_start(PLATFORM_UART0, PLATFORM_UART0, (const uint8_t *)"x", 1, uart_done));
    pump(3000);
    assert(received_size == 4 && !memcmp(received, "ping", 4) && !errors);
    platform_uart_loop_set(false);
    assert(uart_task_start(PLATFORM_UART0, PLATFORM_UART0, (const uint8_t *)"ping", 4, uart_done));
    pump(3000);
    assert(received_size == 0 && !errors);
    uart_model_wires = MODEL_LOOP_WIRE;
    assert(uart_task_start(PLATFORM_UART0, PLATFORM_UART0, (const uint8_t *)"pins", 4, uart_done));
    pump(3000);
    assert(received_size == 4 && !memcmp(received, "pins", 4) && !errors);

    uart_model_wires = MODEL_CROSS_WIRES;
    reverse_after_callback = true;
    unsigned before = uart_calls;
    assert(uart_task_start(PLATFORM_UART0, PLATFORM_UART1, (const uint8_t *)"both", 4, uart_done));
    pump(5000);
    assert(uart_calls == before + 2 && received_size == 4 && !memcmp(received, "both", 4));
    uint8_t block[64];
    for (unsigned i = 0; i < 64; ++i) block[i] = (uint8_t)i;
    assert(uart_task_start(PLATFORM_UART1, PLATFORM_UART0, block, 64, uart_done));
    pump(8000);
    assert(received_size == 32 && !memcmp(received, block, 32) && (errors & PLATFORM_UART_OE));
    platform_uart_rx_irq_set(true);
    assert(uart_task_start(PLATFORM_UART1, PLATFORM_UART0, block, 64, uart_done));
    pump(8000);
    assert(received_size == 64 && !memcmp(received, block, 64) && !errors && uart_model_irq_calls);
    platform_uart_rx_irq_set(false);
    platform_uart_parity_set(PLATFORM_UART0, PLATFORM_PARITY_EVEN);
    platform_uart_parity_set(PLATFORM_UART1, PLATFORM_PARITY_ODD);
    assert(uart_task_start(PLATFORM_UART1, PLATFORM_UART0, (const uint8_t *)"parity", 6, uart_done));
    pump(3000);
    assert((errors & PLATFORM_UART_PE) && received_size == 6 && !memcmp(received, "parity", 6));
    platform_uart_parity_set(PLATFORM_UART0, PLATFORM_PARITY_NONE);
    platform_uart_parity_set(PLATFORM_UART1, PLATFORM_PARITY_NONE);
    uart_model_scope = true;
    platform_uart_baud_set(PLATFORM_UART0, 9600);
    platform_uart_baud_set(PLATFORM_UART1, 9600);
    assert(block_task_start(4096, block_done));
    assert(!edge_task_start(PLATFORM_LINE_PUSH_PULL, edge_done));
    assert(!block_task_start(4096, block_done));
    assert(uart_task_start(PLATFORM_UART0, PLATFORM_UART1, (const uint8_t *)"U", 1, uart_done));
    pump(10000);
    assert(block_calls == 1 && !platform_adc_busy() && received_size == 1 && received[0] == 'U');
    assert(!uart_task_start(PLATFORM_UART0, PLATFORM_UART1, block, 65, uart_done));
    assert(!uart_task_start((platform_uart_t)-1, PLATFORM_UART1, block, 1, uart_done));
    // Partial reads preserve the rest of the IRQ ring, including index wraparound.
    init();
    platform_uart_rx_irq_set(true);
    for (unsigned round = 0; round < 4; ++round) {
        for (unsigned i = 0; i < 64; ++i) {
            while (!platform_uart_put(PLATFORM_UART1, block[i])) uart_model_advance(uart_model_now + 8);
        }
        uart_model_advance(uart_model_now + 8000);
        uint8_t first[17], rest[47];
        assert(platform_uart_read(PLATFORM_UART0, first, sizeof(first)) == 17);
        assert(platform_uart_read(PLATFORM_UART0, rest, sizeof(rest)) == 47);
        assert(!memcmp(first, block, 17) && !memcmp(rest, block + 17, 47));
        assert(platform_uart_read(PLATFORM_UART0, first, sizeof(first)) == 0);
        assert(platform_uart_errors(PLATFORM_UART0) == 0);
    }
    // The software receive buffer reports its own overflow as OE as well.
    for (unsigned round = 0; round < 3; ++round) {
        for (unsigned i = 0; i < 64; ++i) {
            while (!platform_uart_put(PLATFORM_UART1, block[i])) uart_model_advance(uart_model_now + 8);
        }
        uart_model_advance(uart_model_now + 8000);
    }
    assert(platform_uart_errors(PLATFORM_UART0) & PLATFORM_UART_OE);
    platform_uart_clear(PLATFORM_UART0);
    assert(!platform_uart_errors(PLATFORM_UART0));
    puts("PASS: RC modes/timeout, loop/wiring, reentrant exchanges, FIFO overrun, RX IRQ, parity, ADC scope");
    return 0;
}
