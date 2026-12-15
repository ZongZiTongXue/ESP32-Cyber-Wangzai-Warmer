#include "ina219.h"

#include "esp_log.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "电流";
static i2c_master_dev_handle_t s_dev;

#define REG_CONFIG  0x00
#define REG_SHUNT   0x01
#define REG_BUS     0x02
#define REG_POWER   0x03
#define REG_CURRENT 0x04
#define REG_CAL     0x05

/* 32V, ±320mV, 12bit 8 次平均, 连续 */
#define INA219_CONFIG 0x3B37
/* Current_LSB = 100uA, R = 0.1ohm -> CAL = 4096 */
#define INA219_CAL    4096
#define SHUNT_OHM     0.1f

static esp_err_t write_reg(uint8_t reg, uint16_t value)
{
    uint8_t buf[3] = { reg, (uint8_t)(value >> 8), (uint8_t)(value & 0xFF) };
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 100);
}

static esp_err_t read_reg(uint8_t reg, uint16_t *value)
{
    uint8_t buf[2] = { 0 };
    esp_err_t err = i2c_master_transmit_receive(s_dev, &reg, 1, buf, sizeof(buf), 100);
    if (err == ESP_OK) {
        *value = ((uint16_t)buf[0] << 8) | buf[1];
    }
    return err;
}

esp_err_t ina219_init(i2c_master_bus_handle_t bus, uint8_t addr)
{
    if (!bus) return ESP_ERR_INVALID_ARG;
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 400000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_dev);
    if (err != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(2));
    ESP_RETURN_ON_ERROR(write_reg(REG_CONFIG, INA219_CONFIG), TAG, "config");
    ESP_RETURN_ON_ERROR(write_reg(REG_CAL, INA219_CAL), TAG, "cal");

    uint16_t cfg_val = 0;
    if (read_reg(REG_CONFIG, &cfg_val) == ESP_OK) {
        ESP_LOGI(TAG, "配置=0x%04X", cfg_val);
    }
    ESP_LOGI(TAG, "标定 CAL=%d, 分流=%.3fΩ", INA219_CAL, SHUNT_OHM);
    ina219_data_t first = { 0 };
    if (ina219_read(&first)) {
        ESP_LOGI(TAG, "初始 母线=%.3fV 分流=%.2fmV 电流=%.3fA",
                 first.bus_v, first.shunt_mv, first.current_a);
    }
    return ESP_OK;
}

esp_err_t ina219_rewrite_config(void)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    esp_err_t err = write_reg(REG_CONFIG, INA219_CONFIG);
    if (err == ESP_OK) err = write_reg(REG_CAL, INA219_CAL);
    return err;
}

bool ina219_read(ina219_data_t *out)
{
    if (!s_dev || !out) return false;
    uint16_t bus_raw = 0, cur_raw = 0, pwr_raw = 0, shunt_raw = 0;
    if (read_reg(REG_BUS, &bus_raw) != ESP_OK ||
        read_reg(REG_SHUNT, &shunt_raw) != ESP_OK ||
        read_reg(REG_CURRENT, &cur_raw) != ESP_OK ||
        read_reg(REG_POWER, &pwr_raw) != ESP_OK) {
        return false;
    }

    /* 芯片掉电复位后寄存器会全是 0，而且不会置 OVF。
       这种“有效但全零”的读数直接判为无效，让上层重写配置恢复。 */
    if (bus_raw == 0 && shunt_raw == 0 && cur_raw == 0 && pwr_raw == 0) {
        return false;
    }

    /* bit0 = overflow, bit1 = conversion ready */
    if (bus_raw & 0x0001) {
        return false;
    }

    float bus_v = (float)(bus_raw >> 3) * 0.004f;
    float current = (float)(int16_t)cur_raw * 0.0001f;
    float power = (float)pwr_raw * 0.002f;

    out->shunt_mv = (float)(int16_t)shunt_raw * 0.01f;
    out->bus_v = bus_v;
    out->current_a = current;
    out->power_w = power;
    /* 只补分流电阻压降，线损不补；反接时公式不成立 */
    out->battery_v = bus_v + current * SHUNT_OHM;
    return true;
}





