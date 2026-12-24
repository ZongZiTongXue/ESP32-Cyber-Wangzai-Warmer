#include "config.h"

#include <string.h>
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "配置";
static const char *NS = "cfg";
static config_t s_cfg;
static SemaphoreHandle_t s_cfg_lock;

static void cfg_lock(void)
{
    if (!s_cfg_lock) s_cfg_lock = xSemaphoreCreateMutex();
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
}

static void cfg_unlock(void)
{
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static void set_defaults(void)
{
    memset(&s_cfg, 0, sizeof(s_cfg));
    strlcpy(s_cfg.device_name, "旺仔暖手罐 Pro", sizeof(s_cfg.device_name));
    strlcpy(s_cfg.boot_line1, "暖意正在路上", sizeof(s_cfg.boot_line1));
    strlcpy(s_cfg.boot_line2, "准备好暖和了吗", sizeof(s_cfg.boot_line2));
    strlcpy(s_cfg.screen_title, "旺仔暖手罐 Pro", sizeof(s_cfg.screen_title));
    s_cfg.setpoint_c = 40.0f;
    s_cfg.mode = 2;          /* 出厂默认智控 */
    s_cfg.hysteresis_c = 0.5f;
    s_cfg.temp_offset_c = 0.0f;
    s_cfg.voltage_offset_mv = 0;
    s_cfg.current_offset_ma = 0;
    s_cfg.timer_min = 120;
    s_cfg.low_stop_mv = 6300;
    s_cfg.low_lock_mv = 6100;
    s_cfg.shutdown_mv = MIN_SHUTDOWN_MV;
    s_cfg.timer_action = 1;
    s_cfg.power_limit_w = DEFAULT_POWER_LIMIT_W;
    s_cfg.overvoltage_mv = MAX_OVERVOLTAGE_MV;
    s_cfg.wifi_tx_dbm = DEFAULT_WIFI_TX_DBM;
    s_cfg.allow_charge_heat = false;
    s_cfg.direct_mode = 0;
    s_cfg.direct_charge_w = 5;
    s_cfg.reserve_min = 0;
    s_cfg.ds18b20_level = 6;
    s_cfg.heater_sens = 3;
    s_cfg.batt_max_c = 45;
    s_cfg.chip_max_c = 65;
    s_cfg.batt_capacity_mah = 5200;
    s_cfg.screen_off_s = 0;
    s_cfg.rotate180 = false;
    s_cfg.contrast = 128;
    s_cfg.web_enabled = false;
    s_cfg.wifi_enabled = false;
    s_cfg.cloud_protocol = 0;
    s_cfg.report_s = 5;
    s_cfg.min_temp = 0;
    s_cfg.max_temp = DEFAULT_MAX_TEMP_C;
    s_cfg.step_temp = 5;
#if CONFIG_WANGZAI_DEBUG_DEFAULT
    s_cfg.debug_mode = true;
#else
    s_cfg.debug_mode = false;
#endif
    s_cfg.pin_enabled = false;
    s_cfg.theme = 0;
    s_cfg.flash_on = false;
    s_cfg.flash_bright = 60;
    s_cfg.flash_sos = false;
    s_cfg.fault_flash_enabled = true;
    s_cfg.flash_indicator_mode = 1;
#ifdef CONFIG_WANGZAI_API_KEY
    strlcpy(s_cfg.api_key, CONFIG_WANGZAI_API_KEY, sizeof(s_cfg.api_key));
#endif
#ifdef CONFIG_WANGZAI_ENROLL_TOKEN
    strlcpy(s_cfg.enroll_token, CONFIG_WANGZAI_ENROLL_TOKEN, sizeof(s_cfg.enroll_token));
#endif
#ifdef CONFIG_WANGZAI_UAPI_KEY
    strlcpy(s_cfg.uapi_key, CONFIG_WANGZAI_UAPI_KEY, sizeof(s_cfg.uapi_key));
#endif
}

void config_init(void)
{
    if (!s_cfg_lock) s_cfg_lock = xSemaphoreCreateMutex();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        esp_err_t e = nvs_flash_erase();
        if (e != ESP_OK) ESP_LOGE(TAG, "NVS 擦除失败：%s", esp_err_to_name(e));
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS 初始化失败：%s，本次运行不保存配置", esp_err_to_name(err));
    }
    set_defaults();
    config_load();
    if (strcmp(s_cfg.device_name, "旺仔暖手罐") == 0 || strcmp(s_cfg.device_name, "旺仔智能暖手罐 Pro") == 0 || s_cfg.device_name[0] == '\0') {
        strlcpy(s_cfg.device_name, "旺仔暖手罐 Pro", sizeof(s_cfg.device_name));
        config_save();
    }
    if (s_cfg.screen_title[0] == '\0') {
        strlcpy(s_cfg.screen_title, "旺仔暖手罐 Pro", sizeof(s_cfg.screen_title));
        config_save();
    }
}

static bool load_str(nvs_handle_t h, const char *key, char *out, size_t len)
{
    size_t need = len;
    if (nvs_get_str(h, key, out, &need) == ESP_OK) {
        return true;
    }
    out[0] = '\0';
    return false;
}

static void normalize_limits(void)
{
    if (s_cfg.max_temp <= 0) s_cfg.max_temp = DEFAULT_MAX_TEMP_C;
    if (s_cfg.max_temp < 30) s_cfg.max_temp = 30;
    if (s_cfg.max_temp > 55) s_cfg.max_temp = 55;
    if (s_cfg.min_temp < 0 || s_cfg.min_temp >= s_cfg.max_temp) s_cfg.min_temp = 0;
    if (s_cfg.step_temp <= 0) {
        s_cfg.step_temp = 5;
    }
    if (s_cfg.report_s < 5) {
        s_cfg.report_s = 5;
    }
    if (s_cfg.report_s > 15) {
        s_cfg.report_s = 15;
    }
    if (s_cfg.flash_bright > 150) {
        s_cfg.flash_bright = 150;
    }
    if (s_cfg.flash_indicator_mode > 2) s_cfg.flash_indicator_mode = 1;
    if (s_cfg.low_stop_mv < MIN_SHUTDOWN_MV || s_cfg.low_stop_mv > 7500) s_cfg.low_stop_mv = 6300;
    if (s_cfg.low_lock_mv < MIN_SHUTDOWN_MV || s_cfg.low_lock_mv > 7500) s_cfg.low_lock_mv = 6100;
    if (s_cfg.shutdown_mv < MIN_SHUTDOWN_MV || s_cfg.shutdown_mv > 7000) s_cfg.shutdown_mv = MIN_SHUTDOWN_MV;
    if (s_cfg.low_lock_mv > s_cfg.low_stop_mv) s_cfg.low_lock_mv = s_cfg.low_stop_mv;
    if (s_cfg.shutdown_mv > s_cfg.low_lock_mv) s_cfg.shutdown_mv = s_cfg.low_lock_mv;
    if (s_cfg.timer_action > 1) s_cfg.timer_action = 1;
    if (s_cfg.direct_mode > 2) s_cfg.direct_mode = 0;
    if (s_cfg.mode > 2) s_cfg.mode = 2;
    if (s_cfg.direct_charge_w < 1) s_cfg.direct_charge_w = 1;
    if (s_cfg.direct_charge_w > 15) s_cfg.direct_charge_w = 15;
    if (s_cfg.power_limit_w > 30) s_cfg.power_limit_w = DEFAULT_POWER_LIMIT_W;
    if (s_cfg.overvoltage_mv < MIN_OVERVOLTAGE_MV || s_cfg.overvoltage_mv > MAX_OVERVOLTAGE_MV)
        s_cfg.overvoltage_mv = MAX_OVERVOLTAGE_MV;
    if (!wifi_tx_dbm_valid(s_cfg.wifi_tx_dbm)) s_cfg.wifi_tx_dbm = DEFAULT_WIFI_TX_DBM;
    if (s_cfg.reserve_min > 600) s_cfg.reserve_min = 600;
    if (s_cfg.ds18b20_level < 1) s_cfg.ds18b20_level = 1;
    if (s_cfg.ds18b20_level > 10) s_cfg.ds18b20_level = 10;
    if (s_cfg.heater_sens < 1) s_cfg.heater_sens = 1;
    if (s_cfg.heater_sens > 10) s_cfg.heater_sens = 10;
    if (s_cfg.batt_max_c < -15) s_cfg.batt_max_c = -15;
    if (s_cfg.batt_max_c > 50) s_cfg.batt_max_c = 50;
    if (s_cfg.chip_max_c < 40) s_cfg.chip_max_c = 40;
    if (s_cfg.chip_max_c > 100) s_cfg.chip_max_c = 100;
    if (s_cfg.batt_capacity_mah < 1000) s_cfg.batt_capacity_mah = 1000;
    if (s_cfg.batt_capacity_mah > 20000) s_cfg.batt_capacity_mah = 20000;
    if (s_cfg.current_offset_ma < -2000) s_cfg.current_offset_ma = -2000;
    if (s_cfg.current_offset_ma > 2000) s_cfg.current_offset_ma = 2000;
    if (s_cfg.temp_offset_c < -10.0f) s_cfg.temp_offset_c = -10.0f;
    if (s_cfg.temp_offset_c > 10.0f) s_cfg.temp_offset_c = 10.0f;
    if (s_cfg.voltage_offset_mv < -1000) s_cfg.voltage_offset_mv = -1000;
    if (s_cfg.voltage_offset_mv > 1000) s_cfg.voltage_offset_mv = 1000;
    if (s_cfg.setpoint_c < s_cfg.min_temp) s_cfg.setpoint_c = s_cfg.min_temp;
    if (s_cfg.setpoint_c > s_cfg.max_temp) s_cfg.setpoint_c = s_cfg.max_temp;
}

void config_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }

    size_t len = sizeof(s_cfg.device_name);
    nvs_get_str(h, "device_name", s_cfg.device_name, &len);

    /* 缺少新键时保留出厂文案，已保存的空白行要保留。 */
    len = sizeof(s_cfg.screen_title);
    nvs_get_str(h, "screen_title", s_cfg.screen_title, &len);
    len = sizeof(s_cfg.boot_line1);
    nvs_get_str(h, "boot_line1", s_cfg.boot_line1, &len);
    len = sizeof(s_cfg.boot_line2);
    nvs_get_str(h, "boot_line2", s_cfg.boot_line2, &len);
    int32_t v;
    if (nvs_get_i32(h, "auto_heat", &v) == ESP_OK) s_cfg.auto_heat = (v == 1);
    if (nvs_get_i32(h, "simple_temp", &v) == ESP_OK) s_cfg.simple_temp = (v == 1);
    if (nvs_get_i32(h, "setpoint", &v) == ESP_OK) s_cfg.setpoint_c = (float)v / 10.0f;
    if (nvs_get_i32(h, "mode", &v) == ESP_OK) s_cfg.mode = (uint8_t)v;
    if (nvs_get_i32(h, "hyst_x10", &v) == ESP_OK) s_cfg.hysteresis_c = (float)v / 10.0f;
    if (nvs_get_i32(h, "temp_off", &v) == ESP_OK) s_cfg.temp_offset_c = (float)v / 10.0f;
    if (nvs_get_i32(h, "volt_off", &v) == ESP_OK) s_cfg.voltage_offset_mv = v;
    if (nvs_get_i32(h, "curr_rev", &v) == ESP_OK) s_cfg.current_reversed = (v != 0);
    if (nvs_get_i32(h, "curr_off", &v) == ESP_OK) s_cfg.current_offset_ma = v;
    if (nvs_get_i32(h, "timer_min", &v) == ESP_OK) s_cfg.timer_min = (uint16_t)v;
    if (nvs_get_i32(h, "low_stop", &v) == ESP_OK) s_cfg.low_stop_mv = (uint16_t)v;
    if (nvs_get_i32(h, "low_lock", &v) == ESP_OK) s_cfg.low_lock_mv = (uint16_t)v;
    if (nvs_get_i32(h, "shutdown_mv", &v) == ESP_OK) s_cfg.shutdown_mv = (uint16_t)v;
    if (nvs_get_i32(h, "timer_act", &v) == ESP_OK) s_cfg.timer_action = (uint8_t)(v != 0);
    int32_t rev = 0;
    nvs_get_i32(h, "limits_rev", &rev);
    /* 旧版 OFF 未区分默认和手动关闭。新版再次手动关闭后保留 0。 */
    if (nvs_get_i32(h, "plimit", &v) == ESP_OK && v >= 0 && v <= 30)
        s_cfg.power_limit_w = (rev < 2 && v == 0) ? DEFAULT_POWER_LIMIT_W : (uint8_t)v;
    if (nvs_get_i32(h, "ov_mv", &v) == ESP_OK && v >= MIN_OVERVOLTAGE_MV && v <= MAX_OVERVOLTAGE_MV)
        s_cfg.overvoltage_mv = (uint16_t)v;
    if (nvs_get_i32(h, "wifi_tx", &v) == ESP_OK && wifi_tx_dbm_valid(v))
        s_cfg.wifi_tx_dbm = (uint8_t)v;
    if (nvs_get_i32(h, "chg_heat", &v) == ESP_OK) s_cfg.allow_charge_heat = (v != 0);
    if (nvs_get_i32(h, "direct_mode", &v) == ESP_OK) s_cfg.direct_mode = (uint8_t)v;
    if (nvs_get_i32(h, "direct_w", &v) == ESP_OK) s_cfg.direct_charge_w = (uint8_t)v;
    if (nvs_get_i32(h, "reserve_min", &v) == ESP_OK) s_cfg.reserve_min = (uint16_t)v;
    if (nvs_get_i32(h, "ds_level", &v) == ESP_OK) s_cfg.ds18b20_level = (uint8_t)v;
    if (nvs_get_i32(h, "heat_sens", &v) == ESP_OK) s_cfg.heater_sens = (uint8_t)v;
    if (nvs_get_i32(h, "batt_max", &v) == ESP_OK) s_cfg.batt_max_c = (int16_t)v;
    if (nvs_get_i32(h, "chip_max", &v) == ESP_OK) s_cfg.chip_max_c = (int16_t)v;
    if (nvs_get_i32(h, "batt_mah", &v) == ESP_OK) s_cfg.batt_capacity_mah = (uint16_t)v;
    if (nvs_get_i32(h, "screen_off", &v) == ESP_OK) s_cfg.screen_off_s = (uint16_t)v;
    if (nvs_get_i32(h, "rotate", &v) == ESP_OK) s_cfg.rotate180 = (v != 0);
    if (nvs_get_i32(h, "contrast", &v) == ESP_OK) s_cfg.contrast = (uint8_t)v;
    if (nvs_get_i32(h, "web_en", &v) == ESP_OK) s_cfg.web_enabled = (v != 0);
    if (nvs_get_i32(h, "wifi_en", &v) == ESP_OK) s_cfg.wifi_enabled = (v != 0);
    if (nvs_get_i32(h, "cloud_proto", &v) == ESP_OK) s_cfg.cloud_protocol = (uint8_t)v;
    if (nvs_get_i32(h, "report_s", &v) == ESP_OK) s_cfg.report_s = (uint16_t)v;
    if (nvs_get_i32(h, "min_t", &v) == ESP_OK) s_cfg.min_temp = (int16_t)v;
    if (nvs_get_i32(h, "max_t", &v) == ESP_OK) {
        /* 旧版没有记录是否手动改过默认值。只迁移旧默认 46，保留其余自定义值。 */
        s_cfg.max_temp = (rev == 0 && v == 46) ? DEFAULT_MAX_TEMP_C : (int16_t)v;
    }
    if (nvs_get_i32(h, "step_t", &v) == ESP_OK) s_cfg.step_temp = (int16_t)v;
    if (nvs_get_i32(h, "debug", &v) == ESP_OK) s_cfg.debug_mode = (v != 0);
    if (nvs_get_i32(h, "pin_en", &v) == ESP_OK) s_cfg.pin_enabled = (v != 0);
    if (nvs_get_i32(h, "theme", &v) == ESP_OK) s_cfg.theme = (uint8_t)v;
    if (nvs_get_i32(h, "flash_on", &v) == ESP_OK) s_cfg.flash_on = (v != 0);
    if (nvs_get_i32(h, "flash_br", &v) == ESP_OK) s_cfg.flash_bright = (uint8_t)v;
    if (nvs_get_i32(h, "flash_sos", &v) == ESP_OK) s_cfg.flash_sos = (v != 0);
    if (nvs_get_i32(h, "fault_flash", &v) == ESP_OK) s_cfg.fault_flash_enabled = (v != 0);
    if (nvs_get_i32(h, "flash_mode", &v) == ESP_OK) s_cfg.flash_indicator_mode = (uint8_t)v;

    load_str(h, "ssid", s_cfg.ssid, sizeof(s_cfg.ssid));
    load_str(h, "pass", s_cfg.pass, sizeof(s_cfg.pass));
    if (!load_str(h, "api_key", s_cfg.api_key, sizeof(s_cfg.api_key))) {
#ifdef CONFIG_WANGZAI_API_KEY
        strlcpy(s_cfg.api_key, CONFIG_WANGZAI_API_KEY, sizeof(s_cfg.api_key));
#endif
    }
    if (!load_str(h, "enroll", s_cfg.enroll_token, sizeof(s_cfg.enroll_token))) {
#ifdef CONFIG_WANGZAI_ENROLL_TOKEN
        strlcpy(s_cfg.enroll_token, CONFIG_WANGZAI_ENROLL_TOKEN, sizeof(s_cfg.enroll_token));
#endif
    }
    if (!load_str(h, "uapi_key", s_cfg.uapi_key, sizeof(s_cfg.uapi_key))) {
#ifdef CONFIG_WANGZAI_UAPI_KEY
        strlcpy(s_cfg.uapi_key, CONFIG_WANGZAI_UAPI_KEY, sizeof(s_cfg.uapi_key));
#endif
    }
    load_str(h, "wcity", s_cfg.weather_city, sizeof(s_cfg.weather_city));
    load_str(h, "pin", s_cfg.pin, sizeof(s_cfg.pin));
    nvs_close(h);

    normalize_limits();
    ESP_LOGI(TAG, "已加载：设定=%.1f 模式=%u 名称=%s", s_cfg.setpoint_c, s_cfg.mode, s_cfg.device_name);
}

void config_save(void)
{
    cfg_lock();
    normalize_limits();

    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "配置保存失败：%s", esp_err_to_name(err));
        cfg_unlock();
        return;
    }

    nvs_set_str(h, "device_name", s_cfg.device_name);
    nvs_set_str(h, "screen_title", s_cfg.screen_title);
    nvs_set_str(h, "boot_line1", s_cfg.boot_line1);
    nvs_set_str(h, "boot_line2", s_cfg.boot_line2);
    nvs_set_i32(h, "auto_heat", s_cfg.auto_heat ? 1 : 0);
    nvs_set_i32(h, "simple_temp", s_cfg.simple_temp ? 1 : 0);
    nvs_set_i32(h, "setpoint", (int32_t)(s_cfg.setpoint_c * 10.0f));
    nvs_set_i32(h, "mode", s_cfg.mode);
    nvs_set_i32(h, "hyst_x10", (int32_t)(s_cfg.hysteresis_c * 10.0f));
    nvs_set_i32(h, "temp_off", (int32_t)(s_cfg.temp_offset_c * 10.0f));
    nvs_set_i32(h, "volt_off", s_cfg.voltage_offset_mv);
    nvs_set_i32(h, "curr_rev", s_cfg.current_reversed);
    nvs_set_i32(h, "curr_off", s_cfg.current_offset_ma);
    nvs_set_i32(h, "timer_min", s_cfg.timer_min);
    nvs_set_i32(h, "low_stop", s_cfg.low_stop_mv);
    nvs_set_i32(h, "low_lock", s_cfg.low_lock_mv);
    nvs_set_i32(h, "shutdown_mv", s_cfg.shutdown_mv);
    nvs_set_i32(h, "timer_act", s_cfg.timer_action);
    if (nvs_set_i32(h, "plimit", s_cfg.power_limit_w) == ESP_OK)
        nvs_set_i32(h, "limits_rev", 2);
    nvs_set_i32(h, "ov_mv", s_cfg.overvoltage_mv);
    nvs_set_i32(h, "wifi_tx", s_cfg.wifi_tx_dbm);
    nvs_set_i32(h, "chg_heat", s_cfg.allow_charge_heat ? 1 : 0);
    nvs_set_i32(h, "direct_mode", s_cfg.direct_mode);
    nvs_set_i32(h, "direct_w", s_cfg.direct_charge_w);
    nvs_set_i32(h, "reserve_min", s_cfg.reserve_min);
    nvs_set_i32(h, "ds_level", s_cfg.ds18b20_level);
    nvs_set_i32(h, "heat_sens", s_cfg.heater_sens);
    nvs_set_i32(h, "batt_max", s_cfg.batt_max_c);
    nvs_set_i32(h, "chip_max", s_cfg.chip_max_c);
    nvs_set_i32(h, "batt_mah", s_cfg.batt_capacity_mah);
    nvs_set_i32(h, "screen_off", s_cfg.screen_off_s);
    nvs_set_i32(h, "rotate", s_cfg.rotate180 ? 1 : 0);
    nvs_set_i32(h, "contrast", s_cfg.contrast);
    nvs_set_i32(h, "web_en", s_cfg.web_enabled ? 1 : 0);
    nvs_set_i32(h, "wifi_en", s_cfg.wifi_enabled ? 1 : 0);
    nvs_set_str(h, "ssid", s_cfg.ssid);
    nvs_set_str(h, "pass", s_cfg.pass);
    nvs_set_i32(h, "cloud_proto", s_cfg.cloud_protocol);
    nvs_set_str(h, "api_key", s_cfg.api_key);
    nvs_set_str(h, "enroll", s_cfg.enroll_token);
    nvs_set_str(h, "uapi_key", s_cfg.uapi_key);
    nvs_set_str(h, "wcity", s_cfg.weather_city);
    nvs_set_i32(h, "report_s", s_cfg.report_s);
    nvs_set_i32(h, "min_t", s_cfg.min_temp);
    nvs_set_i32(h, "max_t", s_cfg.max_temp);
    nvs_set_i32(h, "step_t", s_cfg.step_temp);
    nvs_set_i32(h, "debug", s_cfg.debug_mode ? 1 : 0);
    nvs_set_i32(h, "pin_en", s_cfg.pin_enabled ? 1 : 0);
    nvs_set_str(h, "pin", s_cfg.pin);
    nvs_set_i32(h, "theme", s_cfg.theme);
    nvs_set_i32(h, "flash_on", s_cfg.flash_on ? 1 : 0);
    nvs_set_i32(h, "flash_br", s_cfg.flash_bright);
    nvs_set_i32(h, "flash_sos", s_cfg.flash_sos ? 1 : 0);
    nvs_set_i32(h, "fault_flash", s_cfg.fault_flash_enabled ? 1 : 0);
    nvs_set_i32(h, "flash_mode", s_cfg.flash_indicator_mode);

    err = nvs_commit(h);
    if (err != ESP_OK) ESP_LOGW(TAG, "配置提交失败：%s", esp_err_to_name(err));
    nvs_close(h);
    cfg_unlock();
}

void config_reset_defaults(bool keep_wifi)
{
    char ssid[33] = { 0 };
    char pass[65] = { 0 };
    bool wifi_en = s_cfg.wifi_enabled;
    if (keep_wifi) {
        strlcpy(ssid, s_cfg.ssid, sizeof(ssid));
        strlcpy(pass, s_cfg.pass, sizeof(pass));
    }
    set_defaults();
    if (keep_wifi) {
        strlcpy(s_cfg.ssid, ssid, sizeof(s_cfg.ssid));
        strlcpy(s_cfg.pass, pass, sizeof(s_cfg.pass));
        s_cfg.wifi_enabled = wifi_en;
    }
    config_save();
}

config_t *config_get(void)
{
    return &s_cfg;
}









