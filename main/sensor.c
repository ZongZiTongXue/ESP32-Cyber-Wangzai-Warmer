#include "sensor.h"
#include "power_policy.h"

#include <stdio.h>
#include <string.h>
#include <math.h>
#include "app_state.h"
#include "config.h"
#include "board.h"
#include "ds18b20.h"
#include "ina219.h"
#include "board_i2c.h"
#include "driver/temperature_sensor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if SOC_TEMP_SENSOR_SUPPORTED
static temperature_sensor_handle_t s_tsens;
#endif

static const char *TAG = "传感";
static int s_temp_fail;
static int s_batt_temp_fail;
static int s_ina_fail;
static uint32_t s_last_warn_ms;
static uint32_t s_hist_last_ms;
static uint32_t s_ina_recover_ms;
static uint32_t s_ina_bus_ms;

static void warn_rate(const char *msg)
{
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - s_last_warn_ms > 10000) {
        s_last_warn_ms = now;
        ESP_LOGW(TAG, "%s", msg);
    }
}

static int ds_wait_ms(uint8_t level)
{
    if (level <= 2) return 140;
    if (level <= 4) return 240;
    if (level <= 7) return 420;
    return 780;
}

static void sensor_task(void *arg)
{
    (void)arg;
    while (1) {
        app_state_t *st = app_state_get();
        config_t *cfg = config_get();

#if SOC_TEMP_SENSOR_SUPPORTED
        if (s_tsens) {
            float ct;
            if (temperature_sensor_get_celsius(s_tsens, &ct) == ESP_OK) {
                st->chip_temp_c = ct;
                st->chip_temp_ok = true;
            } else {
                st->chip_temp_ok = false;
            }
        }
#endif

        ina219_data_t ina = { 0 };
        bool ina_ok = ina219_read(&ina);
        bool reversed = cfg->current_reversed;
        float battery_v = battery_terminal_v(ina.bus_v, ina.current_a, reversed);
        bool plausible = ina_ok && battery_v >= 3.0f && battery_v <= 15.0f &&
                         fabsf(ina.current_a) <= 8.0f;
        if (plausible) {
            s_ina_fail = 0;
            if (!st->ina_ok) ESP_LOGI(TAG, "INA219 已恢复");
            app_state_lock();
            st->bus_v = battery_v + cfg->voltage_offset_mv / 1000.0f;
            st->current_a = calibrated_current_a(ina.current_a, reversed, cfg->current_offset_ma);
            st->power_w = st->bus_v * st->current_a;
            st->sample_reversed = reversed;
            st->ina_ok = true;
            st->ina_ms = (uint32_t)(esp_timer_get_time() / 1000);
            app_state_unlock();
        } else if (++s_ina_fail >= 3) {
            /* 单次毛刺不改变显示/保护，连续异常才标记传感器失效。 */
            st->ina_ok = false;
            uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
            if (now - s_ina_recover_ms >= 5000U) {
                s_ina_recover_ms = now;
                /* 芯片掉电会丢配置（寄存器全 0），重写 CONFIG/CAL 多数能直接恢复，
                   不必重启整机。 */
                if (ina219_rewrite_config() == ESP_OK) {
                    ESP_LOGW(TAG, "INA219 连续读取失败，已重写配置尝试恢复");
                }
            }
            /* 超过 15 秒还不行，认为总线可能被拉死，做一次总线复位 */
            if (now - s_ina_bus_ms >= 15000U) {
                s_ina_bus_ms = now;
                if (board_i2c_reset() == ESP_OK) {
                    ina219_rewrite_config();
                }
            }
            warn_rate("INA219 读取失败或数据异常");
        }

        /* 先确认总线上真有 DS18B20（读 ROM + 家族码 + CRC）。
           传感器拔掉后总线悬空，单靠温度 CRC 偶尔也能凑出 39℃ 之类的假读数。 */
        bool main_present = ds18b20_present();
        bool main_conv = main_present && ds18b20_start_conversion();
#if CONFIG_WANGZAI_BATT_TEMP
        bool batt_present = ds18b20_present_gpio(PIN_BATT_TEMP);
        bool batt_conv = batt_present && ds18b20_start_conversion_gpio(PIN_BATT_TEMP);
#else
        bool batt_conv = false;
#endif
        if (main_conv || batt_conv) vTaskDelay(pdMS_TO_TICKS(ds_wait_ms(cfg->ds18b20_level)));

        bool main_ok = false, batt_ok = false;
        if (main_conv) {
            float t;
            if (ds18b20_read_temp(&t) && t >= -30.0f && t <= 80.0f) {
                st->temp_c = t + cfg->temp_offset_c;
                st->temp_ok = true;
                s_temp_fail = 0;
                main_ok = true;
            } else {
                warn_rate("主 DS18B20 读取失败或温度超出 -30~80℃");
                if (++s_temp_fail >= 3) st->temp_ok = false;
            }
        } else {
            warn_rate("主 DS18B20 未检测到");
            if (++s_temp_fail >= 3) st->temp_ok = false;
        }

#if CONFIG_WANGZAI_BATT_TEMP
        if (batt_conv) {
            float bt;
            if (ds18b20_read_temp_gpio(PIN_BATT_TEMP, &bt) &&
                bt >= -20.0f && bt <= 80.0f) {
                st->batt_temp_c = bt;
                st->batt_temp_ok = true;
                s_batt_temp_fail = 0;
                batt_ok = true;
            } else {
                warn_rate("电池 DS18B20 读取失败或温度超出 -20~80℃");
                if (++s_batt_temp_fail >= 3) st->batt_temp_ok = false;
            }
        } else {
            warn_rate("电池 DS18B20 未检测到（GPIO2 需 4.7k 上拉）");
            if (++s_batt_temp_fail >= 3) st->batt_temp_ok = false;
        }
#else
        st->batt_temp_ok = false;
        (void)batt_conv;
        (void)s_batt_temp_fail;
#endif

        uint32_t sample_ms = (uint32_t)(esp_timer_get_time() / 1000);
        bool complete = main_ok && plausible && st->chip_temp_ok;
#if CONFIG_WANGZAI_BATT_TEMP
        complete = complete && batt_ok;
#endif
        st->sensors_ready_ms = complete ? sample_ms : 0;
        if (sample_ms - s_hist_last_ms >= 5000U) {
            s_hist_last_ms = sample_ms;
            app_state_push_sample(main_ok, batt_ok, plausible);
        }

        char tbuf[16], bbuf[16];
        if (st->temp_ok) snprintf(tbuf, sizeof(tbuf), "%.2f℃", st->temp_c);
        else strlcpy(tbuf, "NC℃", sizeof(tbuf));
        if (st->batt_temp_ok) snprintf(bbuf, sizeof(bbuf), "%.2f℃", st->batt_temp_c);
        else strlcpy(bbuf, "NC℃", sizeof(bbuf));
        ESP_LOGI(TAG, "主温度=%s 电池温度=%s 母线=%.2fV 电池=%.2fV 分流=%.2fmV 电流=%.2fA 功率=%.2fW INA=%d 调试=%d",
                 tbuf, bbuf, ina.bus_v, battery_v, ina.shunt_mv,
                 st->current_a, st->power_w, st->ina_ok ? 1 : 0,
                 cfg->debug_mode ? 1 : 0);

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void sensor_start(void)
{
    config_t *cfg0 = config_get();
    /* 让第一个曲线点立刻落下来，不用等 10 秒 */
    s_hist_last_ms = (uint32_t)(esp_timer_get_time() / 1000) - 5000U;
    ds18b20_set_resolution_gpio(PIN_DS18B20, cfg0->ds18b20_level);
#if CONFIG_WANGZAI_BATT_TEMP
    ds18b20_set_resolution_gpio(PIN_BATT_TEMP, cfg0->ds18b20_level);
#endif
#if SOC_TEMP_SENSOR_SUPPORTED
    temperature_sensor_config_t tsens_cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&tsens_cfg, &s_tsens) == ESP_OK) {
        if (temperature_sensor_enable(s_tsens) != ESP_OK) {
            ESP_LOGW(TAG, "芯片温度传感器使能失败");
            s_tsens = NULL;
        }
    } else {
        ESP_LOGW(TAG, "芯片温度传感器不可用");
        s_tsens = NULL;
    }
#endif
    xTaskCreate(sensor_task, "sensor", 4096, NULL, 6, NULL);
}








