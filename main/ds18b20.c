#include "ds18b20.h"

#include <stdio.h>
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static int s_gpio = -1;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_last_warn_ms;

static void warn_rate(const char *msg)
{
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - s_last_warn_ms > 10000) {
        s_last_warn_ms = now;
        ESP_LOGW("温度", "%s", msg);
    }
}

static inline void ow_low(int gpio) { gpio_set_level(gpio, 0); }
static inline void ow_high(int gpio) { gpio_set_level(gpio, 1); }

static bool ow_reset(int gpio)
{
    ow_low(gpio);
    esp_rom_delay_us(480);
    portENTER_CRITICAL(&s_mux);
    ow_high(gpio);
    esp_rom_delay_us(70);
    bool presence = (gpio_get_level(gpio) == 0);
    portEXIT_CRITICAL(&s_mux);
    esp_rom_delay_us(410);
    return presence;
}

static void ow_write_bit(int gpio, int bit)
{
    portENTER_CRITICAL(&s_mux);
    ow_low(gpio);
    if (bit) {
        esp_rom_delay_us(2);
        ow_high(gpio);
        esp_rom_delay_us(60);
    } else {
        esp_rom_delay_us(60);
        ow_high(gpio);
        esp_rom_delay_us(2);
    }
    portEXIT_CRITICAL(&s_mux);
}

static int ow_read_bit(int gpio)
{
    portENTER_CRITICAL(&s_mux);
    ow_low(gpio);
    esp_rom_delay_us(2);
    ow_high(gpio);
    esp_rom_delay_us(10);
    int bit = gpio_get_level(gpio);
    esp_rom_delay_us(50);
    portEXIT_CRITICAL(&s_mux);
    return bit;
}

static void ow_write_byte(int gpio, uint8_t value)
{
    for (int i = 0; i < 8; i++) {
        ow_write_bit(gpio, (value >> i) & 1);
    }
}

static uint8_t ow_read_byte(int gpio)
{
    uint8_t value = 0;
    for (int i = 0; i < 8; i++) {
        value |= (uint8_t)(ow_read_bit(gpio) << i);
    }
    return value;
}

static uint8_t crc8(const uint8_t *data, int len)
{
    uint8_t crc = 0;
    for (int i = 0; i < len; i++) {
        uint8_t b = data[i];
        for (int j = 0; j < 8; j++) {
            uint8_t mix = (crc ^ b) & 0x01;
            crc >>= 1;
            if (mix) crc ^= 0x8C;
            b >>= 1;
        }
    }
    return crc;
}

esp_err_t ds18b20_config_gpio(int gpio_num)
{
    if (gpio_num < 0) return ESP_ERR_INVALID_ARG;
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << gpio_num,
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&cfg);
    if (err == ESP_OK) {
        gpio_set_pull_mode(gpio_num, GPIO_PULLUP_ONLY);
        ow_high(gpio_num);
        ESP_LOGI("温度", "GPIO%d 开漏 + 内部上拉，外部 4.7k 仍需接 3V3", gpio_num);
    }
    return err;
}

esp_err_t ds18b20_init(int gpio_num)
{
    esp_err_t err = ds18b20_config_gpio(gpio_num);
    if (err == ESP_OK) s_gpio = gpio_num;
    return err;
}

esp_err_t ds18b20_set_resolution_gpio(int gpio_num, int level)
{
    if (gpio_num < 0) return ESP_ERR_INVALID_ARG;
    if (level < 1) level = 1;
    if (level > 10) level = 10;
    uint8_t bits = level <= 2 ? 9 : (level <= 4 ? 10 : (level <= 7 ? 11 : 12));
    uint8_t cfg = (uint8_t)(0x1F | ((bits - 9) << 5));
    if (!ow_reset(gpio_num)) return ESP_FAIL;
    ow_write_byte(gpio_num, 0xCC);
    ow_write_byte(gpio_num, 0x4E);
    ow_write_byte(gpio_num, 0x4B);
    ow_write_byte(gpio_num, 0x46);
    ow_write_byte(gpio_num, cfg);
    return ESP_OK;
}

bool ds18b20_start_conversion_gpio(int gpio_num)
{
    if (gpio_num < 0) return false;
    if (!ow_reset(gpio_num)) {
        warn_rate("复位无响应（启动转换）");
        return false;
    }
    ow_write_byte(gpio_num, 0xCC);
    ow_write_byte(gpio_num, 0x44);
    return true;
}

bool ds18b20_read_temp_gpio(int gpio_num, float *temp_c)
{
    if (gpio_num < 0 || temp_c == NULL) return false;
    if (!ow_reset(gpio_num)) {
        warn_rate("复位无响应（读取）");
        return false;
    }
    ow_write_byte(gpio_num, 0xCC);
    ow_write_byte(gpio_num, 0xBE);

    uint8_t data[9];
    for (int i = 0; i < 9; i++) {
        data[i] = ow_read_byte(gpio_num);
    }
    if (crc8(data, 8) != data[8]) {
        char msg[96];
        snprintf(msg, sizeof(msg), "CRC 校验失败：%02X %02X %02X %02X %02X %02X %02X %02X CRC=%02X",
                 data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7], data[8]);
        warn_rate(msg);
        return false;
    }
    int16_t raw = (int16_t)((data[1] << 8) | data[0]);
    if (raw == 0x0550) {
        warn_rate("转换未完成（85℃ 默认值）");
        return false;
    }
    *temp_c = (float)raw * 0.0625f;
    return true;
}

bool ds18b20_present_gpio(int gpio_num)
{
    if (gpio_num < 0) return false;
    if (!ow_reset(gpio_num)) return false;
    ow_write_byte(gpio_num, 0x33);   /* READ ROM */
    uint8_t rom[8];
    for (int i = 0; i < 8; i++) {
        rom[i] = ow_read_byte(gpio_num);
    }
    if (crc8(rom, 7) != rom[7]) return false;
    /* DS18B20 家族码固定 0x28；悬空总线凑不出这个组合 */
    return rom[0] == 0x28;
}

bool ds18b20_present(void)
{
    return ds18b20_present_gpio(s_gpio);
}

bool ds18b20_start_conversion(void)
{
    return ds18b20_start_conversion_gpio(s_gpio);
}

bool ds18b20_read_temp(float *temp_c)
{
    return ds18b20_read_temp_gpio(s_gpio, temp_c);
}
