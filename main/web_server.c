#include "web_server.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_flash_partitions.h"
#include "esp_ota_ops.h"
#include "esp_app_format.h"
#include "esp_image_format.h"
#include "esp_partition.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "cJSON.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "app_state.h"
#include "config.h"
#include "buttons.h"
#include "ui.h"
#include "wifi_mgr.h"
#include "weather.h"
#include "cloud.h"
#include "heater.h"
#include "power.h"
#include "log_capture.h"
#include "flashlight.h"
#include "fault_log.h"
#include "reset_log.h"

static const char *TAG = "网页";
static httpd_handle_t s_server;

static void web_storage_usage(uint32_t *used, uint32_t *total)
{
    *used = 0;
    *total = 0;
    const esp_partition_t *p = esp_ota_get_running_partition();
    if (!p) return;
    *total = p->size;
    esp_partition_pos_t pos = { .offset = p->address, .size = p->size };
    esp_image_metadata_t meta;
    if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta) == ESP_OK) {
        *used = meta.image_len;
    }
}
static volatile uint32_t s_last_activity;
static bool s_idle_started;

static esp_err_t catch_all(httpd_req_t *req);

static void stop_heater_before_restart(void)
{
    app_state_t *st = app_state_get();
    st->heater_on = false;
    st->timer_active = false;
    st->duty = 0;
    heater_off();
}

static void web_touch(void)
{
    s_last_activity = (uint32_t)(esp_timer_get_time() / 1000);
}

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");
extern const char app_css_start[] asm("_binary_app_css_start");
extern const char app_css_end[] asm("_binary_app_css_end");
extern const char app_js_start[] asm("_binary_app_js_start");
extern const char app_js_end[] asm("_binary_app_js_end");
extern const char p_thermal_js_start[] asm("_binary_p_thermal_js_start");
extern const char p_thermal_js_end[] asm("_binary_p_thermal_js_end");
extern const char p_network_js_start[] asm("_binary_p_network_js_start");
extern const char p_network_js_end[] asm("_binary_p_network_js_end");
extern const char p_settings_js_start[] asm("_binary_p_settings_js_start");
extern const char p_settings_js_end[] asm("_binary_p_settings_js_end");
extern const char p_adv_js_start[] asm("_binary_p_adv_js_start");
extern const char p_adv_js_end[] asm("_binary_p_adv_js_end");

static const char *mode_name(int mode)
{
    switch (mode) {
    case CTRL_REALTIME: return "实时";
    case CTRL_HYSTERESIS: return "回差";
    case CTRL_PID: return "智控";
    default: return "回差";
    }
}

static const char *cloud_text(cloud_state_t state)
{
    switch (state) {
    case CLOUD_OFF: return "未配置";
    case CLOUD_OPEN: return "接入中";
    case CLOUD_OFFICIAL: return "待接入";
    case CLOUD_ENROLLING: return "报名中";
    case CLOUD_WAIT_APPROVAL: return "等待审批";
    case CLOUD_WAIT_BIND: return "等待绑定";
    case CLOUD_ONLINE: return "在线";
    case CLOUD_ERROR: return "连接异常";
    default: return "未配置";
    }
}

static bool authorized(httpd_req_t *req)
{
    web_touch();
    config_t *cfg = config_get();
    if (!cfg->pin_enabled) return true;
    char buf[12] = { 0 };
    if (httpd_req_get_hdr_value_str(req, "X-Device-PIN", buf, sizeof(buf)) == ESP_OK) {
        return strcmp(buf, cfg->pin) == 0;
    }
    return false;
}

static esp_err_t deny(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"pin required\"}");
}

static int read_body(httpd_req_t *req, char *buf, size_t len)
{
    if (len == 0) return 0;
    int want = req->content_len > 0 ? (int)req->content_len : (int)len - 1;
    if (want > (int)len - 1) want = (int)len - 1;
    int total = 0;
    int64_t deadline = esp_timer_get_time() + 5000000LL;
    while (total < want) {
        int n = httpd_req_recv(req, buf + total, want - total);
        if (n <= 0) {
            if (n == HTTPD_SOCK_ERR_TIMEOUT && esp_timer_get_time() < deadline) continue;
            break;
        }
        total += n;
    }
    buf[total] = '\0';
    return total;
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static cJSON *status_json(void)
{
    app_state_t st;
    app_state_copy(&st);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *d = cJSON_AddObjectToObject(root, "data");

    cJSON_AddNumberToObject(d, "temp", st.temp_ok ? st.temp_c : 0);
    cJSON_AddBoolToObject(d, "temp_ok", st.temp_ok);
    cJSON_AddNumberToObject(d, "setpoint", st.setpoint_c);
    cJSON_AddNumberToObject(d, "mode", st.mode);
    cJSON_AddStringToObject(d, "mode_name", mode_name(st.mode));
    cJSON_AddBoolToObject(d, "heater", st.heater_on);
    cJSON_AddNumberToObject(d, "duty", st.duty);
    cJSON_AddBoolToObject(d, "current_limited", st.current_limited);
    cJSON_AddNumberToObject(d, "battery", st.battery_pct);
    cJSON_AddBoolToObject(d, "battery_low", st.battery_low);
    cJSON_AddBoolToObject(d, "ina_ok", st.ina_ok);
    cJSON_AddBoolToObject(d, "charging", st.charging);
    cJSON_AddNumberToObject(d, "voltage", st.bus_v);
    cJSON_AddNumberToObject(d, "current", st.current_a);
    cJSON_AddNumberToObject(d, "power", st.power_w);
    cJSON_AddNumberToObject(d, "remaining", st.remaining_valid ? st.remaining_min : 0);
    cJSON_AddBoolToObject(d, "remaining_valid", st.remaining_valid);
    cJSON_AddNumberToObject(d, "charge_min", st.charge_valid ? st.charge_min : 0);
    cJSON_AddBoolToObject(d, "charge_valid", st.charge_valid);
    cJSON_AddBoolToObject(d, "charge_full", st.charge_full);
    cJSON_AddBoolToObject(d, "net_discharge", st.net_discharge);
    cJSON_AddBoolToObject(d, "direct_active", st.direct_active);
    cJSON_AddNumberToObject(d, "direct_target_w", st.direct_target_w);
    cJSON_AddNumberToObject(d, "session_s", st.session_s);
    cJSON_AddNumberToObject(d, "last_output_s", st.last_output_s);
    cJSON_AddNumberToObject(d, "total_output_s", st.total_output_s);
    cJSON_AddNumberToObject(d, "timer_min", config_get()->timer_min);
    cJSON_AddBoolToObject(d, "timer_active", st.timer_active);
    uint32_t left = 0;
    if (st.timer_active) {
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
        left = (st.timer_end_ms > now) ? (st.timer_end_ms - now) / 1000 : 0;
    }
    cJSON_AddNumberToObject(d, "timer_left_s", left);
    cJSON_AddBoolToObject(d, "reserve_active", st.reserve_active);
    cJSON_AddNumberToObject(d, "reserve_min", st.reserve_min);
    uint32_t reserve_left = 0;
    if (st.reserve_active) {
        uint32_t now2 = (uint32_t)(esp_timer_get_time() / 1000);
        reserve_left = (st.reserve_end_ms > now2) ? (st.reserve_end_ms - now2) / 1000 : 0;
    }
    cJSON_AddNumberToObject(d, "reserve_left_s", reserve_left);
    cJSON_AddStringToObject(d, "ssid", st.ssid);
    cJSON_AddStringToObject(d, "ip", st.ip);
    cJSON_AddNumberToObject(d, "rssi", st.rssi);
    cJSON_AddBoolToObject(d, "wifi", st.wifi_connected);
    cJSON_AddBoolToObject(d, "ap", st.ap_active);
    cJSON_AddBoolToObject(d, "web_enabled", config_get()->web_enabled);
    cJSON_AddStringToObject(d, "fault", st.fault);
    cJSON_AddNumberToObject(d, "uptime", st.uptime_s);
    time_t now_epoch = time(NULL);
    bool time_synced = now_epoch > 1700000000LL;
    cJSON_AddBoolToObject(d, "time_synced", time_synced);
    cJSON_AddNumberToObject(d, "timestamp", (double)now_epoch);
    if (time_synced) {
        struct tm tmv;
        localtime_r(&now_epoch, &tmv);
        char tbuf[24];
        strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &tmv);
        cJSON_AddStringToObject(d, "time_text", tbuf);
    } else {
        cJSON_AddStringToObject(d, "time_text", "未同步");
    }
    cJSON_AddStringToObject(d, "device_name", config_get()->device_name);
    cJSON_AddNumberToObject(d, "free_heap", esp_get_free_heap_size());
    cJSON_AddNumberToObject(d, "mem_total", (double)heap_caps_get_total_size(MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(d, "mem_min_free", (double)esp_get_minimum_free_heap_size());
    cJSON_AddBoolToObject(d, "chip_temp_ok", st.chip_temp_ok);
    cJSON_AddNumberToObject(d, "chip_temp", st.chip_temp_ok ? st.chip_temp_c : 0);
    cJSON_AddBoolToObject(d, "batt_temp_ok", st.batt_temp_ok);
    cJSON_AddNumberToObject(d, "batt_temp", st.batt_temp_ok ? st.batt_temp_c : 0);
    cJSON_AddBoolToObject(d, "debug_mode", config_get()->debug_mode);
#if CONFIG_IDF_TARGET_ESP32S3
    cJSON_AddStringToObject(d, "chip", "ESP32-S3");
#else
    cJSON_AddStringToObject(d, "chip", "ESP32-C3");
#endif
    cJSON_AddStringToObject(d, "idf_version", esp_app_get_description()->idf_ver);
    cJSON_AddStringToObject(d, "version", esp_app_get_description()->version);
    cJSON_AddStringToObject(d, "build_date", __DATE__);
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char macbuf[18];
    snprintf(macbuf, sizeof(macbuf), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    cJSON_AddStringToObject(d, "mac", macbuf);
    uint32_t storage_used = 0, storage_total = 0;
    web_storage_usage(&storage_used, &storage_total);
    cJSON_AddNumberToObject(d, "storage_total", storage_total);
    cJSON_AddNumberToObject(d, "storage_used", storage_used);
    cJSON_AddNumberToObject(d, "storage_free", storage_total > storage_used ? storage_total - storage_used : 0);
    cJSON_AddNumberToObject(d, "storage_percent",
                            storage_total ? (double)storage_used * 100.0 / storage_total : 0);
    cJSON_AddNumberToObject(d, "fault_count", fault_log_count());
    cJSON_AddNumberToObject(d, "reset_count", reset_log_count());
    char wtext[160];
    bool whave = weather_get_text(wtext, sizeof(wtext));
    cJSON *wj = cJSON_AddObjectToObject(d, "weather");
    cJSON_AddBoolToObject(wj, "valid", whave);
    cJSON_AddStringToObject(wj, "text", whave ? wtext : "");
    cJSON_AddNumberToObject(wj, "status", weather_http_status());
    cJSON_AddBoolToObject(wj, "attempted", weather_attempted());
#if CONFIG_IDF_TARGET_ESP32S3
    cJSON_AddStringToObject(d, "model", "Mini旺仔智能暖手罐子-S3");
#else
    cJSON_AddStringToObject(d, "model", "Mini旺仔智能暖手罐子-C3");
#endif
    cJSON_AddStringToObject(d, "hardware_revision", BOARD_HW_VERSION);
    cJSON_AddStringToObject(d, "category", "暖手宝");

    cJSON *flash = cJSON_AddObjectToObject(d, "flash");
    cJSON_AddBoolToObject(flash, "on", config_get()->flash_on);
    cJSON_AddNumberToObject(flash, "brightness", config_get()->flash_bright);
    cJSON_AddBoolToObject(flash, "sos", config_get()->flash_sos);

    cJSON *cloud = cJSON_AddObjectToObject(d, "cloud");
    cJSON_AddNumberToObject(cloud, "state", st.cloud_state);
    cJSON_AddStringToObject(cloud, "text", cloud_text(st.cloud_state));
    cJSON_AddStringToObject(cloud, "uuid", st.uuid);
    cJSON_AddNumberToObject(cloud, "protocol", config_get()->cloud_protocol);
    cJSON_AddBoolToObject(cloud, "has_key", config_get()->api_key[0] != '\0');
    cJSON_AddBoolToObject(cloud, "has_token", config_get()->enroll_token[0] != '\0');
    cJSON_AddStringToObject(cloud, "message", st.cloud_msg);

    return root;
}

static cJSON *config_json(void)
{
    config_t *cfg = config_get();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    cJSON_AddStringToObject(d, "device_name", cfg->device_name);
    cJSON_AddStringToObject(d, "screen_title", cfg->screen_title);
    cJSON_AddStringToObject(d, "boot_line1", cfg->boot_line1);
    cJSON_AddStringToObject(d, "boot_line2", cfg->boot_line2);
    cJSON_AddBoolToObject(d, "auto_heat", cfg->auto_heat);
    cJSON_AddBoolToObject(d, "simple_temp", cfg->simple_temp);
    cJSON_AddNumberToObject(d, "setpoint", cfg->setpoint_c);
    cJSON_AddNumberToObject(d, "mode", cfg->mode);
    cJSON_AddNumberToObject(d, "hysteresis", cfg->hysteresis_c);
    cJSON_AddNumberToObject(d, "temp_offset", cfg->temp_offset_c);
    cJSON_AddNumberToObject(d, "voltage_offset", cfg->voltage_offset_mv);
    cJSON_AddBoolToObject(d, "current_reversed", cfg->current_reversed);
    cJSON_AddNumberToObject(d, "current_offset_ma", cfg->current_offset_ma);
    cJSON_AddNumberToObject(d, "timer_min", cfg->timer_min);
    cJSON_AddNumberToObject(d, "power_limit_w", cfg->power_limit_w);
    cJSON_AddNumberToObject(d, "wifi_tx_dbm", cfg->wifi_tx_dbm);
    cJSON_AddNumberToObject(d, "overvoltage_mv", cfg->overvoltage_mv);
    cJSON_AddNumberToObject(d, "timer_action", cfg->timer_action);
    cJSON_AddNumberToObject(d, "low_stop_mv", cfg->low_stop_mv);
    cJSON_AddNumberToObject(d, "low_lock_mv", cfg->low_lock_mv);
    cJSON_AddNumberToObject(d, "shutdown_mv", cfg->shutdown_mv);
    cJSON_AddBoolToObject(d, "allow_charge_heat", cfg->allow_charge_heat);
    cJSON_AddNumberToObject(d, "direct_mode", cfg->direct_mode);
    cJSON_AddNumberToObject(d, "direct_charge_w", cfg->direct_charge_w);
    cJSON_AddNumberToObject(d, "reserve_min", cfg->reserve_min);
    cJSON_AddNumberToObject(d, "batt_capacity_mah", cfg->batt_capacity_mah);
    cJSON_AddNumberToObject(d, "ds18b20_level", cfg->ds18b20_level);
    cJSON_AddNumberToObject(d, "heater_sens", cfg->heater_sens);
    cJSON_AddNumberToObject(d, "batt_max_c", cfg->batt_max_c);
    cJSON_AddNumberToObject(d, "chip_max_c", cfg->chip_max_c);
    cJSON_AddNumberToObject(d, "screen_off", cfg->screen_off_s);
    cJSON_AddBoolToObject(d, "rotate", cfg->rotate180);
    cJSON_AddNumberToObject(d, "contrast", cfg->contrast);
    cJSON_AddBoolToObject(d, "web_enabled", cfg->web_enabled);
    cJSON_AddBoolToObject(d, "wifi_enabled", cfg->wifi_enabled);
    cJSON_AddStringToObject(d, "ssid", cfg->ssid);
    cJSON_AddNumberToObject(d, "cloud_protocol", cfg->cloud_protocol);
    cJSON_AddBoolToObject(d, "has_api_key", cfg->api_key[0] != '\0');
    cJSON_AddBoolToObject(d, "has_token", cfg->enroll_token[0] != '\0');
    cJSON_AddBoolToObject(d, "has_uapi_key", cfg->uapi_key[0] != '\0');
    cJSON_AddStringToObject(d, "weather_city", cfg->weather_city);
    cJSON_AddNumberToObject(d, "report_s", cfg->report_s);
    cJSON_AddNumberToObject(d, "min_temp", cfg->min_temp);
    cJSON_AddNumberToObject(d, "max_temp", cfg->max_temp);
    cJSON_AddNumberToObject(d, "step_temp", cfg->step_temp);
    cJSON_AddBoolToObject(d, "debug_mode", cfg->debug_mode);
    cJSON_AddBoolToObject(d, "pin_enabled", cfg->pin_enabled);
    cJSON_AddNumberToObject(d, "theme", cfg->theme);
    cJSON_AddBoolToObject(d, "flash_on", cfg->flash_on);
    cJSON_AddNumberToObject(d, "flash_bright", cfg->flash_bright);
    cJSON_AddBoolToObject(d, "flash_sos", cfg->flash_sos);
    cJSON_AddBoolToObject(d, "fault_flash_enabled", cfg->fault_flash_enabled);
    cJSON_AddNumberToObject(d, "flash_indicator_mode", cfg->flash_indicator_mode);
    return root;
}

/* ---------------- handlers ---------------- */

static void no_cache(httpd_req_t *req)
{
    web_touch();
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");
}

/* 网页静态资源的版本号：直接对资源内容做哈希，改一行脚本 URL 就变，缓存必然失效。
   只在第一次请求时算一遍，约 100KB，耗时不到 1ms。 */
static const char *asset_version(void)
{
    static char s_ver[48];
    if (s_ver[0]) return s_ver;
    struct {
        const char *start;
        const char *end;
    } parts[] = {
        { index_html_start, index_html_end },
        { app_css_start, app_css_end },
        { app_js_start, app_js_end },
        { p_thermal_js_start, p_thermal_js_end },
        { p_network_js_start, p_network_js_end },
        { p_settings_js_start, p_settings_js_end },
        { p_adv_js_start, p_adv_js_end },
    };
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        size_t n = (size_t)(parts[i].end - parts[i].start);
        if (n) n--; /* EMBED_TXTFILES 末尾带一个 '\0' */
        for (size_t j = 0; j < n; j++) {
            h ^= (uint8_t)parts[i].start[j];
            h *= 16777619u;
        }
        h ^= 0x1Fu;
        h *= 16777619u;
    }
    const esp_app_desc_t *d = esp_app_get_description();
    snprintf(s_ver, sizeof(s_ver), "%.24s-%08x", d ? d->version : "0", (unsigned)h);
    return s_ver;
}

static const char *find_bytes(const char *hay, size_t hlen, const char *needle, size_t nlen)
{
    if (!nlen || hlen < nlen) return NULL;
    for (size_t i = 0; i + nlen <= hlen; i++) {
        if (hay[i] == needle[0] && memcmp(hay + i, needle, nlen) == 0) return hay + i;
    }
    return NULL;
}

static esp_err_t root_get(httpd_req_t *req)
{
    static const char TOKEN[] = "__ASSET_VER__";
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    no_cache(req);
    const char *body = index_html_start;
    size_t len = (size_t)(index_html_end - index_html_start);
    if (len) len--; /* EMBED_TXTFILES 末尾带一个 '\0'，不要发给浏览器 */
    const char *ver = asset_version();
    const size_t vlen = strlen(ver);
    const char *p = body;
    const char *end = body + len;
    while (p < end) {
        const char *hit = find_bytes(p, (size_t)(end - p), TOKEN, sizeof(TOKEN) - 1);
        if (!hit) {
            httpd_resp_send_chunk(req, p, (ssize_t)(end - p));
            break;
        }
        if (hit > p) httpd_resp_send_chunk(req, p, (ssize_t)(hit - p));
        httpd_resp_send_chunk(req, ver, (ssize_t)vlen);
        p = hit + sizeof(TOKEN) - 1;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* /a/<版本>/<文件>：按需给出的页面脚本，允许浏览器长期缓存。 */
static esp_err_t asset_get(httpd_req_t *req)
{
    web_touch();
    const char *uri = req->uri;
    size_t ulen = strlen(uri);
    const char *q = memchr(uri, '?', ulen);
    if (q) ulen = (size_t)(q - uri);
    const char *name = uri;
    for (size_t i = 0; i < ulen; i++) {
        if (uri[i] == '/') name = uri + i + 1;
    }
    const size_t nlen = ulen - (size_t)(name - uri);

    const char *body = NULL;
    const char *type = NULL;
    struct {
        const char *name;
        const char *start;
        const char *end;
        const char *type;
    } files[] = {
        { "app.css", app_css_start, app_css_end, "text/css; charset=utf-8" },
        { "app.js", app_js_start, app_js_end, "application/javascript; charset=utf-8" },
        { "p-thermal.js", p_thermal_js_start, p_thermal_js_end, "application/javascript; charset=utf-8" },
        { "p-network.js", p_network_js_start, p_network_js_end, "application/javascript; charset=utf-8" },
        { "p-settings.js", p_settings_js_start, p_settings_js_end, "application/javascript; charset=utf-8" },
        { "p-adv.js", p_adv_js_start, p_adv_js_end, "application/javascript; charset=utf-8" },
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        if (strlen(files[i].name) == nlen && memcmp(files[i].name, name, nlen) == 0) {
            body = files[i].start;
            type = files[i].type;
            break;
        }
    }
    if (!body) {
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "not found");
    }
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "public, max-age=31536000, immutable");
    return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t favicon_get(httpd_req_t *req)
{
    web_touch();
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t status_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    return send_json(req, status_json());
}

static esp_err_t config_get_handler(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    return send_json(req, config_json());
}

static esp_err_t config_patch(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[1024];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad json\"}");
    }
    config_t *cfg = config_get();
    cJSON *auto_heat = cJSON_GetObjectItem(root, "auto_heat");
    cJSON *simple_temp = cJSON_GetObjectItem(root, "simple_temp");
    bool enabling = (cJSON_IsTrue(auto_heat) && !cfg->auto_heat) ||
                    (cJSON_IsTrue(simple_temp) && !cfg->simple_temp);
    if ((auto_heat && !cJSON_IsBool(auto_heat)) || (simple_temp && !cJSON_IsBool(simple_temp)) ||
        (enabling && !cJSON_IsTrue(cJSON_GetObjectItem(root, "simple_ack")))) {
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"请先阅读并同意简易模式须知\"}");
    }
    struct { const char *key; char *dest; size_t capacity; } texts[] = {
        { "device_name", cfg->device_name, sizeof(cfg->device_name) },
        { "screen_title", cfg->screen_title, sizeof(cfg->screen_title) },
        { "boot_line1", cfg->boot_line1, sizeof(cfg->boot_line1) },
        { "boot_line2", cfg->boot_line2, sizeof(cfg->boot_line2) },
    };
    for (size_t i = 0; i < sizeof(texts)/sizeof(texts[0]); ++i) {
        cJSON *v = cJSON_GetObjectItem(root, texts[i].key);
        if (v && (!cJSON_IsString(v) || strlen(v->valuestring) >= texts[i].capacity ||
                  strpbrk(v->valuestring, "\r\n\t") || (i == 0 && !v->valuestring[0]))) {
            cJSON_Delete(root);
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"请检查设备名称和屏幕文字长度\"}");
        }
    }
    cJSON *tx = cJSON_GetObjectItem(root, "wifi_tx_dbm");
    cJSON *ov = cJSON_GetObjectItem(root, "overvoltage_mv");
    cJSON *fm = cJSON_GetObjectItem(root, "flash_indicator_mode");
    cJSON *fe = cJSON_GetObjectItem(root, "fault_flash_enabled");
    if ((fm && (!cJSON_IsNumber(fm) || fm->valueint != fm->valuedouble || fm->valueint < 0 || fm->valueint > 2)) ||
        (fe && !cJSON_IsBool(fe))) {
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"闪光灯警示设置无效\"}");
    }
    if ((tx && (!cJSON_IsNumber(tx) || tx->valueint != tx->valuedouble || !wifi_tx_dbm_valid(tx->valueint))) ||
        (ov && (!cJSON_IsNumber(ov) || ov->valueint != ov->valuedouble ||
                ov->valueint < MIN_OVERVOLTAGE_MV || ov->valueint > MAX_OVERVOLTAGE_MV))) {
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"发射功率档位或过压阈值无效\"}");
    }
    cJSON *it = cJSON_GetObjectItem(root, "current_reversed");
    if (it && (!cJSON_IsBool(it) || (cfg->current_reversed != cJSON_IsTrue(it) &&
        (app_state_get()->heater_on || app_state_get()->duty || heater_is_on())))) {
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"请先停止加热，再切换电流采样方向\"}");
    }
    if (it) cfg->current_reversed = cJSON_IsTrue(it);
    if (ov) cfg->overvoltage_mv = (uint16_t)ov->valueint;
    if (fm) cfg->flash_indicator_mode = (uint8_t)fm->valueint;
    if (fe) cfg->fault_flash_enabled = cJSON_IsTrue(fe);
    if (fe && !cfg->fault_flash_enabled) flashlight_indicator(false);
    if (tx && cfg->wifi_tx_dbm != tx->valueint) {
        cfg->wifi_tx_dbm = (uint8_t)tx->valueint;
        wifi_mgr_apply_tx_power();
    }
    if (auto_heat) cfg->auto_heat = cJSON_IsTrue(auto_heat);
    if (simple_temp) cfg->simple_temp = cJSON_IsTrue(simple_temp);
    for (size_t i = 0; i < sizeof(texts)/sizeof(texts[0]); ++i) {
        cJSON *v = cJSON_GetObjectItem(root, texts[i].key);
        if (v) strlcpy(texts[i].dest, v->valuestring, texts[i].capacity);
    }
    if ((it = cJSON_GetObjectItem(root, "setpoint")) && cJSON_IsNumber(it)) {
        float v = (float)it->valuedouble;
        if (v < cfg->min_temp) v = cfg->min_temp;
        if (v > cfg->max_temp) v = cfg->max_temp;
        cfg->setpoint_c = v;
        app_state_get()->setpoint_c = v;
    }
    if ((it = cJSON_GetObjectItem(root, "mode")) && cJSON_IsNumber(it)) cfg->mode = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "hysteresis")) && cJSON_IsNumber(it)) cfg->hysteresis_c = (float)it->valuedouble;
    if ((it = cJSON_GetObjectItem(root, "temp_offset")) && cJSON_IsNumber(it)) {
        float v = (float)it->valuedouble;
        if (v < -10.0f) v = -10.0f;
        if (v > 10.0f) v = 10.0f;
        cfg->temp_offset_c = v;
    }
    if ((it = cJSON_GetObjectItem(root, "voltage_offset")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < -1000) v = -1000;
        if (v > 1000) v = 1000;
        cfg->voltage_offset_mv = v;
    }
    if ((it = cJSON_GetObjectItem(root, "current_offset_ma")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < -2000) v = -2000;
        if (v > 2000) v = 2000;
        cfg->current_offset_ma = v;
    }
    if ((it = cJSON_GetObjectItem(root, "timer_min")) && cJSON_IsNumber(it)) cfg->timer_min = (uint16_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "power_limit_w")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 0) v = 0;
        if (v > 30) v = 30;
        cfg->power_limit_w = (uint8_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "max_temp")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 30) v = 30;
        if (v > 55) v = 55;
        cfg->max_temp = (int16_t)v;
        if (cfg->setpoint_c > (float)cfg->max_temp) cfg->setpoint_c = (float)cfg->max_temp;
    }
    if ((it = cJSON_GetObjectItem(root, "timer_action")) && cJSON_IsNumber(it)) {
        cfg->timer_action = it->valueint ? 1 : 0;
    }
    if ((it = cJSON_GetObjectItem(root, "low_stop_mv")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < MIN_SHUTDOWN_MV) v = MIN_SHUTDOWN_MV;
        if (v > 7500) v = 7500;
        cfg->low_stop_mv = (uint16_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "low_lock_mv")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < MIN_SHUTDOWN_MV) v = MIN_SHUTDOWN_MV;
        if (v > 7500) v = 7500;
        cfg->low_lock_mv = (uint16_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "shutdown_mv")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < MIN_SHUTDOWN_MV) v = MIN_SHUTDOWN_MV;
        if (v > 7000) v = 7000;
        cfg->shutdown_mv = (uint16_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "allow_charge_heat")) && cJSON_IsBool(it)) {
        cfg->allow_charge_heat = cJSON_IsTrue(it);
    }
    if ((it = cJSON_GetObjectItem(root, "direct_mode")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 0 || v > 2) v = 0;
        cfg->direct_mode = (uint8_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "direct_charge_w")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 1) v = 1;
        if (v > 15) v = 15;
        cfg->direct_charge_w = (uint8_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "reserve_min")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 0) v = 0;
        if (v > 600) v = 600;
        cfg->reserve_min = (uint16_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "batt_capacity_mah")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 1000) v = 1000;
        if (v > 20000) v = 20000;
        cfg->batt_capacity_mah = (uint16_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "ds18b20_level")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 1) v = 1;
        if (v > 10) v = 10;
        cfg->ds18b20_level = (uint8_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "heater_sens")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 1) v = 1;
        if (v > 10) v = 10;
        cfg->heater_sens = (uint8_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "batt_max_c")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < -15) v = -15;
        if (v > 50) v = 50;
        cfg->batt_max_c = (int16_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "chip_max_c")) && cJSON_IsNumber(it)) {
        int v = it->valueint;
        if (v < 40) v = 40;
        if (v > 100) v = 100;
        cfg->chip_max_c = (int16_t)v;
    }
    if ((it = cJSON_GetObjectItem(root, "screen_off")) && cJSON_IsNumber(it)) cfg->screen_off_s = (uint16_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "rotate")) && cJSON_IsBool(it)) cfg->rotate180 = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(root, "contrast")) && cJSON_IsNumber(it)) cfg->contrast = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "report_s")) && cJSON_IsNumber(it)) cfg->report_s = (uint16_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "min_temp")) && cJSON_IsNumber(it)) cfg->min_temp = (int16_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "step_temp")) && cJSON_IsNumber(it)) cfg->step_temp = (int16_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "debug_mode")) && cJSON_IsBool(it)) cfg->debug_mode = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(root, "pin_enabled")) && cJSON_IsBool(it)) cfg->pin_enabled = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(root, "theme")) && cJSON_IsNumber(it)) cfg->theme = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "pin")) && cJSON_IsString(it)) strlcpy(cfg->pin, it->valuestring, sizeof(cfg->pin));
    if ((it = cJSON_GetObjectItem(root, "uapi_key")) && cJSON_IsString(it)) {
        strlcpy(cfg->uapi_key, it->valuestring, sizeof(cfg->uapi_key));
        weather_request_now();
    }
    if ((it = cJSON_GetObjectItem(root, "weather_city")) && cJSON_IsString(it)) {
        strlcpy(cfg->weather_city, it->valuestring, sizeof(cfg->weather_city));
        weather_request_now();
    }
    if ((it = cJSON_GetObjectItem(root, "wifi_enabled")) && cJSON_IsBool(it)) {
        bool en = cJSON_IsTrue(it);
        if (en != cfg->wifi_enabled) {
            cfg->wifi_enabled = en;
            if (en) wifi_mgr_enable_sta(); else wifi_mgr_disable_sta();
        }
    }
    if ((it = cJSON_GetObjectItem(root, "web_enabled")) && cJSON_IsBool(it)) {
        cfg->web_enabled = cJSON_IsTrue(it);
        web_server_set_enabled(cfg->web_enabled);
        if (cfg->web_enabled && !app_state_get()->wifi_connected) {
            wifi_mgr_enter_provisioning();
        }
    }
    if (cfg->min_temp < 0 || cfg->min_temp >= cfg->max_temp) cfg->min_temp = 0;
    if (cfg->step_temp <= 0) cfg->step_temp = 1;
    if (cfg->hysteresis_c < 0.1f) cfg->hysteresis_c = 0.1f;
    if (cfg->hysteresis_c > 3.0f) cfg->hysteresis_c = 3.0f;
    if (cfg->setpoint_c < cfg->min_temp) cfg->setpoint_c = cfg->min_temp;
    if (cfg->setpoint_c > cfg->max_temp) cfg->setpoint_c = cfg->max_temp;
    if (cfg->mode > CTRL_PID) cfg->mode = CTRL_HYSTERESIS;
    ui_set_contrast(cfg->contrast);
    ui_set_rotation(cfg->rotate180);
    config_save();
    ESP_LOGI(TAG, "配置已更新：设定=%.1f 模式=%d 定时=%d 网页=%d", cfg->setpoint_c,
             cfg->mode, cfg->timer_min, cfg->web_enabled ? 1 : 0);
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t target_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    cJSON *it = cJSON_GetObjectItem(root, "celsius");
    if (cJSON_IsNumber(it)) {
        float v = (float)it->valuedouble;
        config_t *cfg = config_get();
        if (v < cfg->min_temp) v = cfg->min_temp;
        if (v > cfg->max_temp) v = cfg->max_temp;
        cfg->setpoint_c = v;
        app_state_get()->setpoint_c = v;
        config_save();
        ui_toast("温度已更新");
    }
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t mode_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    cJSON *it = cJSON_GetObjectItem(root, "mode");
    if (cJSON_IsString(it)) {
        const char *m = it->valuestring;
        config_t *cfg = config_get();
        if (strcmp(m, "realtime") == 0) cfg->mode = CTRL_REALTIME;
        else if (strcmp(m, "hysteresis") == 0) cfg->mode = CTRL_HYSTERESIS;
        else if (strcmp(m, "pid") == 0) cfg->mode = CTRL_PID;
        app_state_get()->mode = (ctrl_mode_t)cfg->mode;
        config_save();
    }
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t heater_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    cJSON *it = cJSON_GetObjectItem(root, "on");
    if (cJSON_IsBool(it)) {
        app_state_t *st = app_state_get();
        config_t *cfg = config_get();
        if (cJSON_IsTrue(it) && st->charging && !cfg->allow_charge_heat) {
            cJSON_Delete(root);
            cJSON *resp = cJSON_CreateObject();
            cJSON_AddBoolToObject(resp, "ok", false);
            cJSON_AddStringToObject(resp, "error", "充电中无法加热，请断开充电");
            return send_json(req, resp);
        }
        st->heater_on = cJSON_IsTrue(it);
        st->timer_active = st->heater_on && cfg->timer_min > 0;
        if (st->timer_active) {
            st->timer_end_ms = (uint32_t)(esp_timer_get_time() / 1000) + (uint32_t)cfg->timer_min * 60000U;
        }
    }
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t timer_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    config_t *cfg = config_get();
    app_state_t *st = app_state_get();
    cJSON *cancel = cJSON_GetObjectItem(root, "cancel");
    if (cJSON_IsBool(cancel) && cJSON_IsTrue(cancel)) {
        st->timer_active = false;
    } else {
        cJSON *m = cJSON_GetObjectItem(root, "minutes");
        if (cJSON_IsNumber(m)) {
            int minutes = m->valueint;
            if (minutes < 0) minutes = 0;
            if (minutes > 600) minutes = 600;
            cfg->timer_min = (uint16_t)minutes;
            st->timer_min = (uint16_t)minutes;
            if (minutes > 0) {
                st->timer_active = true;
                st->timer_end_ms = (uint32_t)(esp_timer_get_time() / 1000) +
                                   (uint32_t)minutes * 60000U;
            } else {
                st->timer_active = false;
            }
            config_save();
        }
    }
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t history_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    history_sample_t *samples = malloc(HIST_POINTS * sizeof(*samples));
    if (!samples) return httpd_resp_send_500(req);
    size_t count = app_state_history(samples);
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    char query[32];
    bool detail = httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
                  strcmp(query, "detail=1") == 0;
    no_cache(req);
    httpd_resp_set_type(req, "application/json");
    /* 秒前、温度、净功率。下载时追加电压、电流、占空比、电池温度。 */
    char buf[1024] = "{\"ok\":true,\"window_s\":1800,\"step_s\":5,\"data\":[";
    size_t used = strlen(buf);
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < count; ++i) {
        if (sizeof(buf) - used < 128) {
            err = httpd_resp_send_chunk(req, buf, used);
            if (err != ESP_OK) break;
            used = 0;
        }
        const history_sample_t *p = &samples[i];
        char t[16] = "null", w[16] = "null", extra[72] = "";
        if (p->temp_centi != INT16_MIN) snprintf(t, sizeof(t), "%.2f", p->temp_centi / 100.0);
        if (p->mv) snprintf(w, sizeof(w), "%.2f", p->power_centi / 100.0);
        if (detail) {
            char vi[32] = "null,null", bt[16] = "null";
            if (p->mv) snprintf(vi, sizeof(vi), "%.3f,%.3f", p->mv / 1000.0, p->ma / 1000.0);
            if (p->batt_centi != INT16_MIN) snprintf(bt, sizeof(bt), "%.2f", p->batt_centi / 100.0);
            snprintf(extra, sizeof(extra), ",%s,%u,%s", vi, p->duty, bt);
        }
        int n = snprintf(buf + used, sizeof(buf) - used, "%s[%lu,%s,%s%s]", i ? "," : "",
                         (unsigned long)((now - p->ms) / 1000U), t, w, extra);
        if (n < 0 || (size_t)n >= sizeof(buf) - used) { err = ESP_FAIL; break; }
        used += n;
    }
    free(samples);
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, buf, used);
    if (err == ESP_OK) err = httpd_resp_sendstr_chunk(req, "]}");
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, NULL, 0);
    return err;
}

static esp_err_t faults_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    int n = fault_log_count();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    cJSON_AddNumberToObject(d, "count", n);
    cJSON *arr = cJSON_AddArrayToObject(d, "items");
    for (int i = 0; i < n; i++) {
        fault_log_entry_t e;
        if (!fault_log_get(i, &e)) continue;
        cJSON *it = cJSON_CreateObject();
        cJSON_AddStringToObject(it, "code", e.code);
        cJSON_AddStringToObject(it, "title", e.title);
        cJSON_AddStringToObject(it, "detail", e.detail);
        char tbuf[24] = "--";
        if (e.epoch > 1700000000LL) {
            time_t t = (time_t)e.epoch;
            struct tm tmv;
            localtime_r(&t, &tmv);
            strftime(tbuf, sizeof(tbuf), "%m-%d %H:%M", &tmv);
        }
        cJSON_AddStringToObject(it, "time", tbuf);
        cJSON_AddNumberToObject(it, "timestamp", (double)e.epoch);
        cJSON_AddNumberToObject(it, "uptime", e.uptime_s);
        cJSON_AddItemToArray(arr, it);
    }
    return send_json(req, root);
}

static esp_err_t resets_clear_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    reset_log_clear();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    return send_json(req, root);
}

static esp_err_t resets_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    int n = reset_log_count();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    cJSON_AddNumberToObject(d, "count", n);
    cJSON *arr = cJSON_AddArrayToObject(d, "items");
    for (int i = 0; i < n; i++) {
        uint8_t code = 0;
        if (!reset_log_get(i, &code)) continue;
        cJSON *it = cJSON_CreateObject();
        cJSON_AddNumberToObject(it, "code", code);
        cJSON_AddStringToObject(it, "name", reset_log_reason_name(code));
        cJSON_AddItemToArray(arr, it);
    }
    return send_json(req, root);
}

static esp_err_t faults_clear_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    fault_log_clear();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    return send_json(req, root);
}

static esp_err_t wifi_scan_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const size_t data_len = 8192;
    char *buf = malloc(data_len);
    if (!buf) return httpd_resp_send_500(req);
    int found = wifi_mgr_scan(buf, data_len);
    httpd_resp_set_type(req, "application/json");
    if (found < 0) {
        const char *message = "WiFi 扫描失败，请稍后重试";
        if (found == -2) message = "低电压保护中，网络已暂停";
        else if (found == -3) message = "网络模块尚未就绪";
        else if (found == -4) message = "正在扫描，请稍后再试";
        else if (found == -5) message = "扫描启动失败，请稍后重试";
        else if (found == -6) message = "扫描结果读取失败，请重试";
        char *err_json = malloc(256);
        if (!err_json) { free(buf); return httpd_resp_send_500(req); }
        snprintf(err_json, 256, "{\"ok\":false,\"error\":\"%s\"}", message);
        esp_err_t err = httpd_resp_sendstr(req, err_json);
        free(err_json);
        free(buf);
        return err;
    }
    size_t out_len = data_len + 64;
    char *out = malloc(out_len);
    if (!out) { free(buf); return httpd_resp_send_500(req); }
    snprintf(out, out_len, "{\"ok\":true,\"data\":%s,\"count\":%d}", buf, found);
    esp_err_t err = httpd_resp_sendstr(req, out);
    free(buf);
    free(out);
    return err;
}


static esp_err_t wifi_profiles_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char ssids[4][33];
    int n = wifi_mgr_profiles(ssids, 4);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    cJSON_AddNumberToObject(d, "count", n);
    cJSON_AddStringToObject(d, "current", config_get()->ssid);
    cJSON *arr = cJSON_AddArrayToObject(d, "items");
    for (int i = 0; i < n; i++) {
        cJSON *it = cJSON_CreateObject();
        cJSON_AddStringToObject(it, "ssid", ssids[i]);
        cJSON_AddBoolToObject(it, "current", strcmp(ssids[i], config_get()->ssid) == 0);
        cJSON_AddItemToArray(arr, it);
    }
    return send_json(req, root);
}

static esp_err_t wifi_profile_delete_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    cJSON *it = root ? cJSON_GetObjectItem(root, "ssid") : NULL;
    bool ok = cJSON_IsString(it) && wifi_mgr_forget_ssid(it->valuestring);
    if (root) cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", ok);
    return send_json(req, resp);
}

static esp_err_t wifi_connect_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    cJSON *ssid = cJSON_GetObjectItem(root, "ssid");
    cJSON *pass = cJSON_GetObjectItem(root, "password");
    bool ok = false;
    if (cJSON_IsString(ssid)) {
        ok = wifi_mgr_connect(ssid->valuestring, cJSON_IsString(pass) ? pass->valuestring : "");
    }
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", ok);
    return send_json(req, resp);
}

static esp_err_t wifi_forget_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    wifi_mgr_forget();
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t cloud_get_handler(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    app_state_t *st = app_state_get();
    config_t *cfg = config_get();
    cJSON_AddNumberToObject(d, "state", st->cloud_state);
    cJSON_AddStringToObject(d, "text", cloud_text(st->cloud_state));
    cJSON_AddStringToObject(d, "uuid", st->uuid);
    cJSON_AddNumberToObject(d, "protocol", cfg->cloud_protocol);
    cJSON_AddBoolToObject(d, "has_key", cfg->api_key[0] != '\0');
    cJSON_AddBoolToObject(d, "has_token", cfg->enroll_token[0] != '\0');
    cJSON_AddStringToObject(d, "message", st->cloud_msg);
    return send_json(req, root);
}

static esp_err_t cloud_config_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[512];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    config_t *cfg = config_get();
    cJSON *it;
    if ((it = cJSON_GetObjectItem(root, "protocol")) && cJSON_IsNumber(it)) cfg->cloud_protocol = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(root, "api_key")) && cJSON_IsString(it)) strlcpy(cfg->api_key, it->valuestring, sizeof(cfg->api_key));
    if ((it = cJSON_GetObjectItem(root, "enroll_token")) && cJSON_IsString(it)) strlcpy(cfg->enroll_token, it->valuestring, sizeof(cfg->enroll_token));
    config_save();
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t cloud_action_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    cJSON *it = cJSON_GetObjectItem(root, "action");
    if (cJSON_IsString(it)) {
        cloud_action(it->valuestring);
    }
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t ap_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    bool en = true;
    if (root) {
        cJSON *it = cJSON_GetObjectItem(root, "enabled");
        if (cJSON_IsBool(it)) en = cJSON_IsTrue(it);
        cJSON_Delete(root);
    }
    if (en) wifi_mgr_enter_provisioning();
    else wifi_mgr_exit_provisioning();
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    return send_json(req, resp);
}

static esp_err_t ota_reject(httpd_req_t *req, const char *msg)
{
    char body[160];
    snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", msg);
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

/* 只扫描 WZ-HW- 前缀，避免把其他板型的完整 tag 编进每个固件。 */
static int ota_scan_tag(const uint8_t *buf, size_t len)
{
    /* 不把 "WZ-HW-" 作为连续字符串放进固件，避免扫描到扫描器自身。 */
    const size_t plen = 6;
    bool own = false;
    for (size_t p = 0; p + plen < len; p++) {
        if (!(buf[p] == 'W' && buf[p + 1] == 'Z' && buf[p + 2] == '-' &&
              buf[p + 3] == 'H' && buf[p + 4] == 'W' && buf[p + 5] == '-')) {
            continue;
        }
        char tag[24];
        size_t n = 0;
        for (size_t q = p; q < len && n < sizeof(tag) - 1; q++) {
            char c = (char)buf[q];
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '.')) break;
            tag[n++] = c;
        }
        tag[n] = '\0';
        /* 分块末尾可能仅收到部分标记，在下一块与 carry 合并后再判定。 */
        if (n <= plen || (p + n == len && n < sizeof(tag) - 1)) continue;
        if (strcmp(tag, BOARD_OTA_TAG) != 0) return -1;
        own = true;
    }
    return own ? 1 : 0;
}

typedef struct {
    esp_image_header_t image;
    esp_image_segment_header_t segment;
    esp_app_desc_t app;
} ota_prefix_t;
_Static_assert(sizeof(ota_prefix_t) == 288, "Unexpected ESP image layout");

static bool ota_read_exact(httpd_req_t *req, void *out, size_t len)
{
    char *dst = out;
    int64_t last = esp_timer_get_time();
    while (len) {
        int n = httpd_req_recv(req, dst, len);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && esp_timer_get_time() - last < 10000000LL) continue;
        if (n <= 0) return false;
        last = esp_timer_get_time();
        dst += n;
        len -= n;
    }
    return true;
}

/* 仅接受本工程的应用或从地址 0 合并、分区表与当前设备一致的完整镜像。
   先验证再擦除备用分区。引导、NVS、分区表、otadata 均不交给 esp_ota_write。 */
static bool ota_read_prefix(httpd_req_t *req, ota_prefix_t *head, size_t *app_len, size_t capacity)
{
    const esp_partition_t *first = esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                                                            ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
    if (!first || req->content_len < sizeof(*head) || req->content_len > first->address + capacity ||
        !ota_read_exact(req, head, sizeof(*head)) || head->image.magic != ESP_IMAGE_HEADER_MAGIC ||
        head->image.chip_id != ESP_CHIP_ID_ESP32C3) return false;
    *app_len = req->content_len;
    if (head->app.magic_word != ESP_APP_DESC_MAGIC_WORD) {
        if (*app_len < first->address + sizeof(*head) ||
            first->address < ESP_PARTITION_TABLE_OFFSET + ESP_PARTITION_TABLE_MAX_LEN) return false;
        uint8_t input[512], local[512];
        for (size_t pos = sizeof(*head); pos < first->address;) {
            size_t end = pos < ESP_PARTITION_TABLE_OFFSET ? ESP_PARTITION_TABLE_OFFSET : first->address;
            size_t n = end - pos < sizeof(input) ? end - pos : sizeof(input);
            if (!ota_read_exact(req, input, n)) return false;
            if (pos >= ESP_PARTITION_TABLE_OFFSET && pos < ESP_PARTITION_TABLE_OFFSET + ESP_PARTITION_TABLE_MAX_LEN) {
                if (esp_flash_read(NULL, local, pos, n) != ESP_OK || memcmp(input, local, n)) return false;
            }
            pos += n;
        }
        *app_len -= first->address;
        if (!ota_read_exact(req, head, sizeof(*head))) return false;
    }
    return *app_len <= capacity && head->image.magic == ESP_IMAGE_HEADER_MAGIC &&
           head->image.chip_id == ESP_CHIP_ID_ESP32C3 && head->app.magic_word == ESP_APP_DESC_MAGIC_WORD &&
           strncmp(head->app.project_name, esp_app_get_description()->project_name, sizeof(head->app.project_name)) == 0;
}

static esp_err_t ota_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    stop_heater_before_restart();
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) return httpd_resp_send_500(req);
    if (app_state_get()->network_paused) return ota_reject(req, "低电禁止升级");
    ota_prefix_t head;
    size_t app_len;
    if (!ota_read_prefix(req, &head, &app_len, part->size)) {
        return ota_reject(req, "固件不完整，或芯片、工程、分区布局不匹配");
    }
    esp_ota_handle_t handle;
    if (esp_ota_begin(part, app_len, &handle) != ESP_OK) return httpd_resp_send_500(req);
    if (esp_ota_write(handle, &head, sizeof(head)) != ESP_OK) {
        esp_ota_abort(handle);
        return httpd_resp_send_500(req);
    }
    int total = sizeof(head);
    int remaining = app_len - sizeof(head);
    char buf[1024];
    char carry[64];
    size_t carry_len = 0;
    bool tag_ok = false;
    while (remaining > 0) {
        size_t n = remaining > (int)sizeof(buf) ? sizeof(buf) : (size_t)remaining;
        if (app_state_get()->network_paused || !ota_read_exact(req, buf, n)) {
            esp_ota_abort(handle);
            return ota_reject(req, "低电或传输中断，已停止升级");
        }
        if (esp_ota_write(handle, buf, n) != ESP_OK) {
            esp_ota_abort(handle);
            return httpd_resp_send_500(req);
        }

        /* 流式扫描板型标记；标记可能跨两个接收块。 */
        if (!tag_ok) {
            uint8_t scan[sizeof(carry) + sizeof(buf)];
            memcpy(scan, carry, carry_len);
            memcpy(scan + carry_len, buf, n);
            size_t scan_len = carry_len + (size_t)n;
            int tag_rc = ota_scan_tag((const uint8_t *)scan, scan_len);
            if (tag_rc < 0) {
                esp_ota_abort(handle);
                return ota_reject(req, "固件板型不匹配：这是另一版 PCB 的固件");
            }
            if (tag_rc > 0) {
                tag_ok = true;
            } else {
                carry_len = scan_len > sizeof(carry) - 1 ? sizeof(carry) - 1 : scan_len;
                memcpy(carry, scan + scan_len - carry_len, carry_len);
            }
        }

        total += n;
        remaining -= n;
    }

    if (!tag_ok) {
        esp_ota_abort(handle);
        return ota_reject(req, "固件缺少板型标识，已拒绝升级");
    }

    esp_partition_pos_t pos = { .offset = part->address, .size = part->size };
    esp_image_metadata_t meta;
    if (esp_ota_end(handle) != ESP_OK ||
        esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta) != ESP_OK || meta.image_len != app_len) {
        return ota_reject(req, "应用镜像长度或校验错误，未切换启动分区");
    }
    if (app_state_get()->network_paused) return ota_reject(req, "低电，未切换启动分区");
    if (esp_ota_set_boot_partition(part) != ESP_OK) {
        return httpd_resp_send_500(req);
    }
    ESP_LOGI(TAG, "升级完成：%d 字节", total);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true,\"restart\":true}");
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
    return ESP_OK;
}

static esp_err_t reboot_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    stop_heater_before_restart();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return ESP_OK;
}

static esp_err_t poweroff_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    stop_heater_before_restart();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(300));
    power_off();
    return ESP_OK;
}

static esp_err_t factory_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    stop_heater_before_restart();
    cloud_clear_credentials();
    config_reset_defaults(false);
    fault_log_clear();
    reset_log_clear();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return ESP_OK;
}

static esp_err_t logs_export_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char query[64] = {0}, kind[20] = "system";
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK)
        httpd_query_key_value(query, "kind", kind, sizeof(kind));
    const char *download_name = (strcmp(kind, "runtime") == 0 || strcmp(kind, "fault") == 0) ?
                                "attachment; filename=wangzai-log.csv" :
                                "attachment; filename=wangzai-log.txt";
    httpd_resp_set_hdr(req, "Content-Disposition", download_name);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (strcmp(kind, "runtime") == 0) {
        history_sample_t *samples = malloc(HIST_POINTS * sizeof(*samples));
        if (!samples) return httpd_resp_send_500(req);
        size_t count = app_state_history(samples);
        httpd_resp_set_type(req, "text/csv; charset=utf-8");
        httpd_resp_sendstr_chunk(req, "时间(ms),温度(℃),电池温度(℃),电压(V),电流(A),功率(W),占空比(%)\n");
        char line[180], a[24], b[24], c[24], d[24], e[24];
        for (size_t i = 0; i < count; ++i) {
            history_sample_t *p = &samples[i];
            if (p->temp_centi == INT16_MIN) a[0] = 0; else snprintf(a, sizeof(a), "%.2f", p->temp_centi / 100.0);
            if (p->batt_centi == INT16_MIN) b[0] = 0; else snprintf(b, sizeof(b), "%.2f", p->batt_centi / 100.0);
            if (!p->mv) c[0] = d[0] = e[0] = 0;
            else { snprintf(c, sizeof(c), "%.3f", p->mv / 1000.0); snprintf(d, sizeof(d), "%.3f", p->ma / 1000.0); snprintf(e, sizeof(e), "%.2f", p->power_centi / 100.0); }
            int n = snprintf(line, sizeof(line), "%lu,%s,%s,%s,%s,%s,%u\n", (unsigned long)p->ms, a, b, c, d, e, p->duty);
            if (n > 0) httpd_resp_send_chunk(req, line, n);
        }
        free(samples);
    } else if (strcmp(kind, "fault") == 0) {
        httpd_resp_set_type(req, "text/csv; charset=utf-8");
        httpd_resp_sendstr_chunk(req, "时间,故障代码,故障标题,详情,运行秒数\n");
        char line[320];
        for (int i = 0; i < fault_log_count(); ++i) {
            fault_log_entry_t f;
            if (!fault_log_get(i, &f)) continue;
            int n = snprintf(line, sizeof(line), "%lld,%s,%s,%s,%lu\n", (long long)f.epoch, f.code, f.title, f.detail, (unsigned long)f.uptime_s);
            if (n > 0) httpd_resp_send_chunk(req, line, n);
        }
    } else if (strcmp(kind, "error") == 0) {
        const size_t cap = 120 * 160 + 1;
        char *all = malloc(cap);
        if (!all) return httpd_resp_send_500(req);
        log_capture_read(all, cap);
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        char *line = all;
        while (line && *line) {
            char *end = strchr(line, '\n');
            if (end) *end = 0;
            if ((line[0] == 'E' || line[0] == 'W') && *line) { httpd_resp_sendstr_chunk(req, line); httpd_resp_sendstr_chunk(req, "\n"); }
            if (!end) break;
            line = end + 1;
        }
        free(all);
    } else {
        const size_t cap = 120 * 160 + 1;
        char *buf = malloc(cap);
        if (!buf) return httpd_resp_send_500(req);
        log_capture_read(buf, cap);
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_send_chunk(req, buf, strlen(buf));
        free(buf);
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t logs_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    const size_t cap = 120 * 160 + 1;
    char *buf = malloc(cap);
    if (!buf) return httpd_resp_send_500(req);
    log_capture_read(buf, cap);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    free(buf);
    return err;
}

static esp_err_t events_get(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    httpd_resp_set_type(req, "text/event-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "Connection", "keep-alive");

    /* 单任务 httpd：限制 SSE 占用时间，避免长时间堵住其他请求 */
    for (int i = 0; i < 3; i++) {
        web_touch();
        cJSON *root = status_json();
        char *out = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        if (!out) break;
        char *frame = malloc(strlen(out) + 16);
        if (!frame) { cJSON_free(out); break; }
        sprintf(frame, "data: %s\n\n", out);
        cJSON_free(out);
        esp_err_t err = httpd_resp_send_chunk(req, frame, HTTPD_RESP_USE_STRLEN);
        free(frame);
        if (err != ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/* ---------------- server ---------------- */

static esp_err_t reserve_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[192];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_sendstr(req, "{\"ok\":false}");
    app_state_t *st = app_state_get();
    config_t *cfg = config_get();
    cJSON *cancel = cJSON_GetObjectItem(root, "cancel");
    bool ok = true;
    const char *why = NULL;
    if (cJSON_IsBool(cancel) && cJSON_IsTrue(cancel)) {
        st->reserve_active = false;
    } else {
        cJSON *m = cJSON_GetObjectItem(root, "minutes");
        int minutes = cJSON_IsNumber(m) ? m->valueint : 0;
        if (minutes < 0) minutes = 0;
        if (minutes > 600) minutes = 600;
        if (st->heater_on) {
            ok = false;
            why = "正在加热，不能预约";
        } else if (st->charging && !cfg->allow_charge_heat) {
            ok = false;
            why = "充电中无法加热，请断开充电";
        } else {
            cfg->reserve_min = (uint16_t)minutes;
            st->reserve_min = (uint16_t)minutes;
            st->reserve_active = minutes > 0;
            st->reserve_end_ms = (uint32_t)(esp_timer_get_time() / 1000) +
                                  (uint32_t)minutes * 60000U;
        }
    }
    cJSON_Delete(root);
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", ok);
    if (why) cJSON_AddStringToObject(resp, "error", why);
    return send_json(req, resp);
}

static esp_err_t flashlight_post(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    char body[256];
    read_body(req, body, sizeof(body));
    cJSON *root = cJSON_Parse(body);
    config_t *cfg = config_get();
    bool on = cfg->flash_on;
    int bright = cfg->flash_bright;
    bool sos = cfg->flash_sos;

    if (root) {
        cJSON *v = cJSON_GetObjectItem(root, "on");
        if (v && cJSON_IsBool(v)) on = cJSON_IsTrue(v);
        v = cJSON_GetObjectItem(root, "brightness");
        if (v && cJSON_IsNumber(v)) bright = v->valueint;
        v = cJSON_GetObjectItem(root, "sos");
        if (v && cJSON_IsBool(v)) sos = cJSON_IsTrue(v);
        cJSON_Delete(root);
    }
    if (bright < 0) bright = 0;
    if (bright > 150) bright = 150;
    flashlight_set(on, (uint8_t)bright, sos);
    config_save();
    return send_json(req, status_json());
}

static httpd_uri_t URIS[] = {
    { .uri = "/", .method = HTTP_GET, .handler = root_get },
    { .uri = "/a/*", .method = HTTP_GET, .handler = asset_get },
    { .uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_get },
    { .uri = "/api/v1/status", .method = HTTP_GET, .handler = status_get },
    { .uri = "/api/v1/config", .method = HTTP_GET, .handler = config_get_handler },
    { .uri = "/api/v1/config", .method = HTTP_PATCH, .handler = config_patch },
    { .uri = "/api/v1/thermal/target", .method = HTTP_POST, .handler = target_post },
    { .uri = "/api/v1/thermal/mode", .method = HTTP_POST, .handler = mode_post },
    { .uri = "/api/v1/heater", .method = HTTP_POST, .handler = heater_post },
    { .uri = "/api/v1/thermal/timer", .method = HTTP_POST, .handler = timer_post },
    { .uri = "/api/v1/thermal/reserve", .method = HTTP_POST, .handler = reserve_post },
    { .uri = "/api/v1/flashlight", .method = HTTP_POST, .handler = flashlight_post },
    { .uri = "/api/v1/history", .method = HTTP_GET, .handler = history_get },
    { .uri = "/api/v1/faults", .method = HTTP_GET, .handler = faults_get },
    { .uri = "/api/v1/faults/clear", .method = HTTP_POST, .handler = faults_clear_post },
    { .uri = "/api/v1/resets", .method = HTTP_GET, .handler = resets_get },
    { .uri = "/api/v1/resets/clear", .method = HTTP_POST, .handler = resets_clear_post },
    { .uri = "/api/v1/wifi/scan", .method = HTTP_GET, .handler = wifi_scan_get },
    { .uri = "/api/v1/wifi/profiles", .method = HTTP_GET, .handler = wifi_profiles_get },
    { .uri = "/api/v1/wifi/connect", .method = HTTP_POST, .handler = wifi_connect_post },
    { .uri = "/api/v1/wifi/forget", .method = HTTP_POST, .handler = wifi_forget_post },
    { .uri = "/api/v1/wifi/profile/delete", .method = HTTP_POST, .handler = wifi_profile_delete_post },
    { .uri = "/api/v1/cloud", .method = HTTP_GET, .handler = cloud_get_handler },
    { .uri = "/api/v1/cloud/config", .method = HTTP_POST, .handler = cloud_config_post },
    { .uri = "/api/v1/cloud/action", .method = HTTP_POST, .handler = cloud_action_post },
    { .uri = "/api/v1/ap", .method = HTTP_POST, .handler = ap_post },
    { .uri = "/api/v1/ota", .method = HTTP_POST, .handler = ota_post },
    { .uri = "/api/v1/system/reboot", .method = HTTP_POST, .handler = reboot_post },
    { .uri = "/api/v1/system/poweroff", .method = HTTP_POST, .handler = poweroff_post },
    { .uri = "/api/v1/system/factory-reset", .method = HTTP_POST, .handler = factory_post },
    { .uri = "/api/v1/logs", .method = HTTP_GET, .handler = logs_get },
    { .uri = "/api/v1/logs/export", .method = HTTP_GET, .handler = logs_export_get },
    { .uri = "/api/v1/events", .method = HTTP_GET, .handler = events_get },
    { .uri = "/*", .method = HTTP_GET, .handler = catch_all },
};

static esp_err_t redirect_404(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    /* AP 配网时把所有未知请求（手机联网探测、厂商探针）导到后台首页 */
    if (app_state_get()->ap_active) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_hdr(req, "Connection", "close");
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_set_status(req, "404 Not Found");
    return httpd_resp_sendstr(req, "not found");
}

static esp_err_t catch_all(httpd_req_t *req)
{
    if (app_state_get()->ap_active) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_hdr(req, "Connection", "close");
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_set_status(req, "404 Not Found");
    return httpd_resp_sendstr(req, "not found");
}

#ifndef CONFIG_WANGZAI_WEB_IDLE_SEC
#define CONFIG_WANGZAI_WEB_IDLE_SEC 60
#endif

static void web_idle_task(void *arg)
{
    (void)arg;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(200));
        wifi_mgr_service_power();
        (void)s_last_activity;
    }
}

static void start_server(void)
{
    if (s_server || app_state_get()->network_paused) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = sizeof(URIS) / sizeof(URIS[0]);
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    cfg.max_open_sockets = 4;
    cfg.recv_wait_timeout = 5;
    cfg.send_wait_timeout = 5;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    ESP_LOGI(TAG, "启动网页服务");
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "网页服务启动失败");
        s_server = NULL;
        return;
    }
    for (size_t i = 0; i < sizeof(URIS) / sizeof(URIS[0]); i++) {
        httpd_register_uri_handler(s_server, &URIS[i]);
    }
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, redirect_404);
    web_touch();
    ESP_LOGW(TAG, "网页后台已开启");
}

static void stop_server(void)
{
    if (!s_server) return;
    httpd_stop(s_server);
    s_server = NULL;
    ESP_LOGW(TAG, "网页后台已关闭");
}

void web_server_init(void)
{
    /* 不在网络栈初始化前启动 httpd；等 STA 拿到 IP 或 AP 起来后再启动 */
    if (!s_idle_started) {
        s_idle_started = true;
        xTaskCreate(web_idle_task, "web_idle", 3072, NULL, 2, NULL);
    }
}

void web_server_start(bool force)
{
    (void)force;
    start_server();
}

void web_server_set_enabled(bool enabled)
{
    if (enabled) {
        if (app_state_get()->wifi_connected || app_state_get()->ap_active) {
            start_server();
        }
    } else if (!wifi_mgr_is_provisioning()) {
        stop_server();
    }
}

void web_server_on_network(bool up)
{
    if (!up || app_state_get()->network_paused) return;
    /* 配网/联网成功后直接启动，避免默认关闭导致浏览器打不开 IP。
       用户仍可在设置页主动关闭。 */
    config_t *cfg = config_get();
    if (!cfg->web_enabled) {
        cfg->web_enabled = true;
        config_save();
    }
    start_server();
}






