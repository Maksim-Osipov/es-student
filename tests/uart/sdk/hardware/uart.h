#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { unsigned index; } uart_inst_t;
typedef struct { volatile uint32_t dr, rsr, fr, cr; } uart_hw_t;
typedef enum { UART_PARITY_NONE, UART_PARITY_EVEN, UART_PARITY_ODD } uart_parity_t;
extern uart_inst_t *uart0, *uart1;
#define UART_UARTCR_LBE_BITS (1u << 7)
#define UART_UARTFR_BUSY_BITS (1u << 3)
unsigned uart_init(uart_inst_t *uart, unsigned baud);
uart_hw_t *uart_get_hw(uart_inst_t *uart);
bool uart_is_readable(uart_inst_t *uart);
bool uart_is_writable(uart_inst_t *uart);
void uart_putc_raw(uart_inst_t *uart, char byte);
unsigned uart_set_baudrate(uart_inst_t *uart, unsigned baud);
void uart_set_format(uart_inst_t *uart, unsigned data, unsigned stop, uart_parity_t parity);
void uart_set_irqs_enabled(uart_inst_t *uart, bool rx, bool tx);
static inline void hw_set_bits(volatile uint32_t *word, uint32_t bits) { *word |= bits; }
static inline void hw_clear_bits(volatile uint32_t *word, uint32_t bits) { *word &= ~bits; }
