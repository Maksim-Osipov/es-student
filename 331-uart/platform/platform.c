#include "platform/platform.h"
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/uart.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/sync.h"

#define LED_PIN 25
#define BUTTON_PIN 15
#define LINE_PIN 22
#define ADC_PIN 26
#define ADC_CHANNEL 0
#define ADC_VREF_V 3.3f
#define ADC_LEVELS 4096
#define UART0_TX_PIN 0
#define UART0_RX_PIN 1
#define UART1_TX_PIN 8
#define UART1_RX_PIN 9
#define UART_BAUD 115200
#define RX_BUFFER_SIZE 128
#define UART_FIFO_SIZE 32

static volatile uint8_t rx_buffer[RX_BUFFER_SIZE];
static volatile uint32_t rx_head, rx_tail;
static volatile uint32_t rx_errors[2];
static int block_channel;
static uint16_t block_samples[PLATFORM_BLOCK_MAX];
static volatile bool block_active, block_ready;
static uint32_t block_started_us;
static volatile uint32_t block_finished_us;

static uart_inst_t *uart_of(platform_uart_t uart) { return uart == PLATFORM_UART0 ? uart0 : uart1; }
static void on_uart0_rx(void)
{
    // Bounded work: drain at most one hardware FIFO per interrupt.
    for (unsigned i = 0; i < UART_FIFO_SIZE && uart_is_readable(uart0); ++i) {
        uint32_t word = uart_get_hw(uart0)->dr;
        rx_errors[0] |= (word >> 8) & 0xf;
        if (rx_head - rx_tail < RX_BUFFER_SIZE) rx_buffer[rx_head++ % RX_BUFFER_SIZE] = (uint8_t)word;
        else rx_errors[0] |= PLATFORM_UART_OE;
    }
    rx_errors[0] |= uart_get_hw(uart0)->rsr & 0xf;
}
static void adc_one_shot(void)
{
    adc_run(false);
    adc_fifo_drain();
    adc_fifo_setup(false, false, 0, false, false);
    adc_set_clkdiv(0);
}
static void on_block_done(void)
{
    dma_channel_acknowledge_irq1(block_channel);
    block_finished_us = time_us_32();
    adc_one_shot();
    block_ready = true;
    block_active = false;
}

void platform_init(void)
{
    stdio_init_all();
    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);
    gpio_put(LED_PIN, false);
    gpio_init(BUTTON_PIN);
    gpio_set_dir(BUTTON_PIN, GPIO_IN);
    gpio_pull_up(BUTTON_PIN);
    gpio_init(LINE_PIN);
    platform_line_set(PLATFORM_LINE_PUSH_PULL, false);
    adc_init();
    adc_gpio_init(ADC_PIN);
    uart_init(uart0, UART_BAUD);
    uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
    platform_uart_loop_set(false);
    uart_init(uart1, UART_BAUD);
    uart_set_format(uart1, 8, 1, UART_PARITY_NONE);
    gpio_set_function(UART1_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART1_RX_PIN, GPIO_FUNC_UART);
    rx_head = rx_tail = 0;
    rx_errors[0] = rx_errors[1] = 0;
    uart_set_irqs_enabled(uart0, false, false);
    irq_set_exclusive_handler(UART0_IRQ, on_uart0_rx);
    irq_set_enabled(UART0_IRQ, true);
    block_active = block_ready = false;
    block_channel = dma_claim_unused_channel(true);
    dma_channel_set_irq1_enabled(block_channel, true);
    irq_set_exclusive_handler(DMA_IRQ_1, on_block_done);
    irq_set_enabled(DMA_IRQ_1, true);
}
void platform_led_set(bool on) { gpio_put(LED_PIN, on); }
bool platform_button_read(void) { return !gpio_get(BUTTON_PIN); }
float platform_voltage_read(void)
{
    adc_select_input(ADC_CHANNEL);
    return adc_read() * ADC_VREF_V / ADC_LEVELS;
}
void platform_line_set(platform_line_mode_t mode, bool high)
{
    if (mode == PLATFORM_LINE_PUSH_PULL) {
        gpio_disable_pulls(LINE_PIN);
        gpio_put(LINE_PIN, high);
        gpio_set_dir(LINE_PIN, GPIO_OUT);
    } else {
        gpio_pull_up(LINE_PIN);
        gpio_put(LINE_PIN, false);
        gpio_set_dir(LINE_PIN, high ? GPIO_IN : GPIO_OUT);
    }
}
void platform_uart_loop_set(bool internal)
{
    uint function = internal ? GPIO_FUNC_NULL : GPIO_FUNC_UART;
    gpio_set_function(UART0_TX_PIN, function);
    gpio_set_function(UART0_RX_PIN, function);
    if (internal) hw_set_bits(&uart_get_hw(uart0)->cr, UART_UARTCR_LBE_BITS);
    else hw_clear_bits(&uart_get_hw(uart0)->cr, UART_UARTCR_LBE_BITS);
}
void platform_uart_clear(platform_uart_t uart)
{
    uint32_t saved = save_and_disable_interrupts();
    uart_inst_t *u = uart_of(uart);
    for (unsigned i = 0; i < UART_FIFO_SIZE && uart_is_readable(u); ++i) (void)uart_get_hw(u)->dr;
    uart_get_hw(u)->rsr = 0;
    rx_errors[uart] = 0;
    if (uart == PLATFORM_UART0) rx_head = rx_tail = 0;
    restore_interrupts(saved);
}
bool platform_uart_put(platform_uart_t uart, uint8_t byte)
{
    uart_inst_t *u = uart_of(uart);
    if (!uart_is_writable(u)) return false;
    uart_putc_raw(u, byte);
    return true;
}
bool platform_uart_busy(platform_uart_t uart) { return (uart_get_hw(uart_of(uart))->fr & UART_UARTFR_BUSY_BITS) != 0; }
size_t platform_uart_read(platform_uart_t uart, uint8_t *data, size_t size)
{
    uint32_t saved = save_and_disable_interrupts();
    size_t n = 0;
    if (uart == PLATFORM_UART0) {
        while (n < size && rx_tail != rx_head) data[n++] = rx_buffer[rx_tail++ % RX_BUFFER_SIZE];
    }
    uart_inst_t *u = uart_of(uart);
    while (n < size && uart_is_readable(u)) {
        uint32_t word = uart_get_hw(u)->dr;
        data[n++] = (uint8_t)word;
        rx_errors[uart] |= (word >> 8) & 0xf;
    }
    rx_errors[uart] |= uart_get_hw(u)->rsr & 0xf;
    restore_interrupts(saved);
    return n;
}
uint32_t platform_uart_errors(platform_uart_t uart) { return rx_errors[uart] | (uart_get_hw(uart_of(uart))->rsr & 0xf); }
uint32_t platform_uart_baud_set(platform_uart_t uart, uint32_t baud) { return uart_set_baudrate(uart_of(uart), baud); }
void platform_uart_parity_set(platform_uart_t uart, platform_parity_t parity)
{
    static const uart_parity_t parities[] = {UART_PARITY_NONE, UART_PARITY_EVEN, UART_PARITY_ODD};
    uart_set_format(uart_of(uart), 8, 1, parities[parity]);
}
void platform_uart_rx_irq_set(bool on) { uart_set_irqs_enabled(uart0, on, false); }
bool platform_adc_busy(void) { return block_active; }
bool platform_block_start(uint32_t count)
{
    if (block_active || !count || count > PLATFORM_BLOCK_MAX) return false;
    adc_select_input(ADC_CHANNEL);
    adc_fifo_drain();
    adc_fifo_setup(true, true, 1, false, false);
    // RP2040 maximum conversion rate: back-to-back conversions, not divider 95.
    adc_set_clkdiv(0);
    dma_channel_config cfg = dma_channel_get_default_config(block_channel);
    channel_config_set_transfer_data_size(&cfg, DMA_SIZE_16);
    channel_config_set_read_increment(&cfg, false);
    channel_config_set_write_increment(&cfg, true);
    channel_config_set_dreq(&cfg, DREQ_ADC);
    block_ready = false;
    block_active = true;
    dma_channel_acknowledge_irq1(block_channel);
    dma_channel_configure(block_channel, &cfg, block_samples, &adc_hw->fifo, count, true);
    block_started_us = time_us_32();
    adc_run(true);
    return true;
}
bool platform_block_done(void) { return block_ready; }
const uint16_t *platform_block_samples(void) { return block_samples; }
uint32_t platform_block_time_us(void) { return block_finished_us - block_started_us; }
