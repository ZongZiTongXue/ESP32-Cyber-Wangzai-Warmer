#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "driver/gpio.h"

#include "board.h"
#include "app_state.h"
#include "config.h"
#include "board_i2c.h"
#include "ina219.h"
#include "ds18b20.h"
#include "heater.h"
#include "buttons.h"
#include "ui.h"
#include "wifi_mgr.h"
#include "weather.h"
#include "web_server.h"
#include "cloud.h"
#include "sensor.h"
#include "control.h"
#include "log_capture.h"
#include "power.h"
#include "power_policy.h"
#include "flashlight.h"
#include "fault_log.h"
#include "reset_log.h"

static const char *TAG = "主控";

/* 保留在固件镜像中，OTA 上传时用它与当前板型比较，防止不同板型固件互刷。 */
__attribute__((used)) const char g_board_ota_tag[] = BOARD_OTA_TAG;

void app_main(void)
{
    /* 电源控制脚先拉高，避免自锁模块被误触发 */
    power_init();
    /* 上电先把照明脚拉低，避免引脚悬空时灯珠闪一下 */
    gpio_set_direction(PIN_FLASHLIGHT, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_FLASHLIGHT, 0);
    log_capture_init();
    esp_reset_reason_t rr = esp_reset_reason();
    ESP_LOGI(TAG, "复位原因=%s(%d)", reset_log_reason_name((uint8_t)rr), (int)rr);
    if (rr == ESP_RST_BROWNOUT) {
        ESP_LOGW(TAG, "上次是欠压复位：重点查供电、5V/3.3V 稳压、电池保护和 WiFi 启动电流");
    } else if (rr == ESP_RST_PANIC) {
        ESP_LOGW(TAG, "上次是程序异常复位，请把完整 panic 日志发出来");
    }
    setenv("TZ", "CST-8", 1);
    tzset();
    esp_log_level_set("wifi", ESP_LOG_WARN);
    esp_log_level_set("wifi_init", ESP_LOG_WARN);
    esp_log_level_set("net80211", ESP_LOG_WARN);
    esp_log_level_set("pp", ESP_LOG_WARN);

    /* 安全第一：先把加热脚拉低 */
    esp_err_t heat_err = heater_init();
    if (heat_err != ESP_OK) {
        ESP_LOGE(TAG, "加热 PWM 初始化失败：%s（禁止加热）", esp_err_to_name(heat_err));
    } else {
        ESP_LOGI(TAG, "阶段：加热已关闭");
    }

    config_init();
    weather_init();
    reset_log_init();
    fault_log_init();
    flashlight_init();
    app_state_init();
    const esp_app_desc_t *desc = esp_app_get_description();
    ESP_LOGI(TAG, "固件 %s，构建 %s %s", desc->version, __DATE__, __TIME__);
    ESP_LOGI(TAG, "阶段：配置已加载（名称=%s，设定=%.1f）", config_get()->device_name,
             config_get()->setpoint_c);

    i2c_master_bus_handle_t bus = NULL;
    esp_err_t i2c_err = board_i2c_init(&bus);
    if (i2c_err != ESP_OK) {
        ESP_LOGE(TAG, "I2C 初始化失败：%s（传感器与屏幕不可用）", esp_err_to_name(i2c_err));
        bus = NULL;
    } else {
        ESP_LOGI(TAG, "阶段：I2C 就绪");
    }

    esp_err_t ds_err = ds18b20_init(PIN_DS18B20);
    ESP_LOGI(TAG, "阶段：主 DS18B20 %s，ROM %s", esp_err_to_name(ds_err),
             ds18b20_present() ? "校验通过" : "无响应/接线异常");
#if CONFIG_WANGZAI_BATT_TEMP
    esp_err_t bt_err = ds18b20_config_gpio(PIN_BATT_TEMP);
    ESP_LOGI(TAG, "阶段：电池 DS18B20 GPIO%d %s，ROM %s", PIN_BATT_TEMP,
             esp_err_to_name(bt_err),
             ds18b20_present_gpio(PIN_BATT_TEMP) ? "校验通过" : "无响应/接线异常");
#endif

    esp_err_t ina_err = bus ? ina219_init(bus, INA219_ADDR) : ESP_ERR_INVALID_STATE;
    ESP_LOGI(TAG, "阶段：INA219 %s", esp_err_to_name(ina_err));

    ui_init(bus);
    ESP_LOGI(TAG, "阶段：屏幕就绪");

    /* 动画和传感器初始化并行，按真实时间计时，避免逐帧叠加 I2C 延迟。 */
    int64_t boot_us = esp_timer_get_time();
    bool display_ok = ui_boot_frame(0);
    sensor_start();

    gpio_config_t k1_cfg = {
        .pin_bit_mask = (1ULL << PIN_KEY1) | (1ULL << PIN_KEY2),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&k1_cfg);

    bool k1_long = false;
    bool skip_heat = !display_ok || rr != ESP_RST_POWERON || heat_err != ESP_OK;
    int64_t k1_since = 0;
    uint32_t next_frame = 50;
    while (true) {
        /* 首次有效采样已欠压时，不进入按键、联网和加热流程。 */
        app_state_t *st = app_state_get();
        if (must_power_off(st->ina_ok, st->bus_v, config_get())) {
            st->battery_shutdown = true;
            ESP_LOGW(TAG, "开机低压 %.3fV，直接关机", st->bus_v);
            power_off();
            return;
        }
        int64_t now = esp_timer_get_time();
        uint32_t elapsed = (uint32_t)((now - boot_us) / 1000);
        if (gpio_get_level(PIN_KEY1) == 0) {
            if (!k1_since) k1_since = now;
            if (now - k1_since >= 650000) k1_long = true;
            skip_heat = true;
        } else {
            k1_since = 0;
        }
        if (!gpio_get_level(PIN_KEY2) || overvoltage_latched(false, st->ina_ok, st->bus_v, config_get()))
            skip_heat = true;
        if (elapsed >= UI_BOOT_MS) break;
        if (display_ok && elapsed >= next_frame) {
            ui_boot_frame(elapsed);
            next_frame = elapsed + 50;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGI(TAG, "阶段：加载完成，K1 %s", k1_long ? "长按" : "未长按");

    ESP_LOGI(TAG, "阶段：初始化按键");
    buttons_init();

    /* 控温和屏幕优先于网络，恢复供电可能与按电源键产生相同的上电原因。 */
    control_start(config_get()->auto_heat && !skip_heat);
    if (app_state_get()->battery_shutdown) return;
    ui_task_start();
    ESP_LOGI(TAG, "阶段：屏幕循环已启动");

    /* 低电开机时连网络任务都不启动。恢复后按原配网记录启动，不补执行旧的长按。 */
    while (app_state_get()->network_paused) {
        k1_long = false;
        if (app_state_get()->battery_shutdown) return;
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ESP_LOGI(TAG, "阶段：初始化网页");
    web_server_init();
    ESP_LOGI(TAG, "阶段：初始化云端");
    cloud_init();
    ESP_LOGI(TAG, "阶段：初始化 WiFi");
    wifi_mgr_init();
    ESP_LOGI(TAG, "阶段：网络就绪");

    if (k1_long && !app_state_get()->network_paused) {
        ESP_LOGW(TAG, "K1 长按：强制进入网页后台");
        wifi_mgr_force_ap();
    }


    ESP_LOGI(TAG, "启动完成：内存=%lu，最低=%lu",
             (unsigned long)esp_get_free_heap_size(),
             (unsigned long)esp_get_minimum_free_heap_size());
}

