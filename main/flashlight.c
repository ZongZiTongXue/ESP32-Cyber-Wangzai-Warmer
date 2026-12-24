#include "flashlight.h"

#include "board.h"
#include "app_state.h"
#include "config.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define FLASH_LEDC_MODE   LEDC_LOW_SPEED_MODE
#define FLASH_LEDC_TIMER  LEDC_TIMER_1
#define FLASH_LEDC_CH     LEDC_CHANNEL_1
#define FLASH_LEDC_RES    LEDC_TIMER_8_BIT
#define FLASH_LEDC_FREQ   5000

static const char *TAG = "手电筒";
static bool s_ready;
static uint8_t s_current_pct;
static volatile bool s_ind_override;
static volatile bool s_ind_signal;

static void set_duty(uint8_t pct)
{
    if (!s_ready) return;
    if (app_state_get()->battery_shutdown) pct = 0;
    if (pct > 150) pct = 150;
    /* 0~100% 对应 PWM 0~160；100~150% 对应 160~255，保留高亮段变化 */
    uint32_t duty;
    if (pct <= 100) {
        duty = (uint32_t)pct * 160 / 100;
    } else {
        duty = 160 + (uint32_t)(pct - 100) * 95 / 50;
    }
    ledc_set_duty(FLASH_LEDC_MODE, FLASH_LEDC_CH, duty);
    ledc_update_duty(FLASH_LEDC_MODE, FLASH_LEDC_CH);
}

static void ramp_task(void *arg)
{
    (void)arg;
    while (1) {
        if (s_ind_override) {
            /* 故障指示灯占用灯珠时，渐亮任务让位 */
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        config_t *cfg = config_get();
        if (!cfg->flash_on || cfg->flash_sos) {
            /* SOS 自己控制亮灭；关闭时由本任务柔和降到 0 */
            if (!cfg->flash_on && s_current_pct > 0) {
                s_current_pct = s_current_pct > 6 ? s_current_pct - 6 : 0;
                set_duty(s_current_pct);
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        uint8_t target = cfg->flash_bright;
        if (s_current_pct < target) {
            s_current_pct = (uint8_t)(target - s_current_pct > 4 ? s_current_pct + 4 : target);
        } else if (s_current_pct > target) {
            s_current_pct = (uint8_t)(s_current_pct - target > 6 ? s_current_pct - 6 : target);
        }
        set_duty(s_current_pct);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void flashlight_apply(void)
{
    config_t *cfg = config_get();
    if (!s_ready) return;
    if (!cfg->flash_on) {
        /* ramp_task 会平滑降亮，不直接硬切 */
        return;
    }
    if (cfg->flash_sos) {
        return;  /* SOS 任务负责闪 */
    }
    /* 亮度目标由 ramp_task 逐步逼近 */
}

void flashlight_set(bool on, uint8_t brightness, bool sos)
{
    config_t *cfg = config_get();
    if (brightness > 150) brightness = 150;
    cfg->flash_on = on;
    cfg->flash_bright = brightness;
    cfg->flash_sos = sos;
    flashlight_apply();
}

void flashlight_indicator(bool on)
{
    if (!s_ready) return;
    s_ind_signal = on;
    s_ind_override = on;
}

static void sos_task(void *arg)
{
    (void)arg;
    static const uint16_t on_ms[]  = { 150, 150, 150, 450, 450, 450, 150, 150, 150 };
    static const uint16_t off_ms[] = { 150, 150, 450, 150, 150, 450, 150, 150, 1050 };

    while (1) {
        if (s_ind_override) {
            config_t *ind_cfg = config_get();
            uint8_t mode = ind_cfg->flash_indicator_mode;
            uint8_t bright = ind_cfg->flash_bright > 100 ? 100 : ind_cfg->flash_bright;
            if (!s_ind_signal || app_state_get()->battery_shutdown) {
                set_duty(0);
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            if (mode == 2) {
                static int breath = 0;
                static int direction = 1;
                breath += direction * 5;
                if (breath >= 100) { breath = 100; direction = -1; }
                if (breath <= 5) { breath = 5; direction = 1; }
                set_duty((uint8_t)(bright * breath / 100));
                vTaskDelay(pdMS_TO_TICKS(30));
            } else if (mode == 0) {
                static bool alternate = false;
                alternate = !alternate;
                set_duty(alternate ? bright : 0);
                vTaskDelay(pdMS_TO_TICKS(100));
            } else {
                set_duty(bright);
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            continue;
        }
        config_t *cfg = config_get();
        if (!cfg->flash_on || !cfg->flash_sos) {
            /* SOS 刚被关闭时，可能刚好停在“灭”的那一拍，恢复常亮 */
            flashlight_apply();
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        for (int i = 0; i < 9; i++) {
            set_duty(cfg->flash_bright);
            vTaskDelay(pdMS_TO_TICKS(on_ms[i]));
            set_duty(0);
            vTaskDelay(pdMS_TO_TICKS(off_ms[i]));
            if (!cfg->flash_on || !cfg->flash_sos) break;
        }
        /* 退出 SOS 后强制回到当前开关状态，避免灯灭但开关仍显示开 */
        flashlight_apply();
    }
}

void flashlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = FLASH_LEDC_MODE,
        .timer_num = FLASH_LEDC_TIMER,
        .duty_resolution = FLASH_LEDC_RES,
        .freq_hz = FLASH_LEDC_FREQ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    if (ledc_timer_config(&timer) != ESP_OK) {
        ESP_LOGE(TAG, "LEDC 定时器初始化失败");
        return;
    }

    ledc_channel_config_t ch = {
        .gpio_num = PIN_FLASHLIGHT,
        .speed_mode = FLASH_LEDC_MODE,
        .channel = FLASH_LEDC_CH,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = FLASH_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    if (ledc_channel_config(&ch) != ESP_OK) {
        ESP_LOGE(TAG, "LEDC 通道初始化失败");
        return;
    }

    s_ready = true;
    s_current_pct = 0;
    config_t *cfg = config_get();
    if (cfg->flash_bright > 150) cfg->flash_bright = 150;
    cfg->flash_on = false;   /* 上电默认关闭，避免低电/重启瞬间浪涌 */
    set_duty(0);
    xTaskCreate(ramp_task, "flash_ramp", 2048, NULL, 2, NULL);
    xTaskCreate(sos_task, "flash_sos", 2048, NULL, 2, NULL);
    ESP_LOGI(TAG, "GPIO%d PWM 初始化完成，亮度=%u%%，SOS=%d",
             PIN_FLASHLIGHT, cfg->flash_bright, cfg->flash_sos ? 1 : 0);
}

