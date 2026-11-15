// Actual 331-uart C platform/API/tasks, deterministic virtual RC and UART wiring.
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "model.h"
#include "platform/platform.h"
#include "profiling/profiling.h"
#include "device/device.h"
#include "api/api.h"
#include "led-task/led-task.h"
#include "button-task/button-task.h"
#include "pi-task/pi-task.h"
#include "edge-task/edge-task.h"
#include "uart-task/uart-task.h"
#include "block-task/block-task.h"
#undef printf
#undef vprintf
#undef putchar
static const char *input;
static char output[4096];
static size_t output_length;
void device_get_info(device_info_t *info)
{
    *info = (device_info_t){.board="pico", .serial="0000000000000000", .manufacturer=0x927,
                           .part=2, .revision=2, .sdk_version="2.3.0"};
}
int getchar_timeout_us(uint32_t timeout) { (void)timeout; return input && *input ? (unsigned char)*input++ : -1; }
int host_putchar(int ch)
{
    if (ch == '\n') {
        output[output_length] = 0;
        if (output_length) fprintf(stdout, "%.6f\t%s\n", (double)uart_model_now / 1e6, output);
        output_length = 0;
    } else if (output_length + 1 < sizeof(output)) output[output_length++] = (char)ch;
    return ch;
}
int host_vprintf(const char *format, va_list args)
{
    char text[4096];
    int n = vsnprintf(text, sizeof(text), format, args);
    for (size_t i = 0; text[i]; ++i) host_putchar(text[i]);
    return n;
}
int host_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = host_vprintf(format, args);
    va_end(args);
    return n;
}
static void tick(void)
{
    profiling_start(0);
    profiling_start(1);
    const command_t *command = stdio_text_protocol_handle();
    if (command) api_handle(command);
    profiling_stop(1);
    profiling_start(2); led_task_handle(); profiling_stop(2);
    profiling_start(3); button_task_handle(); profiling_stop(3);
    profiling_start(4); pi_task_handle(); profiling_stop(4);
    profiling_start(5); edge_task_handle(); profiling_stop(5);
    profiling_start(6); uart_task_handle(); profiling_stop(6);
    profiling_start(7); block_task_handle(); profiling_stop(7);
    profiling_stop(0);
    uart_model_advance(uart_model_now + 8);
}
int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--scope")) uart_model_scope = true;
        else if (!strcmp(argv[i], "--wires") && i + 1 < argc) {
            ++i;
            uart_model_wires = !strcmp(argv[i], "loop") ? MODEL_LOOP_WIRE : !strcmp(argv[i], "none") ? MODEL_NO_WIRES : MODEL_CROSS_WIRES;
        } else if (!strcmp(argv[i], "--cap") && i + 1 < argc) uart_model_capacitance = strtod(argv[++i], NULL);
        else return 2;
    }
    uart_model_reset();
    platform_init();
    stdio_text_protocol_init();
    led_task_init();
    button_task_init(led_task_next_state);
    edge_task_init();
    uart_task_init();
    block_task_init();
    api_init();
    const char *names[] = {"loop", "command", "led", "button", "pi", "edge", "uart", "block"};
    for (unsigned i = 0; i < 8; ++i) profiling_stopwatch_init(i, names[i]);
    char record[2048], bytes[512];
    while (fgets(record, sizeof(record), stdin)) {
        char *hex;
        uint64_t target = strtoull(record, &hex, 10);
        while (uart_model_now < target) tick();
        size_t count = 0;
        while (*hex == ' ') ++hex;
        while (hex[0] && hex[0] != '\n' && hex[1] && count + 1 < sizeof(bytes)) {
            char pair[3] = {hex[0], hex[1], 0};
            bytes[count++] = (char)strtoul(pair, NULL, 16);
            hex += 2;
        }
        bytes[count] = 0;
        input = bytes;
        while (*input) tick();
    }
    return 0;
}
