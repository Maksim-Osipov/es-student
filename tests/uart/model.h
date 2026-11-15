#pragma once
#include <stdbool.h>
#include <stdint.h>
enum { MODEL_NO_WIRES, MODEL_LOOP_WIRE, MODEL_CROSS_WIRES };
extern uint64_t uart_model_now;
extern unsigned uart_model_wires;
extern bool uart_model_scope, uart_model_disconnected;
extern bool uart_model_dir[30], uart_model_out[30], uart_model_pullup[30];
extern unsigned uart_model_function[30], uart_model_baud[2], uart_model_parity[2];
extern unsigned uart_model_dropped[2], uart_model_irq_calls;
extern double uart_model_capacitance;
void uart_model_reset(void);
void uart_model_advance(uint64_t target);
unsigned uart_model_fifo_count(unsigned uart);
