// Educational single-sample UART receiver and ideal RC/ADC/DMA model.
// Real platform C code runs above these SDK replacements.
#include "model.h"
#include "pico/stdlib.h"
#include "hardware/uart.h"
#include "hardware/adc.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

uint64_t uart_model_now;
unsigned uart_model_wires = MODEL_CROSS_WIRES;
bool uart_model_scope, uart_model_disconnected;
bool uart_model_dir[30], uart_model_out[30], uart_model_pullup[30];
unsigned uart_model_function[30], uart_model_baud[2], uart_model_parity[2];
unsigned uart_model_dropped[2], uart_model_irq_calls;
double uart_model_capacitance = 4.7;
static uart_inst_t instances[2] = {{0}, {1}};
uart_inst_t *uart0 = &instances[0], *uart1 = &instances[1];
typedef struct {
    uart_hw_t hw;
    uint8_t tx[32];
    uint32_t rx[32];
    unsigned tx_head, tx_count, rx_head, rx_count;
    bool tx_busy, tx_level, irq_on, rx_active, rx_level;
    uint8_t tx_byte, rx_byte;
    unsigned tx_pos, rx_pos, rx_errors;
    double tx_next, rx_next, rx_timeout;
} model_uart_t;
static model_uart_t ports[2];
static bool interrupts_enabled = true, irq_enabled[3];
static void (*handlers[3])(void);
typedef struct { double at; bool level; } level_t;
static level_t history[65536];
static unsigned history_count;
static double rc_value, rc_at;
static adc_hw_t adc_regs;
adc_hw_t *adc_hw = &adc_regs;
static dma_channel_config dma_cfg;
static uint16_t *dma_dest;
static unsigned dma_count;
static bool dma_active, dma_irq_enabled, adc_running;
static uint64_t adc_started, dma_due;

void uart_model_reset(void)
{
    uart_model_now = 0;
    memset(ports, 0, sizeof(ports));
    memset(uart_model_dir, 0, sizeof(uart_model_dir));
    memset(uart_model_out, 0, sizeof(uart_model_out));
    memset(uart_model_pullup, 0, sizeof(uart_model_pullup));
    memset(uart_model_function, 0, sizeof(uart_model_function));
    memset(uart_model_dropped, 0, sizeof(uart_model_dropped));
    memset(handlers, 0, sizeof(handlers));
    memset(irq_enabled, 0, sizeof(irq_enabled));
    history_count = uart_model_irq_calls = 0;
    rc_value = rc_at = 0;
    adc_running = dma_active = false;
    interrupts_enabled = true;
    uart_model_disconnected = false;
    for (unsigned i = 0; i < 2; ++i) {
        ports[i].tx_level = ports[i].rx_level = true;
        ports[i].tx_next = ports[i].rx_next = ports[i].rx_timeout = INFINITY;
    }
}
uint64_t time_us_64(void) { return uart_model_now; }
uint32_t time_us_32(void) { return (uint32_t)uart_model_now; }
void stdio_init_all(void) {}
static double rc_voltage(void)
{
    double target = uart_model_dir[22] ? (uart_model_out[22] ? 3.3 : 0) : (uart_model_pullup[22] ? 3.3 : 0);
    double resistance = uart_model_dir[22] ? 1000 : 61000;
    double tau_us = resistance * uart_model_capacitance;
    return target + (rc_value - target) * exp(-((double)uart_model_now - rc_at) / tau_us);
}
static void rc_sync(void) { rc_value = rc_voltage(); rc_at = (double)uart_model_now; }
void gpio_init(uint pin) { uart_model_out[pin] = false; }
void gpio_set_dir(uint pin, bool output) { if (pin == 22) rc_sync(); uart_model_dir[pin] = output; }
void gpio_put(uint pin, bool on) { if (pin == 22) rc_sync(); uart_model_out[pin] = on; }
bool gpio_get(uint pin) { return uart_model_out[pin] || uart_model_pullup[pin]; }
void gpio_pull_up(uint pin) { if (pin == 22) rc_sync(); uart_model_pullup[pin] = true; }
void gpio_disable_pulls(uint pin) { if (pin == 22) rc_sync(); uart_model_pullup[pin] = false; }
void gpio_set_function(uint pin, uint function) { uart_model_function[pin] = function; }
unsigned uart_set_baudrate(uart_inst_t *uart, unsigned baud)
{
    unsigned i = uart->index;
    assert(!ports[i].tx_busy && baud);
    uint32_t div = (8 * 125000000u / baud) + 1;
    uint32_t integer = div >> 7, fraction = (div & 0x7f) >> 1;
    if (!integer) { integer = 1; fraction = 0; }
    uart_model_baud[i] = 500000000u / (64 * integer + fraction);
    return uart_model_baud[i];
}
unsigned uart_init(uart_inst_t *uart, unsigned baud) { return uart_set_baudrate(uart, baud); }
uart_hw_t *uart_get_hw(uart_inst_t *uart) { return &ports[uart->index].hw; }
void uart_set_format(uart_inst_t *uart, unsigned data, unsigned stop, uart_parity_t parity)
{
    assert(data == 8 && stop == 1 && !ports[uart->index].tx_busy);
    uart_model_parity[uart->index] = (unsigned)parity;
}
static void service_rx_irq(void)
{
    model_uart_t *p = &ports[0];
    if (interrupts_enabled && irq_enabled[UART0_IRQ] && p->irq_on && p->rx_count &&
        (p->rx_count >= 4 || p->rx_timeout <= (double)uart_model_now)) {
        ++uart_model_irq_calls;
        handlers[UART0_IRQ]();
        if (!p->rx_count) p->rx_timeout = INFINITY;
    }
}
void uart_set_irqs_enabled(uart_inst_t *uart, bool rx, bool tx)
{
    assert(!tx);
    ports[uart->index].irq_on = rx;
    service_rx_irq();
}
bool uart_is_readable(uart_inst_t *uart)
{
    model_uart_t *p = &ports[uart->index];
    if (!p->rx_count) return false;
    // Model the following UARTDR load: present and pop exactly one FIFO word.
    p->hw.dr = p->rx[p->rx_head++ % 32];
    --p->rx_count;
    return true;
}
unsigned uart_model_fifo_count(unsigned uart) { return ports[uart].rx_count; }
bool uart_is_writable(uart_inst_t *uart) { return ports[uart->index].tx_count < 32; }
static void begin_tx(unsigned i, uint8_t byte, double at)
{
    model_uart_t *p = &ports[i];
    p->tx_byte = byte;
    p->tx_pos = 0;
    p->tx_busy = true;
    p->hw.fr |= UART_UARTFR_BUSY_BITS;
    p->tx_next = at;
}
void uart_putc_raw(uart_inst_t *uart, char byte)
{
    unsigned i = uart->index;
    model_uart_t *p = &ports[i];
    assert(p->tx_count < 32);
    if (!p->tx_busy) begin_tx(i, (uint8_t)byte, (double)uart_model_now + 24);
    else p->tx[(p->tx_head + p->tx_count++) % 32] = (uint8_t)byte;
}
static int receiver_for(unsigned tx)
{
    if (tx == 0 && (ports[0].hw.cr & UART_UARTCR_LBE_BITS)) return 0;
    if (tx == 0 && uart_model_function[0] != GPIO_FUNC_UART) return -1;
    if (tx == 1 && uart_model_function[8] != GPIO_FUNC_UART) return -1;
    if (uart_model_wires == MODEL_LOOP_WIRE && tx == 0 && uart_model_function[1] == GPIO_FUNC_UART) return 0;
    if (uart_model_wires == MODEL_CROSS_WIRES) {
        if (tx == 0 && uart_model_function[9] == GPIO_FUNC_UART) return 1;
        if (tx == 1 && uart_model_function[1] == GPIO_FUNC_UART) return 0;
    }
    return -1;
}
static void line_level(unsigned tx, bool level, double at)
{
    model_uart_t *p = &ports[tx];
    if (p->tx_level == level) return;
    p->tx_level = level;
    if (tx == 0) {
        assert(history_count < 65536);
        history[history_count++] = (level_t){at, level};
    }
    int rx = receiver_for(tx);
    if (rx < 0) return;
    model_uart_t *receiver = &ports[rx];
    bool falling = receiver->rx_level && !level;
    receiver->rx_level = level;
    if (falling && !receiver->rx_active) {
        receiver->rx_active = true;
        receiver->rx_pos = 0;
        receiver->rx_byte = 0;
        receiver->rx_errors = 0;
        // One 16x clock of start-edge detection latency, then bit-centre sampling.
        receiver->rx_next = at + (.5 + 1.0 / 16) * 1e6 / uart_model_baud[rx];
    }
}
static unsigned ones(uint8_t byte)
{
    unsigned count = 0;
    for (unsigned i = 0; i < 8; ++i) count += (byte >> i) & 1;
    return count;
}
static void tx_bit(unsigned i, double at)
{
    model_uart_t *p = &ports[i];
    bool parity = uart_model_parity[i] != UART_PARITY_NONE;
    unsigned end = parity ? 11 : 10;
    unsigned bit = p->tx_pos++;
    if (bit == end) {
        line_level(i, true, at);
        if (p->tx_count) {
            uint8_t next = p->tx[p->tx_head++ % 32];
            --p->tx_count;
            begin_tx(i, next, at);
        } else {
            p->tx_busy = false;
            p->hw.fr &= ~UART_UARTFR_BUSY_BITS;
            p->tx_next = INFINITY;
        }
        return;
    }
    bool high = bit == 0 ? false : bit <= 8 ? ((p->tx_byte >> (bit - 1)) & 1) != 0 : true;
    if (parity && bit == 9) high = ((ones(p->tx_byte) + (uart_model_parity[i] == UART_PARITY_ODD)) & 1) != 0;
    line_level(i, high, at);
    p->tx_next = at + 1e6 / uart_model_baud[i];
}
static void rx_sample(unsigned i, double at)
{
    model_uart_t *p = &ports[i];
    unsigned pos = p->rx_pos++;
    bool parity = uart_model_parity[i] != UART_PARITY_NONE;
    if (pos == 0 && p->rx_level) { p->rx_active = false; p->rx_next = INFINITY; return; }
    if (pos >= 1 && pos <= 8 && p->rx_level) p->rx_byte |= (uint8_t)(1u << (pos - 1));
    if (parity && pos == 9) {
        bool wanted = ((ones(p->rx_byte) + (uart_model_parity[i] == UART_PARITY_ODD)) & 1) != 0;
        if (p->rx_level != wanted) p->rx_errors |= 2;
    }
    if (pos == (parity ? 10u : 9u)) {
        if (!p->rx_level) p->rx_errors |= 1;
        if (!p->rx_level && !p->rx_byte) p->rx_errors |= 4;
        p->hw.rsr |= p->rx_errors;
        if (p->rx_count == 32) { p->hw.rsr |= 8; ++uart_model_dropped[i]; }
        else p->rx[(p->rx_head + p->rx_count++) % 32] = p->rx_byte | (p->rx_errors << 8);
        p->rx_active = false;
        p->rx_next = INFINITY;
        p->rx_timeout = at + 32e6 / uart_model_baud[i];
        service_rx_irq();
    } else p->rx_next = at + 1e6 / uart_model_baud[i];
}
void adc_init(void) {}
void adc_gpio_init(unsigned pin) { assert(pin == 26); }
void adc_select_input(unsigned input) { assert(input == 0); }
static uint16_t sample_at(double at)
{
    if (uart_model_disconnected) return 1241;
    if (uart_model_scope) {
        bool high = true;
        for (unsigned i = history_count; i > 0; --i) if (history[i - 1].at <= at) { high = history[i - 1].level; break; }
        return high ? 4095 : 0;
    }
    long raw = lround(rc_voltage() * 4096 / 3.3);
    return (uint16_t)(raw < 0 ? 0 : raw > 4095 ? 4095 : raw);
}
uint16_t adc_read(void)
{
    uint16_t raw = sample_at((double)uart_model_now);
    uart_model_advance(uart_model_now + 2);
    return raw;
}
void adc_fifo_drain(void) {}
void adc_fifo_setup(bool enabled, bool dreq, unsigned threshold, bool error, bool shift)
{ (void)enabled; (void)dreq; (void)threshold; assert(!error && !shift); }
void adc_set_clkdiv(float divider) { assert(divider == 0); }
void adc_run(bool enabled)
{
    adc_running = enabled;
    if (enabled) { adc_started = uart_model_now; dma_due = adc_started + dma_count * 2; }
}
int dma_claim_unused_channel(bool required) { (void)required; return 0; }
dma_channel_config dma_channel_get_default_config(unsigned channel) { return (dma_channel_config){.chain = channel}; }
void channel_config_set_transfer_data_size(dma_channel_config *cfg, unsigned size) { cfg->size = size; }
void channel_config_set_read_increment(dma_channel_config *cfg, bool on) { cfg->read_increment = on; }
void channel_config_set_write_increment(dma_channel_config *cfg, bool on) { cfg->write_increment = on; }
void channel_config_set_dreq(dma_channel_config *cfg, unsigned request) { cfg->dreq = request; }
void dma_channel_configure(unsigned channel, const dma_channel_config *cfg, void *write,
                           const volatile void *read, unsigned count, bool trigger)
{
    (void)channel;
    assert(read == &adc_hw->fifo && cfg->size == DMA_SIZE_16 && cfg->dreq == DREQ_ADC && !cfg->read_increment && cfg->write_increment);
    dma_cfg = *cfg; dma_dest = write; dma_count = count; dma_active = trigger;
}
void dma_channel_set_irq1_enabled(unsigned channel, bool enabled) { (void)channel; dma_irq_enabled = enabled; }
void dma_channel_acknowledge_irq1(unsigned channel) { (void)channel; }
void irq_set_exclusive_handler(unsigned irq, void (*handler)(void)) { handlers[irq] = handler; }
void irq_set_enabled(unsigned irq, bool enabled) { irq_enabled[irq] = enabled; }
uint32_t save_and_disable_interrupts(void) { uint32_t saved = interrupts_enabled; interrupts_enabled = false; return saved; }
void restore_interrupts(uint32_t saved) { interrupts_enabled = saved != 0; service_rx_irq(); }
void uart_model_advance(uint64_t target)
{
    for (;;) {
        double next = (double)target + 1;
        int tx = -1, rx = -1;
        bool dma = false, timeout = false;
        for (unsigned i = 0; i < 2; ++i) {
            if (ports[i].tx_busy && ports[i].tx_next < next) { next = ports[i].tx_next; tx = (int)i; rx = -1; }
            if (ports[i].rx_active && ports[i].rx_next < next) { next = ports[i].rx_next; rx = (int)i; tx = -1; }
        }
        if (ports[0].irq_on && ports[0].rx_count && ports[0].rx_timeout < next) {
            next = ports[0].rx_timeout; tx = rx = -1; timeout = true;
        }
        if (dma_active && adc_running && (double)dma_due < next) {
            next = (double)dma_due; tx = rx = -1; timeout = false; dma = true;
        }
        if (next > (double)target) break;
        if (uart_model_now < (uint64_t)next) uart_model_now = (uint64_t)next;
        if (dma) {
            for (unsigned i = 0; i < dma_count; ++i) dma_dest[i] = sample_at((double)adc_started + (i + 1) * 2);
            dma_active = false;
            if (interrupts_enabled && dma_irq_enabled && irq_enabled[DMA_IRQ_1]) handlers[DMA_IRQ_1]();
        } else if (timeout) {
            ports[0].rx_timeout = INFINITY;
            if (interrupts_enabled && irq_enabled[UART0_IRQ]) { ++uart_model_irq_calls; handlers[UART0_IRQ](); }
        } else if (tx >= 0) tx_bit((unsigned)tx, next);
        else if (rx >= 0) rx_sample((unsigned)rx, next);
    }
    if (uart_model_now < target) uart_model_now = target;
}
