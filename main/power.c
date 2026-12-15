#include "power.h"

#include "board.h"
#include "heater.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/*
 * 自锁电源模块：低电平脉冲翻转一次。
 * 默认必须保持高电平；芯片没上电时靠外部 10k 上拉保持高，
 * 否则模块会被误触发。
 */

void power_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << PIN_POWER,
        .mode = GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    gpio_set_level(PIN_POWER, 1);
    ESP_LOGI("电源", "GPIO%d 默认高电平，等待关机脉冲", PIN_POWER);
}

static void power_pulse(void)
{
    gpio_set_level(PIN_POWER, 0);
    vTaskDelay(pdMS_TO_TICKS(300));
    gpio_set_level(PIN_POWER, 1);
}

void power_off(void)
{
    heater_off();

    ESP_LOGW("电源", "第 1 次拉低 GPIO%d 300ms，关闭总电源", PIN_POWER);
    power_pulse();

    vTaskDelay(pdMS_TO_TICKS(3000));
    ESP_LOGW("电源", "3 秒后仍在运行，第 2 次拉低 GPIO%d", PIN_POWER);
    power_pulse();

    vTaskDelay(pdMS_TO_TICKS(3000));
    ESP_LOGW("电源", "两次脉冲仍未断电，进入深度睡眠（仅复位可恢复）");
    esp_deep_sleep_start();
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
