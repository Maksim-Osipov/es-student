#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { int index; } i2c_inst_t;
extern i2c_inst_t *const i2c0, *const i2c1;
unsigned i2c_init(i2c_inst_t *bus, unsigned baud);
int i2c_write_timeout_us(i2c_inst_t *bus, uint8_t address, const uint8_t *data,
                         size_t size, bool nostop, unsigned timeout);
int i2c_read_timeout_us(i2c_inst_t *bus, uint8_t address, uint8_t *data,
                        size_t size, bool nostop, unsigned timeout);
size_t i2c_get_read_available(i2c_inst_t *bus);
uint8_t i2c_read_byte_raw(i2c_inst_t *bus);
void i2c_write_byte_raw(i2c_inst_t *bus, uint8_t value);
