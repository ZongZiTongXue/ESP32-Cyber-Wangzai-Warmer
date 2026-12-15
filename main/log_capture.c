#include "log_capture.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"

#define LOG_LINES 120
#define LOG_LEN   160

static char s_lines[LOG_LINES][LOG_LEN];
static int s_head;
static int s_count;
static bool s_uart_ready;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static int capture_vprintf(const char *fmt, va_list args)
{
    char buf[LOG_LEN];
    va_list copy;
    va_copy(copy, args);
    vsnprintf(buf, sizeof(buf), fmt, args);

    size_t n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) {
        buf[--n] = '\0';
    }

    portENTER_CRITICAL(&s_mux);
    strlcpy(s_lines[s_head], buf, LOG_LEN);
    s_head = (s_head + 1) % LOG_LINES;
    if (s_count < LOG_LINES) {
        s_count++;
    }
    portEXIT_CRITICAL(&s_mux);

    int ret = vprintf(fmt, copy);
    va_end(copy);

    /* 同时镜像到 UART0（GPIO43/44 on S3，GPIO21/20 on C3） */
    if (s_uart_ready) {
        uart_write_bytes(UART_NUM_0, buf, strlen(buf));
        uart_write_bytes(UART_NUM_0, "\r\n", 2);
    }
    return ret;
}

void log_capture_init(void)
{
#if (CONFIG_ESP_CONSOLE_UART_NUM < 0)
    /* 主控制台在 USB 时，把同样的日志同时送到 UART0 */
    uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0);
    if (err == ESP_OK) {
        err = uart_param_config(UART_NUM_0, &cfg);
    }
    if (err == ESP_OK) {
#if CONFIG_IDF_TARGET_ESP32S3
        err = uart_set_pin(UART_NUM_0, 43, 44, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
#else
        err = uart_set_pin(UART_NUM_0, 21, 20, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
#endif
    }
    s_uart_ready = (err == ESP_OK);
#endif
    esp_log_set_vprintf(capture_vprintf);
#if (CONFIG_ESP_CONSOLE_UART_NUM < 0)
    ESP_LOGI("日志", "UART0 镜像%s，115200", s_uart_ready ? "已开启" : "开启失败");
#endif
}

size_t log_capture_read(char *out, size_t len)
{
    if (!out || len == 0) return 0;
    out[0] = '\0';
    size_t used = 0;

    portENTER_CRITICAL(&s_mux);
    int start = (s_head - s_count + LOG_LINES) % LOG_LINES;
    for (int i = 0; i < s_count; i++) {
        const char *line = s_lines[(start + i) % LOG_LINES];
        size_t n = strlen(line);
        if (used + n + 2 >= len) break;
        memcpy(out + used, line, n);
        used += n;
        out[used++] = '\n';
    }
    portEXIT_CRITICAL(&s_mux);
    out[used] = '\0';
    return used;
}
