#include "slave/slave.h"
#include "platform/platform.h"

#ifdef LESSON_413_BLINK

enum { BLINK_PERIOD_MS = 500 };
static uint32_t last_change;
static bool led_on;

void slave_device_init(void)
{
    platform_led_init();
    last_change = platform_time_ms();
}

void slave_device_handle(void)
{
    if (platform_time_ms() - last_change >= BLINK_PERIOD_MS)
    {
        last_change += BLINK_PERIOD_MS;
        led_on = !led_on;
        platform_led_set(led_on);
    }
}

#else

#include <stdatomic.h>

static _Atomic uint8_t led_state; // Written by the core 1 loop and I2C ISR.
static enum { SPI_COMMAND, SPI_DATA, SPI_DONE } spi_phase;
static uint8_t spi_register;
static bool spi_reading;

static uint8_t read_register(uint8_t reg)
{
    if (reg == SLAVE_REG_STATE)
        return atomic_load_explicit(&led_state, memory_order_relaxed);

    return 0xFF;
}

static void write_register(uint8_t reg, uint8_t value)
{
    if (reg == SLAVE_REG_CMD && (value == 'e' || value == 'd'))
        atomic_store_explicit(&led_state, value == 'e', memory_order_relaxed);
    else if (reg == SLAVE_REG_STATE && value <= 1)
        atomic_store_explicit(&led_state, value, memory_order_relaxed);
}

void slave_device_init(void)
{
    atomic_store_explicit(&led_state, 0, memory_order_relaxed);
    spi_phase = SPI_COMMAND;
    platform_slave_init(SLAVE_I2C_ADDRESS, read_register, write_register);
}

static void handle_spi_byte(uint8_t byte)
{
    switch (spi_phase)
    {
    case SPI_COMMAND:
        spi_register = byte & 0x7F;
        spi_reading = (byte & 0x80) != 0;
        if (spi_reading)
            platform_spi_slave_reply(read_register(spi_register));
        else
            platform_spi_slave_reply(0);
        spi_phase = SPI_DATA;
        break;
    case SPI_DATA:
        if (!spi_reading)
            write_register(spi_register, byte);
        spi_phase = SPI_DONE;
        break;
    case SPI_DONE:
        break;
    }
}

void slave_device_handle(void)
{
    uint8_t byte;
    while (platform_spi_slave_receive(&byte))
        handle_spi_byte(byte);

    if (spi_phase != SPI_COMMAND && !platform_spi_slave_selected())
    {
        platform_spi_slave_reset();
        spi_phase = SPI_COMMAND;
    }

    uint8_t state = atomic_load_explicit(&led_state, memory_order_relaxed);
    platform_led_set(state != 0);
}

#endif
