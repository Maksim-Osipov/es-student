#pragma once
#include <stdbool.h>
#define DMA_IRQ_0 0
#define DMA_IRQ_1 1
#define UART0_IRQ 2
void irq_set_exclusive_handler(unsigned irq, void (*handler)(void));
void irq_set_enabled(unsigned irq, bool enabled);
