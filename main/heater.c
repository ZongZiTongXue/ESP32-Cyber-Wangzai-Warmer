#include "heater.h"

#include "board.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"

static bool s_on;
static bool s_ok;
#if PIN_HEATER_AUX >= 0
static bool s_aux_ok;
#endif

esp_err_t heater_init(void)
{
    /* 先保证关断，再配置 PWM。这里不用 gpio_config()，
       否则会预留引脚，LEDC 再申请同一引脚会报 “not usable”。 */
    esp_err_t gerr = gpio_set_direction(PIN_HEATER, GPIO_MODE_OUTPUT);
    if (gerr == ESP_OK) gerr = gpio_set_pull_mode(PIN_HEATER, GPIO_PULLDOWN_ONLY);
    gpio_set_level(PIN_HEATER, 0);
#if PIN_HEATER_AUX >= 0
    esp_err_t aerr = gpio_set_direction(PIN_HEATER_AUX, GPIO_MODE_OUTPUT);
#if HEATER_AUX_INVERT
    if (aerr == ESP_OK) aerr = gpio_set_pull_mode(PIN_HEATER_AUX, GPIO_PULLUP_ONLY);
    /* 反相驱动：上电先输出高，经反相器后加热关断 */
    gpio_set_level(PIN_HEATER_AUX, 1);
#else
    if (aerr == ESP_OK) aerr = gpio_set_pull_mode(PIN_HEATER_AUX, GPIO_PULLDOWN_ONLY);
    /* 直接驱动：上电先输出低，加热关断 */
    gpio_set_level(PIN_HEATER_AUX, 0);
#endif
    if (aerr != ESP_OK) {
        ESP_LOGW("加热", "辅助 GPIO%d 配置失败：%s", PIN_HEATER_AUX, esp_err_to_name(aerr));
    }
#endif
    if (gerr != ESP_OK) {
        ESP_LOGE("加热", "GPIO 配置失败：%s", esp_err_to_name(gerr));
        return gerr;
    }

    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 20000,   /* 20kHz，避开可听频段，减少 PID 低频嗡嗡声 */
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) {
        ESP_LOGE("加热", "定时器：%s", esp_err_to_name(err));
        return err;
    }

    ledc_channel_config_t ch = {
        .gpio_num = PIN_HEATER,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
    };
    err = ledc_channel_config(&ch);
    if (err != ESP_OK) {
        ESP_LOGE("加热", "通道：%s", esp_err_to_name(err));
        return err;
    }
#if PIN_HEATER_AUX >= 0
    ledc_channel_config_t aux = {
        .gpio_num = PIN_HEATER_AUX,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_2,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
        .flags.output_invert = HEATER_AUX_INVERT,
    };
    s_aux_ok = (ledc_channel_config(&aux) == ESP_OK);
    if (!s_aux_ok) ESP_LOGW("加热", "辅助 PWM 通道初始化失败");
#endif
    s_on = false;
    s_ok = true;
    return ESP_OK;
}

void heater_set_duty(uint8_t percent)
{
    if (!s_ok) return;
    if (percent > 100) percent = 100;
    uint32_t duty = (uint32_t)percent * 1023 / 100;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
#if PIN_HEATER_AUX >= 0
    if (s_aux_ok) {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_2, duty);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_2);
    }
#endif
    s_on = percent > 0;
}

void heater_off(void)
{
    heater_set_duty(0);
}

bool heater_is_on(void)
{
    return s_on;
}

bool heater_is_ready(void)
{
    return s_ok;
}

