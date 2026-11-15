#include "api/api-commands.h"
#include "firmware.h"
#include "device/device.h"
#include "systime/systime.h"
#include "profiling/profiling.h"
#include "led-task/led-task.h"
#include "button-task/button-task.h"
#include "pi-task/pi-task.h"
#include "platform/platform.h"
#include "edge-task/edge-task.h"
#include "uart-task/uart-task.h"
#include "block-task/block-task.h"
#include <ctype.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <stdint.h>
static bool parse_u32(const char *text, uint32_t *value)
{
    if (!text || !*text) return false;
    for (const char *p=text; *p; ++p) if (*p<'0' || *p>'9') return false;
    errno=0;
    char *end;
    unsigned long result=strtoul(text,&end,10);
    if (errno==ERANGE || *end || result>UINT32_MAX) return false;
    *value=(uint32_t)result;
    return true;
}
static void cmd_info(const command_t *command)
{
    (void)command;
    device_info_t info;
    device_get_info(&info);
    printf("name: %s\nversion: %s\nproject: %s\nrepo: %s\n", FIRMWARE_NAME,FIRMWARE_VERSION,FIRMWARE_PROJECT,FIRMWARE_REPO);
    printf("board: %s\nserial: %s\n",info.board,info.serial);
    printf("chip: manufacturer 0x%03x, part 0x%04x, revision %u\n",(unsigned)info.manufacturer,(unsigned)info.part,(unsigned)info.revision);
    printf("pico-sdk: %s\n",info.sdk_version);
}
static void cmd_uptime(const command_t *command)
{
    (void)command;
    printf("uptime: %llu ms\n",(unsigned long long)systime_ms());
}
static void print_led(void)
{
    const char *states[]={"off","on","blink"};
    printf("led: %s, period %u ms\n",states[led_task_get_state()],(unsigned)led_task_get_period_ms());
}
static void cmd_led_enable(const command_t *command) { (void)command; led_task_set_state(LED_STATE_ON); print_led(); }
static void cmd_led_disable(const command_t *command) { (void)command; led_task_set_state(LED_STATE_OFF); print_led(); }
static void cmd_led_blink(const command_t *command) { (void)command; led_task_set_state(LED_STATE_BLINK); print_led(); }
static void cmd_led_period(const command_t *command)
{
    uint32_t value;
    if (command->argc!=1 || !parse_u32(command->argv[0],&value)) {
        printf("error: usage led_period <period_ms>\n"); return;
    }
    if (!value) { printf("error: period_ms must be greater than 0\n"); return; }
    led_task_set_period_ms(value); print_led();
}
static void cmd_button(const command_t *command)
{
    (void)command;
    printf("button: %s, presses %u\n",button_task_is_pressed()?"pressed":"released",(unsigned)button_task_get_press_count());
}
static void cmd_pi_start(const command_t *command)
{
    uint32_t terms=1000000;
    if (command->argc>1 || (command->argc==1 && !parse_u32(command->argv[0],&terms))) {
        printf("error: usage pi_start [<terms>]\n"); return;
    }
    if (!terms) { printf("error: terms must be greater than 0\n"); return; }
    if (!pi_task_start(terms)) { printf("error: pi is busy\n"); return; }
    printf("pi: started, %u terms\n",(unsigned)terms);
}
static void cmd_pi(const command_t *command)
{
    (void)command;
    pi_result_t result=pi_task_get_result();
    switch (result.state) {
    case PI_NOT_STARTED: printf("pi: not started\n"); break;
    case PI_RUNNING: printf("pi: running\n"); break;
    case PI_READY: printf("pi: %.9f in %llu ms\n",result.value,(unsigned long long)result.elapsed_ms); break;
    }
}
static void cmd_profiling(const command_t *command)
{
    (void)command;
#if PROFILING_ENABLED
    for (unsigned i=0; i<PROFILING_STOPWATCH_COUNT; ++i) {
        profiling_result_t result;
        if (profiling_get(i,&result))
            printf("%-10s count %llu mean %.2f us max %llu us\n",result.name,
                (unsigned long long)result.count,result.mean_us,(unsigned long long)result.max_us);
    }
#else
    printf("profiling is disabled in this build\n");
#endif
}
static void cmd_profiling_reset(const command_t *command)
{
    (void)command; profiling_reset(); printf("profiling reset\n");
}
#define TEXT_MAX 32
#define BLOCK_SIZE 64
#define SCOPE_SAMPLES PLATFORM_BLOCK_MAX
#define SCOPE_BAUD_MIN 9600
#define SCOPE_TEXT_MAX 4
static const char text_line[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
static bool block_irq_mode, scope_active, scope_block_ready, scope_uart_ready;
static uint32_t scope_baud, scope_errors;
static uint8_t scope_received[SCOPE_TEXT_MAX];
static size_t scope_received_size;
static const uint16_t *scope_samples;
static uint32_t scope_count;
void api_init(void) { scope_active = scope_block_ready = scope_uart_ready = false; block_irq_mode = false; }
static bool uart_available(void)
{
    if (uart_task_busy() || scope_active) { printf("error: uart is busy\n"); return false; }
    return true;
}
static void print_bytes(const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; ++i) putchar(isprint((unsigned char)data[i]) ? data[i] : '.');
}
static void print_errors(uint32_t errors)
{
    printf("err:");
    if (!errors) printf(" none");
    if (errors & PLATFORM_UART_FE) printf(" FE");
    if (errors & PLATFORM_UART_PE) printf(" PE");
    if (errors & PLATFORM_UART_BE) printf(" BE");
    if (errors & PLATFORM_UART_OE) printf(" OE");
    printf("\n");
}
static void print_edge(platform_line_mode_t mode, bool ok, uint32_t rise, uint32_t fall)
{
    const char *name = mode == PLATFORM_LINE_PUSH_PULL ? "pp" : "od";
    if (!ok) printf("edge %s: timeout\n", name);
    else printf("edge %s: rise %.1f ms, fall %.1f ms\n", name, rise / 1000.0, fall / 1000.0);
}
static void cmd_edge(const command_t *command)
{
    if (command->argc != 1 || (strcmp(command->argv[0], "pp") && strcmp(command->argv[0], "od"))) {
        printf("error: usage edge pp|od\n"); return;
    }
    platform_line_mode_t mode = !strcmp(command->argv[0], "pp") ? PLATFORM_LINE_PUSH_PULL : PLATFORM_LINE_OPEN_DRAIN;
    if (scope_active || !edge_task_start(mode, print_edge)) printf("error: edge is busy\n");
}
static void cmd_loop(const command_t *command)
{
    if (command->argc != 1 || (strcmp(command->argv[0], "internal") && strcmp(command->argv[0], "pins"))) {
        printf("error: usage loop internal|pins\n"); return;
    }
    if (!uart_available()) return;
    platform_uart_loop_set(!strcmp(command->argv[0], "internal"));
    printf("loop: %s\n", command->argv[0]);
}
static bool text_argument(const command_t *command, const char *name)
{
    if (command->argc != 1) { printf("error: usage %s <text>\n", name); return false; }
    if (strlen(command->argv[0]) > TEXT_MAX) { printf("error: text longer than 32\n"); return false; }
    return uart_available();
}
static void print_echo(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("rx: "); print_bytes(data, size); printf(" "); print_errors(errors);
}
static void cmd_echo(const command_t *command)
{
    if (text_argument(command, "echo"))
        uart_task_start(PLATFORM_UART0, PLATFORM_UART0, (const uint8_t *)command->argv[0], strlen(command->argv[0]), print_echo);
}
static void print_link_back(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("1->0: "); print_bytes(data, size); printf(" "); print_errors(errors);
}
static void print_link_forth(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("0->1: "); print_bytes(data, size); printf(" "); print_errors(errors);
    uart_task_start(PLATFORM_UART1, PLATFORM_UART0, data, size, print_link_back);
}
static void cmd_link(const command_t *command)
{
    if (text_argument(command, "link"))
        uart_task_start(PLATFORM_UART0, PLATFORM_UART1, (const uint8_t *)command->argv[0], strlen(command->argv[0]), print_link_forth);
}
static bool parse_i32(const char *text, int32_t *value)
{
    if (!text || !*text) return false;
    const char *digits = text;
    if (*digits == '-' || *digits == '+') ++digits;
    if (!*digits) return false;
    for (const char *p = digits; *p; ++p) if (*p < '0' || *p > '9') return false;
    errno = 0;
    char *end;
    long result = strtol(text, &end, 10);
    if (errno == ERANGE || *end || result < INT32_MIN || result > INT32_MAX) return false;
    *value = (int32_t)result;
    return true;
}
static void cmd_baud_shift(const command_t *command)
{
    int32_t percent;
    if (command->argc != 1 || !parse_i32(command->argv[0], &percent)) { printf("error: usage baud_shift <percent>\n"); return; }
    if (percent < -50 || percent > 50) { printf("error: percent must be -50..50\n"); return; }
    if (!uart_available()) return;
    uint32_t baud = PLATFORM_UART_BAUD * (uint32_t)(100 + percent) / 100;
    printf("baud_shift: uart1 %u baud\n", (unsigned)platform_uart_baud_set(PLATFORM_UART1, baud));
}
static void print_text(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("text: %u chars ", (unsigned)size); print_bytes(data, size); printf(" "); print_errors(errors);
}
static void cmd_text(const command_t *command)
{
    if (command->argc) { printf("error: usage text\n"); return; }
    if (uart_available()) uart_task_start(PLATFORM_UART1, PLATFORM_UART0, (const uint8_t *)text_line, sizeof(text_line) - 1, print_text);
}
static bool parity_value(const char *word, platform_parity_t *parity)
{
    if (!strcmp(word, "none")) *parity = PLATFORM_PARITY_NONE;
    else if (!strcmp(word, "even")) *parity = PLATFORM_PARITY_EVEN;
    else if (!strcmp(word, "odd")) *parity = PLATFORM_PARITY_ODD;
    else return false;
    return true;
}
static void cmd_parity(const command_t *command)
{
    platform_parity_t rx, tx;
    if (command->argc != 2 || !parity_value(command->argv[0], &rx) || !parity_value(command->argv[1], &tx)) {
        printf("error: usage parity none|even|odd none|even|odd\n"); return;
    }
    if (!uart_available()) return;
    platform_uart_parity_set(PLATFORM_UART0, rx);
    platform_uart_parity_set(PLATFORM_UART1, tx);
    printf("parity: uart0 %s, uart1 %s\n", command->argv[0], command->argv[1]);
}
static void print_block(const uint8_t *data, size_t size, uint32_t errors)
{
    platform_uart_rx_irq_set(false);
    bool match = size > 0 && size <= BLOCK_SIZE;
    for (size_t i = 0; match && i < size; ++i) if (data[i] != i) match = false;
    printf("block %s: %u/64 %s, ", block_irq_mode ? "irq" : "poll", (unsigned)size, match ? "match" : "mismatch");
    print_errors(errors);
}
static void cmd_block(const command_t *command)
{
    if (command->argc != 1 || (strcmp(command->argv[0], "irq") && strcmp(command->argv[0], "poll"))) {
        printf("error: usage block irq|poll\n"); return;
    }
    if (!uart_available()) return;
    uint8_t data[BLOCK_SIZE];
    for (unsigned i = 0; i < BLOCK_SIZE; ++i) data[i] = (uint8_t)i;
    block_irq_mode = !strcmp(command->argv[0], "irq");
    platform_uart_rx_irq_set(block_irq_mode);
    if (!uart_task_start(PLATFORM_UART1, PLATFORM_UART0, data, sizeof(data), print_block)) {
        platform_uart_rx_irq_set(false); printf("error: uart is busy\n");
    }
}
static void finish_scope(void)
{
    if (!scope_active || !scope_block_ready || !scope_uart_ready) return;
    platform_uart_baud_set(PLATFORM_UART0, PLATFORM_UART_BAUD);
    platform_uart_baud_set(PLATFORM_UART1, PLATFORM_UART_BAUD);
    scope_active = false;
    printf("scope: %u samples, %u Hz, %u baud, uart1 ", (unsigned)scope_count,
           PLATFORM_SAMPLE_RATE_HZ, (unsigned)scope_baud);
    print_bytes(scope_received, scope_received_size); printf(" "); print_errors(scope_errors);
    for (uint32_t i = 0; i < scope_count; ++i) {
        printf("%s%u", i % 16 ? " " : "", (unsigned)scope_samples[i]);
        if (i % 16 == 15 || i + 1 == scope_count) printf("\n");
    }
    printf("scope: end\n");
}
static void print_scope(const uint16_t *samples, uint32_t count, uint32_t time_us)
{
    (void)time_us;
    scope_samples = samples;
    scope_count = count;
    scope_block_ready = true;
    finish_scope();
}
static void print_scope_rx(const uint8_t *data, size_t size, uint32_t errors)
{
    scope_received_size = size < SCOPE_TEXT_MAX ? size : SCOPE_TEXT_MAX;
    memcpy(scope_received, data, scope_received_size);
    scope_errors = errors;
    scope_uart_ready = true;
    finish_scope();
}
static void cmd_scope(const command_t *command)
{
    uint32_t baud;
    if (command->argc != 2 || !parse_u32(command->argv[0], &baud) || baud < SCOPE_BAUD_MIN ||
        baud > PLATFORM_UART_BAUD || !strlen(command->argv[1]) || strlen(command->argv[1]) > SCOPE_TEXT_MAX) {
        printf("error: usage scope <baud> <text>\n"); return;
    }
    if (!uart_available()) return;
    if (edge_task_busy() || platform_adc_busy()) { printf("error: adc busy\n"); return; }
    platform_uart_baud_set(PLATFORM_UART0, baud);
    platform_uart_baud_set(PLATFORM_UART1, baud);
    if (!block_task_start(SCOPE_SAMPLES, print_scope)) {
        platform_uart_baud_set(PLATFORM_UART0, PLATFORM_UART_BAUD);
        platform_uart_baud_set(PLATFORM_UART1, PLATFORM_UART_BAUD);
        printf("error: adc busy\n"); return;
    }
    scope_active = true;
    scope_baud = baud;
    scope_block_ready = scope_uart_ready = false;
    scope_received_size = 0;
    scope_errors = 0;
    uart_task_start(PLATFORM_UART0, PLATFORM_UART1, (const uint8_t *)command->argv[1], strlen(command->argv[1]), print_scope_rx);
}
const api_command_t api_commands[]={
    {"info","device passport",cmd_info}, {"uptime","time since reset",cmd_uptime},
    {"led_enable","turn LED on",cmd_led_enable}, {"led_disable","turn LED off",cmd_led_disable},
    {"led_blink","blink LED",cmd_led_blink}, {"led_period","set period in ms",cmd_led_period},
    {"button","button state and presses",cmd_button}, {"pi_start","start calculation [terms]",cmd_pi_start},
    {"pi","calculation result",cmd_pi}, {"profiling","stopwatch results",cmd_profiling},
    {"profiling_reset","reset stopwatches",cmd_profiling_reset},
    {"edge", "RC rise/fall: edge pp|od", cmd_edge},
    {"loop", "UART0 loop: loop internal|pins", cmd_loop},
    {"echo", "UART0 echo <text>", cmd_echo},
    {"link", "UART0 to UART1 and back: link <text>", cmd_link},
    {"baud_shift", "UART1 baud shift <percent>", cmd_baud_shift},
    {"text", "32 bytes UART1 to UART0", cmd_text},
    {"parity", "UART0/1 parity <none|even|odd> <none|even|odd>", cmd_parity},
    {"block", "64 bytes: block irq|poll", cmd_block},
    {"scope", "ADC waveform: scope <baud> <text>", cmd_scope},
};
const size_t api_command_count=sizeof(api_commands)/sizeof(api_commands[0]);
