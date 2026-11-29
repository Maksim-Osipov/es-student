// Register and byte level model. Runs the real protocol, API, platform and slave code.
#include "api/api.h"
#include "platform/platform.h"
#include "slave/slave.h"
#include "stdio-text-protocol/stdio-text-protocol.h"

#include "pico/stdlib.h"
#include "pico/i2c_slave.h"
#include "hardware/spi.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static i2c_inst_t i2c_instances[2] = {{0}, {1}};
i2c_inst_t *const i2c0 = &i2c_instances[0], *const i2c1 = &i2c_instances[1];
static spi_inst_t spi_instances[2] = {{0}, {1}};
spi_inst_t *const spi0 = &spi_instances[0], *const spi1 = &spi_instances[1];
static const char *input;
static bool gp[30], gp_pulldown[30];
static uint gpio_function[30];
static bool sensor_spi, bridge_i2c, bridge_spi, repeated_start;
static uint8_t sensor_address = 0x76, slave_address, sensor_register;
static i2c_slave_handler_t i2c_event;
static const uint8_t *i2c_data;
static size_t i2c_available;
static int i2c_tx;
static uint64_t now_us;
static uint64_t spi_received_at;
static unsigned spi_byte_index;
static uint8_t spi_command, spi_received, spi_tx;
static bool spi_rx_ready, spi_slave_enabled, spi_dr_read, spi_dr_written;
static spi_hw_t spi1_hw;

void stdio_init_all(void) {}
void gpio_init(uint pin) { gp[pin] = false; }
void gpio_set_dir(uint pin, bool out) { assert(pin < 30 && out); }
void gpio_set_function(uint pin, uint function) { gpio_function[pin] = function; }
void gpio_disable_pulls(uint pin) { gp_pulldown[pin] = false; }
void gpio_pull_down(uint pin) { gp_pulldown[pin] = true; }
void gpio_pull_up(uint pin) { gp[pin] = true; }
bool gpio_get(uint pin) { return pin == 13 && bridge_spi ? gp[5] : gp[pin]; }
uint64_t get_absolute_time(void) { return now_us; }
uint32_t to_ms_since_boot(uint64_t time) { return (uint32_t)(time / 1000); }
void multicore_launch_core1(void (*entry)(void)) { (void)entry; abort(); }
int getchar_timeout_us(uint32_t timeout_us)
{
    assert(timeout_us == 0);
    return *input ? (unsigned char)*input++ : PICO_ERROR_TIMEOUT;
}

unsigned i2c_init(i2c_inst_t *bus, unsigned baud)
{
    assert(bus == i2c0 || bus == i2c1);
    assert(baud == 100000);
    return baud;
}

void i2c_slave_init(i2c_inst_t *bus, uint8_t address, i2c_slave_handler_t event)
{
    assert(bus == i2c1);
    slave_address = address;
    i2c_event = event;
}

size_t i2c_get_read_available(i2c_inst_t *bus)
{
    assert(bus == i2c1);
    return i2c_available;
}

uint8_t i2c_read_byte_raw(i2c_inst_t *bus)
{
    assert(bus == i2c1 && i2c_available != 0);
    --i2c_available;
    return *i2c_data++;
}

void i2c_write_byte_raw(i2c_inst_t *bus, uint8_t value)
{
    assert(bus == i2c1 && i2c_tx < 0);
    i2c_tx = value;
}

int i2c_write_timeout_us(i2c_inst_t *bus, uint8_t address, const uint8_t *data,
                         size_t size, bool nostop, unsigned timeout)
{
    assert(bus == i2c0 && timeout > 0 && !repeated_start);
    assert(size == (nostop ? 1u : 2u));
    assert(gpio_function[8] == GPIO_FUNC_I2C && gpio_function[9] == GPIO_FUNC_I2C);
    if (!sensor_spi && address == sensor_address)
    {
        sensor_register = data[0];
    }
    else if (bridge_i2c && address == slave_address)
    {
        assert(gpio_function[6] == GPIO_FUNC_I2C && gpio_function[7] == GPIO_FUNC_I2C);
        i2c_data = data;
        i2c_available = size;
        i2c_event(i2c1, I2C_SLAVE_RECEIVE);
        assert(i2c_available == 0);
        if (!nostop)
            i2c_event(i2c1, I2C_SLAVE_FINISH);
    }
    else
    {
        return -1;
    }
    repeated_start = nostop;
    return (int)size;
}

int i2c_read_timeout_us(i2c_inst_t *bus, uint8_t address, uint8_t *data,
                        size_t size, bool nostop, unsigned timeout)
{
    assert(bus == i2c0 && timeout > 0 && size == 1 && !nostop && repeated_start);
    repeated_start = false;
    if (!sensor_spi && address == sensor_address)
    {
        *data = sensor_register == 0xD0 ? 0x60 : 0x00;
    }
    else
    {
        assert(bridge_i2c && address == slave_address);
        i2c_tx = -1;
        i2c_event(i2c1, I2C_SLAVE_FINISH);
        i2c_event(i2c1, I2C_SLAVE_REQUEST);
        assert(i2c_tx >= 0);
        *data = (uint8_t)i2c_tx;
        i2c_event(i2c1, I2C_SLAVE_FINISH);
    }
    return 1;
}

static void service_spi_slave(void)
{
    // The production code accesses DR directly. Present a pending RX byte on
    // spi_is_readable() and collect a written TX value before the next read.
    slave_device_handle();
    if (spi_dr_written)
    {
        spi_tx = (uint8_t)spi1_hw.dr;
        spi_dr_written = false;
    }
}

void gpio_put(uint pin, bool value)
{
    gp[pin] = value;
    if (pin == 16 || pin == 5)
    {
        if (value)
        {
            if (spi_byte_index)
                assert(now_us - spi_received_at >= 2);
            if (bridge_spi && pin == 5 && spi_slave_enabled)
                service_spi_slave();
        }
        else
        {
            spi_byte_index = 0;
        }
    }
}

void busy_wait_us_32(uint32_t us)
{
    now_us += us;
    if (bridge_spi && !gp[5] && spi_slave_enabled)
        service_spi_slave();
}

unsigned spi_init(spi_inst_t *bus, unsigned baud)
{
    assert(baud == 100000);
    if (bus == spi1)
    {
        for (unsigned pin = 10; pin <= 13; ++pin)
            assert(gpio_function[pin] == GPIO_FUNC_NULL);

        spi_slave_enabled = false;
        spi_rx_ready = false;
        spi_tx = 0;
        spi_dr_read = spi_dr_written = false;
    }
    return baud;
}

void spi_set_format(spi_inst_t *bus, unsigned bits, int cpol, int cpha, int order)
{
    assert((bus == spi0 || bus == spi1) && bits == 8);
    assert(cpol == SPI_CPOL_1 && cpha == SPI_CPHA_1 && order == SPI_MSB_FIRST);
}

void spi_set_slave(spi_inst_t *bus, bool slave)
{
    assert(bus == spi1 && slave);
    spi_slave_enabled = slave;
}

bool spi_is_readable(spi_inst_t *bus)
{
    assert(bus == spi1);
    if (!spi_rx_ready)
        return false;

    spi_rx_ready = false;
    spi_dr_read = true;
    return true;
}

spi_hw_t *spi_get_hw(spi_inst_t *bus)
{
    assert(bus == spi1);
    if (spi_dr_read)
    {
        spi1_hw.dr = spi_received;
        spi_dr_read = false;
    }
    else
        spi_dr_written = true;
    return &spi1_hw;
}

static uint8_t clock_byte(uint8_t value)
{
    assert(gp[16] != gp[5]);
    assert(gpio_function[2] == GPIO_FUNC_SPI && gpio_function[3] == GPIO_FUNC_SPI &&
           gpio_function[4] == GPIO_FUNC_SPI && gp_pulldown[4]);
    bool first = spi_byte_index++ == 0;
    if (first)
        spi_command = value;

    now_us += 80;
    uint8_t reply = 0;
    if (bridge_spi && !gp[5])
    {
        assert(spi_slave_enabled && gpio_function[13] == GPIO_FUNC_SPI);
        reply = first ? 0 : spi_tx;
        spi_received = value;
        spi_rx_ready = true;
        spi_received_at = now_us;
        service_spi_slave();
    }
    else if (sensor_spi && !gp[16] && !first && spi_command == 0xD0)
    {
        reply = 0x60;
    }
    spi_received_at = now_us;
    return reply;
}

int spi_write_blocking(spi_inst_t *bus, const uint8_t *data, size_t size)
{
    assert(bus == spi0);
    for (size_t n = 0; n < size; ++n)
        clock_byte(data[n]);
    return (int)size;
}

int spi_read_blocking(spi_inst_t *bus, uint8_t repeated, uint8_t *data, size_t size)
{
    assert(bus == spi0 && spi_byte_index == 1);
    if (bridge_spi && !gp[5])
        assert(now_us - spi_received_at >= 100);
    for (size_t n = 0; n < size; ++n)
        data[n] = clock_byte(repeated);
    return (int)size;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i)
    {
        if (!strcmp(argv[i], "--sensor-spi"))
            sensor_spi = true;
        else if (!strcmp(argv[i], "--address-77"))
            sensor_address = 0x77;
        else if (!strcmp(argv[i], "--bridge-i2c"))
            bridge_i2c = true;
        else if (!strcmp(argv[i], "--bridge-spi"))
            bridge_spi = true;
        else
            return 2;
    }

    platform_master_init();
    slave_device_init();
    service_spi_slave();
    stdio_text_protocol_init();

    char line[192];
    while (fgets(line, sizeof(line), stdin))
    {
        for (input = line; *input;)
        {
            const command_t *command = stdio_text_protocol_handle();
            if (command)
                api_handle(command);
            service_spi_slave();
        }
        puts("@end");
        fflush(stdout);
    }
    return 0;
}
