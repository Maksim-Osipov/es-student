// Deterministic SDK model: real platform C code runs above these fake peripherals.
#include "model.h"
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/dma.h"
#include "hardware/watchdog.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

uint64_t model_now, model_boot_us;
bool model_microphone, model_abort_violation, model_pins[30], model_fail_timer;
unsigned model_reboots;
float model_adc_divider;
bool model_adc_shift;
void (*model_reset_callback)(void);
void (*model_raw_sink)(const char *, int);
static adc_hw_t adc_regs;
adc_hw_t *adc_hw = &adc_regs;
static watchdog_hw_t watchdog_regs;
watchdog_hw_t *watchdog_hw = &watchdog_regs;
typedef struct { bool active; uint64_t period, next; repeating_timer_t *timer; bool (*callback)(repeating_timer_t *); } model_timer_t;
typedef struct {
    dma_channel_config cfg;
    unsigned count;
    uint8_t *write;
    bool active, irq0, irq1, pending0, pending1;
    uint64_t due;
} channel_t;
static model_timer_t timers[8];
static channel_t channels[12];
static unsigned claimed, adc_input;
static void (*irq_handlers[2])(void);
static bool irq_enabled[2], interrupts_enabled = true, adc_running, watchdog_reset;
static uint64_t adc_started, adc_transferred, watchdog_period, watchdog_due;
static double adc_rate;
typedef struct { uint64_t at; double hz; } tone_t;
static tone_t tones[512];
static unsigned tone_count, tone_wrap;
void model_reset(void)
{
    memset(timers, 0, sizeof(timers));
    memset(channels, 0, sizeof(channels));
    memset(irq_handlers, 0, sizeof(irq_handlers));
    memset(irq_enabled, 0, sizeof(irq_enabled));
    memset(model_pins, 0, sizeof(model_pins));
    claimed = adc_input = tone_count = 0;
    adc_running = false;
    interrupts_enabled = true;
    watchdog_period = watchdog_due = 0;
    model_boot_us = model_now;
    model_adc_divider = 0;
    model_adc_shift = false;
    model_fail_timer = false;
}
uint64_t time_us_64(void) { return model_now - model_boot_us; }
uint32_t time_us_32(void) { return (uint32_t)time_us_64(); }
void stdio_init_all(void) {}
void gpio_init(uint pin) { model_pins[pin] = false; }
void gpio_set_dir(uint pin, bool output) { (void)pin; (void)output; }
void gpio_put(uint pin, bool value) { model_pins[pin] = value; }
bool gpio_get(uint pin) { return model_pins[pin]; }
void gpio_pull_up(uint pin) { model_pins[pin] = true; }
void gpio_set_function(uint pin, uint function) { assert(pin == 20 && function == GPIO_FUNC_PWM); }
bool add_repeating_timer_us(int64_t delay, bool (*callback)(repeating_timer_t *), void *user, repeating_timer_t *timer)
{
    (void)user;
    if (model_fail_timer || !delay) return false;
    for (int i = 0; i < 8; ++i) if (!timers[i].active) {
        uint64_t period = (uint64_t)(delay < 0 ? -delay : delay);
        timer->slot = i;
        timers[i] = (model_timer_t){true, period, model_now + period, timer, callback};
        return true;
    }
    return false;
}
bool add_repeating_timer_ms(int32_t delay, bool (*callback)(repeating_timer_t *), void *user, repeating_timer_t *timer)
{
    return add_repeating_timer_us((int64_t)delay * 1000, callback, user, timer);
}
bool cancel_repeating_timer(repeating_timer_t *timer)
{
    bool was = timers[timer->slot].active;
    timers[timer->slot].active = false;
    return was;
}
static uint16_t input_at(double us)
{
    if (model_microphone) {
        // Synthetic varying harmonic signal, not recorded speech.
        double t = us / 1e6;
        double envelope = .15 + .85 * pow(sin(3.141592653589793 * t * 1.7), 2);
        return (uint16_t)(1544 + envelope * (180 * sin(t * 2 * 3.141592653589793 * 170) +
                                            70 * sin(t * 2 * 3.141592653589793 * 340)));
    }
    for (unsigned i = tone_count; i > 0; --i) if ((double)tones[i - 1].at <= us) {
        if (!tones[i - 1].hz) return 12;
        double phase = (us - (double)tones[i - 1].at) * tones[i - 1].hz / 1e6;
        return phase - floor(phase) < .5 ? 4095 : 0;
    }
    return 12;
}
void adc_init(void) {}
void adc_gpio_init(unsigned pin) { assert(pin == 26); }
void adc_set_temp_sensor_enabled(bool enabled) { assert(enabled); }
void adc_select_input(unsigned channel) { adc_input = channel; }
uint16_t adc_read(void)
{
    uint16_t raw = adc_input == 4 ? 876 : input_at((double)model_now);
    model_now += 2;
    return raw;
}
void adc_fifo_drain(void) {}
void adc_fifo_setup(bool enable, bool dreq, unsigned threshold, bool error, bool shift)
{
    (void)enable; (void)dreq; (void)threshold; (void)error;
    model_adc_shift = shift;
}
void adc_set_clkdiv(float divider)
{
    model_adc_divider = divider;
    adc_rate = divider ? 48000000.0 / (1 + floor((double)divider * 256) / 256) : 500000;
}
void adc_run(bool enabled)
{
    adc_running = enabled;
    if (enabled) {
        adc_started = model_now;
        adc_transferred = 0;
        for (unsigned i = 0; i < claimed; ++i) if (channels[i].active)
            channels[i].due = adc_started + (uint64_t)ceil(channels[i].count * 1e6 / adc_rate);
    }
}
int dma_claim_unused_channel(bool required) { (void)required; assert(claimed < 12); return (int)claimed++; }
dma_channel_config dma_channel_get_default_config(unsigned channel) { return (dma_channel_config){.chain = channel}; }
dma_channel_config dma_get_channel_config(unsigned channel) { return channels[channel].cfg; }
void channel_config_set_transfer_data_size(dma_channel_config *cfg, unsigned size) { cfg->size = size; }
void channel_config_set_read_increment(dma_channel_config *cfg, bool enabled) { cfg->read_increment = enabled; }
void channel_config_set_write_increment(dma_channel_config *cfg, bool enabled) { cfg->write_increment = enabled; }
void channel_config_set_dreq(dma_channel_config *cfg, unsigned request) { cfg->dreq = request; }
void channel_config_set_chain_to(dma_channel_config *cfg, unsigned channel) { cfg->chain = channel; }
void dma_channel_start(unsigned channel)
{
    channels[channel].active = true;
    channels[channel].due = adc_running ? adc_started + (uint64_t)ceil((adc_transferred + channels[channel].count) * 1e6 / adc_rate) : UINT64_MAX;
}
void dma_channel_configure(unsigned channel, const dma_channel_config *cfg, void *write,
                           const volatile void *read, unsigned count, bool trigger)
{
    assert(read == &adc_hw->fifo && cfg->dreq == DREQ_ADC && cfg->write_increment && !cfg->read_increment);
    channels[channel].cfg = *cfg;
    channels[channel].write = write;
    channels[channel].count = count;
    channels[channel].active = false;
    if (trigger) dma_channel_start(channel);
}
void dma_channel_set_irq0_enabled(unsigned c, bool enabled) { channels[c].irq0 = enabled; }
void dma_channel_set_irq1_enabled(unsigned c, bool enabled) { channels[c].irq1 = enabled; }
bool dma_channel_get_irq0_status(unsigned c) { return channels[c].pending0; }
void dma_channel_acknowledge_irq0(unsigned c) { channels[c].pending0 = false; }
void dma_channel_acknowledge_irq1(unsigned c) { channels[c].pending1 = false; }
void dma_channel_set_write_addr(unsigned c, void *write, bool trigger)
{
    channels[c].write = write;
    if (trigger) dma_channel_start(c);
}
void dma_channel_set_config(unsigned c, const dma_channel_config *cfg, bool trigger)
{
    channels[c].cfg = *cfg;
    if (trigger) dma_channel_start(c);
}
void dma_channel_abort(unsigned c)
{
    // Model worst-case E13: aborting a linked channel triggers its neighbour.
    if (channels[c].cfg.chain != c) {
        model_abort_violation = true;
        dma_channel_start(channels[c].cfg.chain);
    }
    channels[c].active = false;
}
unsigned model_active_dma(void)
{
    unsigned count = 0;
    for (unsigned i = 0; i < claimed; ++i) if (channels[i].active) ++count;
    return count;
}
void irq_set_exclusive_handler(unsigned irq, void (*handler)(void)) { irq_handlers[irq] = handler; }
void irq_set_enabled(unsigned irq, bool enabled) { irq_enabled[irq] = enabled; }
uint32_t save_and_disable_interrupts(void) { uint32_t saved = interrupts_enabled; interrupts_enabled = false; return saved; }
void restore_interrupts(uint32_t saved) { interrupts_enabled = saved != 0; }
unsigned pwm_gpio_to_slice_num(unsigned pin) { return pin / 2 % 8; }
void pwm_set_clkdiv(unsigned slice, float divider) { (void)slice; assert(divider == 125); }
void pwm_set_wrap(unsigned slice, uint16_t wrap) { (void)slice; tone_wrap = wrap; }
void pwm_set_enabled(unsigned slice, bool enabled) { (void)slice; assert(enabled); }
void pwm_set_gpio_level(unsigned pin, uint16_t level)
{
    assert(pin == 20 && tone_count < 512);
    tones[tone_count++] = (tone_t){model_now, level ? 1000000.0 / (tone_wrap + 1) : 0};
}
uint32_t clock_get_hz(unsigned clock) { (void)clock; return 125000000; }
bool watchdog_enable_caused_reboot(void) { return watchdog_reset; }
void watchdog_enable(uint32_t ms, bool pause_debug)
{
    (void)pause_debug;
    watchdog_period = (uint64_t)ms * 1000;
    watchdog_due = model_now + watchdog_period;
}
void watchdog_update(void) { if (watchdog_period) watchdog_due = model_now + watchdog_period; }
int stdio_put_string(const char *text, int length, bool newline, bool translate)
{
    assert(!newline && !translate);
    if (model_raw_sink) model_raw_sink(text, length);
    return length;
}
void model_advance(uint64_t target)
{
    for (;;) {
        uint64_t next = target + 1;
        int alarm = -1, dma = -1;
        bool reset = false;
        if (watchdog_period && watchdog_due <= target) { next = watchdog_due; reset = true; }
        for (int i = 0; i < 8; ++i) if (timers[i].active && timers[i].next < next) {
            next = timers[i].next; alarm = i; dma = -1; reset = false;
        }
        if (adc_running) for (unsigned i = 0; i < claimed; ++i)
            if (channels[i].active && channels[i].due < next) {
                next = channels[i].due; dma = (int)i; alarm = -1; reset = false;
            }
        if (next > target) break;
        if (model_now < next) model_now = next;
        if (reset) {
            ++model_reboots;
            watchdog_reset = true;
            model_reset();
            if (model_reset_callback) model_reset_callback();
        } else if (alarm >= 0) {
            model_timer_t *t = &timers[alarm];
            t->next += t->period;
            if (!t->callback(t->timer)) t->active = false;
        } else if (dma >= 0) {
            channel_t *c = &channels[dma];
            unsigned bytes = c->cfg.size == DMA_SIZE_16 ? 2u : 1u;
            assert(model_adc_shift == (bytes == 1));
            for (unsigned i = 0; i < c->count; ++i) {
                uint16_t raw = input_at((double)adc_started + (adc_transferred + i + 1) * 1e6 / adc_rate);
                c->write[i * bytes] = bytes == 1 ? (uint8_t)(raw >> 4) : (uint8_t)raw;
                if (bytes == 2) c->write[i * bytes + 1] = (uint8_t)(raw >> 8);
            }
            c->write += c->count * bytes;
            adc_transferred += c->count;
            c->active = false;
            if (c->cfg.chain != (unsigned)dma) dma_channel_start(c->cfg.chain);
            if (c->irq0) c->pending0 = true;
            if (c->irq1) c->pending1 = true;
            if (interrupts_enabled && c->irq0 && irq_enabled[0]) irq_handlers[0]();
            if (interrupts_enabled && c->irq1 && irq_enabled[1]) irq_handlers[1]();
        }
    }
    if (model_now < target) model_now = target;
}
