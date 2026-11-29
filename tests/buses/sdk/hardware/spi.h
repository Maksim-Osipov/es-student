#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { int index; } spi_inst_t;
typedef struct { uint32_t dr; } spi_hw_t;
enum { SPI_CPOL_1 = 1, SPI_CPHA_1 = 1, SPI_MSB_FIRST = 1 };
extern spi_inst_t *const spi0, *const spi1;
unsigned spi_init(spi_inst_t *bus, unsigned baud);
void spi_set_format(spi_inst_t *bus, unsigned bits, int cpol, int cpha, int order);
void spi_set_slave(spi_inst_t *bus, bool slave);
bool spi_is_readable(spi_inst_t *bus);
spi_hw_t *spi_get_hw(spi_inst_t *bus);
int spi_write_blocking(spi_inst_t *bus, const uint8_t *data, size_t size);
int spi_read_blocking(spi_inst_t *bus, uint8_t repeated, uint8_t *data, size_t size);
