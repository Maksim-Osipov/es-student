// Runs the actual recorder platform, protocol, API and tasks on the SDK model.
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
#include "telemetry-task/telemetry-task.h"
#include "block-task/block-task.h"
#include "stream-task/stream-task.h"
#undef printf
#undef putchar
#undef vprintf
static const char *input;
static char output[4096];
static size_t output_length;
static FILE *raw_file;
void device_get_info(device_info_t *info)
{
    *info = (device_info_t){.board="pico", .serial="0000000000000000", .manufacturer=0x927,
                           .part=2, .revision=2, .sdk_version="2.3.0"};
}
int getchar_timeout_us(uint32_t timeout)
{
    (void)timeout;
    return input && *input ? (unsigned char)*input++ : -1;
}
int host_putchar(int ch)
{
    if (ch == '\n') {
        output[output_length] = 0;
        if (output_length) fprintf(stdout, "%.6f\t%s\n", (double)model_now / 1e6, output);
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
static void write_raw(const char *data, int bytes)
{
    if (raw_file && fwrite(data, 1, (size_t)bytes, raw_file) != (size_t)bytes) exit(2);
}
static void boot(void)
{
    input = NULL;
    output_length = 0;
    platform_init();
    stdio_text_protocol_init();
    api_init();
    led_task_init();
    button_task_init(led_task_next_state);
    telemetry_task_init(api_print_telemetry);
    block_task_init();
    stream_task_init(api_send_frame);
    const char *names[] = {"loop", "command", "led", "button", "pi", "telemetry", "block", "stream"};
    for (unsigned i = 0; i < 8; ++i) profiling_stopwatch_init(i, names[i]);
}
static void tick(void)
{
    if (!api_hang_requested()) {
        profiling_start(0);
        profiling_start(1);
        const command_t *command = stdio_text_protocol_handle();
        if (command) api_handle(command);
        profiling_stop(1);
        if (!api_hang_requested()) {
            profiling_start(2); led_task_handle(); profiling_stop(2);
            profiling_start(3); button_task_handle(); profiling_stop(3);
            profiling_start(4); pi_task_handle(); profiling_stop(4);
            profiling_start(5); telemetry_task_handle(); profiling_stop(5);
            profiling_start(6); block_task_handle(); profiling_stop(6);
            profiling_start(7); stream_task_handle(); profiling_stop(7);
            platform_watchdog_feed();
        }
        profiling_stop(0);
    }
    model_advance(model_now + 10);
}
int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--mic") == 0) model_microphone = true;
        else if (strcmp(argv[i], "--raw") == 0 && i + 1 < argc) {
            raw_file = fopen(argv[++i], "wb");
            if (!raw_file) return 2;
        } else return 2;
    }
    model_reset();
    model_reset_callback = boot;
    model_raw_sink = write_raw;
    boot();
    char record[4096], bytes[512];
    while (fgets(record, sizeof(record), stdin)) {
        char *hex;
        uint64_t target = strtoull(record, &hex, 10);
        while (model_now < target) tick();
        size_t count = 0;
        while (*hex == ' ') ++hex;
        while (hex[0] && hex[0] != '\n' && hex[1] && count + 1 < sizeof(bytes)) {
            char pair[3] = {hex[0], hex[1], 0};
            bytes[count++] = (char)strtoul(pair, NULL, 16);
            hex += 2;
        }
        bytes[count] = 0;
        input = bytes;
        while (input && *input && !api_hang_requested()) tick();
    }
    if (raw_file) fclose(raw_file);
    return 0;
}
