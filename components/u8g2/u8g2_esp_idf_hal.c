#include "u8g2_esp_idf_hal.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_rom_sys.h"
#include "esp_check.h"
#include "esp_log.h"


static const char *TAG = "u8g2_hal";

#define U8G2_I2C_TIMEOUT_MS 100
#define U8G2_TX_BUF_SIZE    256

static uint32_t s_last_i2c_err_ms;
static uint8_t s_tx_buf[U8G2_TX_BUF_SIZE];
static size_t s_tx_len;
static bool s_in_transfer;
static int s_tx_logs;

static void log_i2c_error(void)
{
    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    if (now - s_last_i2c_err_ms > 1000) {
        s_last_i2c_err_ms = now;
        ESP_LOGE(TAG, "OLED I2C 写失败，检查 SDA/SCL/地址");
    }
}

static bool flush_tx(i2c_master_dev_handle_t dev)
{
    if (s_tx_len == 0) return true;
    esp_err_t err = i2c_master_transmit(dev, s_tx_buf, s_tx_len, U8G2_I2C_TIMEOUT_MS);
    s_tx_len = 0;
    if (err != ESP_OK) {
        log_i2c_error();
        return false;
    }
    return true;
}

uint8_t u8x8_byte_esp_idf_i2c(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
{
    i2c_master_dev_handle_t dev = (i2c_master_dev_handle_t)u8x8->user_ptr;

    switch (msg) {
    case U8X8_MSG_BYTE_SEND:
        if (dev == NULL || arg_int == 0) {
            return 0;
        }
        if (!s_in_transfer) {
            /* 裸 SEND：没有 START/END 配对时立即发 */
            if (i2c_master_transmit(dev, (const uint8_t *)arg_ptr, arg_int,
                                    U8G2_I2C_TIMEOUT_MS) != ESP_OK) {
                log_i2c_error();
                return 0;
            }
            return 1;
        }
        if (s_tx_len + arg_int > sizeof(s_tx_buf)) {
            /* u8g2 单笔最多 25 字节，正常不会走到这里 */
            flush_tx(dev);
        }
        memcpy(s_tx_buf + s_tx_len, arg_ptr, arg_int);
        s_tx_len += arg_int;
        break;
    case U8X8_MSG_BYTE_START_TRANSFER:
        s_tx_len = 0;
        s_in_transfer = true;
        break;
    case U8X8_MSG_BYTE_END_TRANSFER:
        s_in_transfer = false;
        size_t n = s_tx_len;
        if (!flush_tx(dev)) {
            return 0;
        }
        if (s_tx_logs < 8) {
            ESP_LOGI(TAG, "OLED tx %u 字节", (unsigned)n);
            s_tx_logs++;
        }
        break;
    case U8X8_MSG_BYTE_INIT:
    case U8X8_MSG_BYTE_SET_DC:
        break;
    default:
        return 0;
    }
    return 1;
}

uint8_t u8x8_gpio_and_delay_esp_idf(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
{
    (void)u8x8;
    (void)arg_ptr;

    switch (msg) {
    case U8X8_MSG_DELAY_MILLI:
        vTaskDelay(pdMS_TO_TICKS(arg_int));
        return 1;
    case U8X8_MSG_DELAY_10MICRO:
        esp_rom_delay_us((uint32_t)arg_int * 10U);
        return 1;
    case U8X8_MSG_DELAY_100NANO:
        esp_rom_delay_us(1);
        return 1;
    case U8X8_MSG_DELAY_NANO:
    case U8X8_MSG_DELAY_I2C:
    case U8X8_MSG_GPIO_AND_DELAY_INIT:
        return 1;
    default:
        if (msg >= U8X8_MSG_GPIO(0) && msg <= U8X8_MSG_GPIO(31)) {
            return 1;
        }
        return 0;
    }
}

esp_err_t u8g2_esp_idf_i2c_init(u8g2_t *u8g2, i2c_master_bus_handle_t bus,
                                uint8_t addr7, const u8g2_cb_t *rotation,
                                uint32_t speed_hz)
{
    if (u8g2 == NULL || bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr7,
        .scl_speed_hz = speed_hz,
    };
    i2c_master_dev_handle_t dev = NULL;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &dev_cfg, &dev), TAG, "add device");

    u8g2_Setup_ssd1306_i2c_128x64_noname_f(u8g2, rotation,
                                           u8x8_byte_esp_idf_i2c,
                                           u8x8_gpio_and_delay_esp_idf);
    u8g2->u8x8.user_ptr = dev;
    u8g2_SetI2CAddress(u8g2, (uint16_t)(addr7 << 1));

    u8g2_InitDisplay(u8g2);
    u8g2_SetPowerSave(u8g2, 0);
    u8g2_ClearBuffer(u8g2);
    u8g2_SendBuffer(u8g2);
    return ESP_OK;
}


