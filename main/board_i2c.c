#include "board_i2c.h"
#include "board.h"
#include "esp_log.h"

static const char *TAG = "总线";
static i2c_master_bus_handle_t s_bus;

esp_err_t board_i2c_reset(void)
{
    if (!s_bus) return ESP_ERR_INVALID_STATE;
    esp_err_t err = i2c_master_bus_reset(s_bus);
    if (err == ESP_OK) ESP_LOGW(TAG, "I2C 总线已复位");
    else ESP_LOGW(TAG, "I2C 总线复位失败：%s", esp_err_to_name(err));
    return err;
}

esp_err_t board_i2c_init(i2c_master_bus_handle_t *out_bus)
{
    i2c_master_bus_config_t cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&cfg, out_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "总线初始化失败：%s", esp_err_to_name(err));
        return err;
    }
    s_bus = *out_bus;

    /* 只探测板上已知地址，避免开机全总线扫描拖慢启动 */
    static const uint8_t known[] = { OLED_ADDR, 0x3D, INA219_ADDR };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (i2c_master_probe(*out_bus, known[i], 50) == ESP_OK) {
            ESP_LOGI(TAG, "发现设备 0x%02X", known[i]);
        }
    }
    return ESP_OK;
}

