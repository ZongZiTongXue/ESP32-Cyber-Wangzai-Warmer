#include "cloud.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/time.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "esp_sntp.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_websocket_client.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_partition.h"
#include "mbedtls/md.h"
#include "nvs.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "board.h"
#include "app_state.h"
#include "config.h"
#include "wifi_mgr.h"
#include "web_server.h"
#include "heater.h"
#include "flashlight.h"
#include "fault_log.h"
#include "reset_log.h"
#include "ui.h"

static const char *TAG = "云端";
static const char *HTTP_BASE = "https://shwssp.xiaozhimcp.top";
static const char *WS_URI = "wss://shwssp.xiaozhimcp.top/xiaozhi/shwssp/device";
static const char *CATEGORY = "暖手宝";
#if CONFIG_IDF_TARGET_ESP32S3
static const char *MODEL = "Mini旺仔智能暖手罐子-S3";
#else
static const char *MODEL = "Mini旺仔智能暖手罐子-C3";
#endif
static const char *HARDWARE_REV = BOARD_HW_VERSION;
#define CLOUD_SCHEMA_VERSION 2

static char s_uuid[16];
static char s_secret[96];
static char s_ticket[256];
static char s_auth[300];
static bool s_network;
static bool s_force;
static bool s_cloud_off;
static volatile bool s_ws_connected;
static volatile bool s_ws_close_req;
static int s_report_seq;
static int s_unauth;

static esp_websocket_client_handle_t s_ws;
static SemaphoreHandle_t s_ws_lock;

static void close_ws(void);

static void ws_lock(void)
{
    if (s_ws_lock) xSemaphoreTake(s_ws_lock, portMAX_DELAY);
}

static void ws_unlock(void)
{
    if (s_ws_lock) xSemaphoreGive(s_ws_lock);
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void set_state(cloud_state_t st, const char *msg)
{
    app_state_t *s = app_state_get();
    s->cloud_state = st;
    if (msg) {
        strlcpy(s->cloud_msg, msg, sizeof(s->cloud_msg));
    }
    ESP_LOGI(TAG, "状态=%d %s", st, msg ? msg : "");
}

static bool time_ready(void)
{
    return time(NULL) > 1700000000;
}

static void ensure_time(void)
{
    if (time_ready()) return;
    wifi_mgr_start_sntp();
    for (int i = 0; i < 40 && !time_ready(); i++) {
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    if (time_ready()) {
        ESP_LOGI(TAG, "时间已同步：%lld", (long long)time(NULL));
    } else {
        ESP_LOGW(TAG, "时间尚未同步");
    }
}

static void random_hex(char *out, int bytes)
{
    static const char *hex = "0123456789abcdef";
    for (int i = 0; i < bytes; i++) {
        uint8_t b = (uint8_t)(esp_random() & 0xFF);
        out[i * 2] = hex[b >> 4];
        out[i * 2 + 1] = hex[b & 0x0F];
    }
    out[bytes * 2] = '\0';
}

static void hmac_hex(const char *key, const char *msg, char *out)
{
    static const char *hex = "0123456789abcdef";
    uint8_t digest[32];
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                    (const uint8_t *)key, strlen(key),
                    (const uint8_t *)msg, strlen(msg), digest);
    for (int i = 0; i < 32; i++) {
        out[i * 2] = hex[digest[i] >> 4];
        out[i * 2 + 1] = hex[digest[i] & 0x0F];
    }
    out[64] = '\0';
}

static void hash_hex(const char *in, char *out)
{
    static const char *hex = "0123456789abcdef";
    uint8_t digest[32];
    mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
               (const uint8_t *)in, strlen(in), digest);
    for (int i = 0; i < 32; i++) {
        out[i * 2] = hex[digest[i] >> 4];
        out[i * 2 + 1] = hex[digest[i] & 0x0F];
    }
    out[64] = '\0';
}

static void load_secret(void)
{
    s_secret[0] = '\0';
    nvs_handle_t h;
    if (nvs_open("cloud", NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_secret);
        if (nvs_get_str(h, "secret", s_secret, &len) != ESP_OK) {
            s_secret[0] = '\0';
        }
        nvs_close(h);
    }
}

static void save_secret(const char *secret)
{
    strlcpy(s_secret, secret, sizeof(s_secret));
    nvs_handle_t h;
    if (nvs_open("cloud", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "secret", s_secret);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void derive_uuid(void)
{
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    int32_t seq = 0;
    nvs_handle_t h;
    if (nvs_open("cloud", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i32(h, "uuid_seq", &seq);
        nvs_close(h);
    }
    char seed[64];
    snprintf(seed, sizeof(seed), "%02X%02X%02X%02X%02X%02X-%ld",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], (long)seq);
    char digest[65];
    hash_hex(seed, digest);
    for (int i = 0; i < 4; i++) {
        char c = digest[i];
        if (c >= 'a' && c <= 'f') c = (char)(c - 'a' + 'A');
        s_uuid[i] = c;
    }
    s_uuid[4] = '\0';
    char full[24];
    snprintf(full, sizeof(full), "NSG-%s", s_uuid);
    strlcpy(s_uuid, full, sizeof(s_uuid));
    strlcpy(app_state_get()->uuid, s_uuid, sizeof(app_state_get()->uuid));
    ESP_LOGI(TAG, "UUID=%s", s_uuid);
}

static void bump_uuid_seq(void)
{
    nvs_handle_t h;
    if (nvs_open("cloud", NVS_READWRITE, &h) == ESP_OK) {
        int32_t seq = 0;
        nvs_get_i32(h, "uuid_seq", &seq);
        nvs_set_i32(h, "uuid_seq", seq + 1);
        nvs_commit(h);
        nvs_close(h);
    }
    derive_uuid();
}

static int http_json(const char *method, const char *path, const char *body,
                     char *resp, size_t resp_len)
{
    char url[192];
    snprintf(url, sizeof(url), "%s%s", HTTP_BASE, path);

    esp_http_client_config_t cfg = {
        .url = url,
        .method = (strcmp(method, "GET") == 0) ? HTTP_METHOD_GET : HTTP_METHOD_POST,
        .timeout_ms = 12000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;

    int status = -1;
    if (body) {
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_http_client_set_post_field(c, body, strlen(body));
    }
    esp_err_t err = esp_http_client_open(c, body ? strlen(body) : 0);
    if (err == ESP_OK) {
        if (body) {
            esp_http_client_write(c, body, strlen(body));
        }
        esp_http_client_fetch_headers(c);
        int n = esp_http_client_read(c, resp, (int)resp_len - 1);
        if (n < 0) n = 0;
        resp[n] = '\0';
        status = esp_http_client_get_status_code(c);
    } else {
        ESP_LOGW(TAG, "HTTP 连接失败：%s", esp_err_to_name(err));
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status;
}

static void add_signed(cJSON *root, const char *key)
{
    time_t ts = time(NULL);
    char nonce[33];
    random_hex(nonce, 16);
    char msg[160];
    snprintf(msg, sizeof(msg), "v1\n%s\n%lld\n%s", s_uuid, (long long)ts, nonce);
    char sig[65];
    hmac_hex(key, msg, sig);
    cJSON_AddStringToObject(root, "uuid", s_uuid);
    cJSON_AddNumberToObject(root, "timestamp", (double)ts);
    cJSON_AddStringToObject(root, "nonce", nonce);
    cJSON_AddStringToObject(root, "signature", sig);
}

static void add_device_info(cJSON *root)
{
    cJSON_AddStringToObject(root, "name", config_get()->device_name);
    cJSON_AddStringToObject(root, "model", MODEL);
    cJSON_AddStringToObject(root, "hardware_revision", HARDWARE_REV);
    cJSON_AddStringToObject(root, "version", esp_app_get_description()->version);
    cJSON_AddStringToObject(root, "build_date", __DATE__);
    cJSON_AddStringToObject(root, "category", CATEGORY);
}

static bool enroll_open(void)
{
    config_t *cfg = config_get();
    if (!cfg->api_key[0]) {
        set_state(CLOUD_OFF, "请填写 API Key");
        return false;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "uuid", s_uuid);
    cJSON_AddStringToObject(root, "api_key", cfg->api_key);
    cJSON_AddStringToObject(root, "name", cfg->device_name);
    cJSON_AddStringToObject(root, "model", MODEL);
    cJSON_AddStringToObject(root, "category", CATEGORY);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    char resp[2048];
    int status = http_json("POST", "/api/device/enroll-with-key", body, resp, sizeof(resp));
    cJSON_free(body);
    if (status == 409) {
        bump_uuid_seq();
        return false;
    }
    if (status < 200 || status >= 300) {
        ESP_LOGW(TAG, "报名 HTTP %d：%s", status, resp);
        set_state(CLOUD_ERROR, "报名失败");
        return false;
    }
    cJSON *r = cJSON_Parse(resp);
    bool ok = false;
    if (r) {
        cJSON *sec = cJSON_GetObjectItem(r, "data");
        cJSON *s = sec ? cJSON_GetObjectItem(sec, "device_secret") : NULL;
        if (cJSON_IsString(s) && s->valuestring[0]) {
            save_secret(s->valuestring);
            ok = true;
        }
        cJSON_Delete(r);
    }
    if (ok) {
        ESP_LOGI(TAG, "开源协议报名成功");
        set_state(CLOUD_WAIT_BIND, "已报名，等待绑定");
    }
    return ok;
}

static bool enroll_official(void)
{
    config_t *cfg = config_get();
    if (!cfg->enroll_token[0]) {
        set_state(CLOUD_OFF, "固件未内置官方口令");
        return false;
    }

    cJSON *root = cJSON_CreateObject();
    add_signed(root, cfg->enroll_token);
    add_device_info(root);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    char resp[2048];
    int status = http_json("POST", "/api/device/enroll", body, resp, sizeof(resp));
    cJSON_free(body);
    if (status == 409) {
        bump_uuid_seq();
        return false;
    }
    if (status < 200 || status >= 300) {
        ESP_LOGW(TAG, "官方报名 HTTP %d：%s", status, resp);
        set_state(CLOUD_ERROR, "报名失败");
        return false;
    }

    set_state(CLOUD_WAIT_APPROVAL, "等待后台签发");
    for (int i = 0; i < 24 && s_network; i++) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        char path[128];
        snprintf(path, sizeof(path), "/api/device/enroll/status?uuid=%s", s_uuid);
        char st[1024];
        int sc = http_json("GET", path, NULL, st, sizeof(st));
        if (sc == 200) {
            cJSON *r = cJSON_Parse(st);
            if (r) {
                cJSON *status_item = cJSON_GetObjectItem(r, "status");
                if (cJSON_IsString(status_item) && strcmp(status_item->valuestring, "approved") == 0) {
                    cJSON_Delete(r);
                    cJSON *claim = cJSON_CreateObject();
                    add_signed(claim, cfg->enroll_token);
                    char *cb = cJSON_PrintUnformatted(claim);
                    cJSON_Delete(claim);
                    char cr[2048];
                    int cs = http_json("POST", "/api/device/enroll/claim", cb, cr, sizeof(cr));
                    cJSON_free(cb);
                    if (cs >= 200 && cs < 300) {
                        cJSON *cj = cJSON_Parse(cr);
                        if (cj) {
                            cJSON *s = cJSON_GetObjectItem(cj, "device_secret");
                            if (cJSON_IsString(s) && s->valuestring[0]) {
                                save_secret(s->valuestring);
                                cJSON_Delete(cj);
                                set_state(CLOUD_WAIT_BIND, "已签发，等待绑定");
                                return true;
                            }
                            cJSON_Delete(cj);
                        }
                    }
                    set_state(CLOUD_ERROR, "领取密钥失败");
                    return false;
                }
                if (cJSON_IsString(status_item) && strcmp(status_item->valuestring, "rejected") == 0) {
                    cJSON_Delete(r);
                    set_state(CLOUD_ERROR, "后台已驳回");
                    return false;
                }
                cJSON_Delete(r);
            }
        }
    }
    set_state(CLOUD_WAIT_APPROVAL, "等待后台签发");
    return false;
}

static int register_device(void)
{
    cJSON *root = cJSON_CreateObject();
    add_signed(root, s_secret);
    add_device_info(root);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    char resp[2048];
    int status = http_json("POST", "/api/device/register", body, resp, sizeof(resp));
    cJSON_free(body);
    if (status < 200 || status >= 300) {
        ESP_LOGW(TAG, "注册 HTTP %d：%s", status, resp);
        return -1;
    }

    int code = 0;
    cJSON *r = cJSON_Parse(resp);
    if (!r) return -1;
    cJSON *c = cJSON_GetObjectItem(r, "code");
    if (cJSON_IsNumber(c)) code = c->valueint;
    if (code == 1003) {
        cJSON *data = cJSON_GetObjectItem(r, "data");
        cJSON *t = data ? cJSON_GetObjectItem(data, "ws_ticket") : NULL;
        if (cJSON_IsString(t)) {
            strlcpy(s_ticket, t->valuestring, sizeof(s_ticket));
            ESP_LOGI(TAG, "已获取长连接票据");
        } else {
            code = -1;
        }
    }
    cJSON_Delete(r);
    return code;
}

static void ws_send_text(const char *text)
{
    ws_lock();
    if (s_ws && s_ws_connected) {
        esp_websocket_client_send_text(s_ws, text, strlen(text), pdMS_TO_TICKS(3000));
    }
    ws_unlock();
}

static void send_ack_payload(const char *msg_id, const char *command, const char *result,
                             const char *detail, cJSON *payload)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "ack");
    cJSON_AddStringToObject(root, "msg_id", msg_id);
    cJSON_AddStringToObject(root, "device_id", s_uuid);
    cJSON_AddNumberToObject(root, "ts", (double)time(NULL) * 1000.0);
    cJSON_AddNumberToObject(root, "schema_version", CLOUD_SCHEMA_VERSION);
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    cJSON_AddStringToObject(d, "command", command);
    cJSON_AddStringToObject(d, "result", result);
    cJSON_AddStringToObject(d, "detail", detail);
    if (payload) cJSON_AddItemToObject(d, "payload", payload);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (out) {
        ws_send_text(out);
        cJSON_free(out);
    }
}

static void send_ack(const char *msg_id, const char *command, const char *result, const char *detail)
{
    send_ack_payload(msg_id, command, result, detail, NULL);
}

static const char *mode_text(uint8_t mode)
{
    return mode == CTRL_REALTIME ? "realtime" : (mode == CTRL_PID ? "pid" : "hysteresis");
}

static const char *cloud_state_label(cloud_state_t s)
{
    switch (s) {
    case CLOUD_OFF: return "未配置";
    case CLOUD_OPEN: return "接入中";
    case CLOUD_OFFICIAL: return "待接入";
    case CLOUD_ENROLLING: return "报名中";
    case CLOUD_WAIT_APPROVAL: return "等待审批";
    case CLOUD_WAIT_BIND: return "等待绑定";
    case CLOUD_ONLINE: return "在线";
    case CLOUD_ERROR: return "连接异常";
    default: return "未知";
    }
}

static cJSON *config_public_json(void)
{
    config_t *cfg = config_get();
    cJSON *c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "device_name", cfg->device_name);
    cJSON_AddNumberToObject(c, "setpoint", cfg->setpoint_c);
    cJSON_AddNumberToObject(c, "mode", cfg->mode);
    cJSON_AddStringToObject(c, "mode_name", mode_text(cfg->mode));
    cJSON_AddNumberToObject(c, "hysteresis", cfg->hysteresis_c);
    cJSON_AddNumberToObject(c, "temp_offset", cfg->temp_offset_c);
    cJSON_AddNumberToObject(c, "voltage_offset", cfg->voltage_offset_mv);
    cJSON_AddNumberToObject(c, "current_offset_ma", cfg->current_offset_ma);
    cJSON_AddNumberToObject(c, "timer_min", cfg->timer_min);
    cJSON_AddNumberToObject(c, "power_limit_w", cfg->power_limit_w);
    cJSON_AddNumberToObject(c, "wifi_tx_dbm", cfg->wifi_tx_dbm);
    cJSON_AddNumberToObject(c, "overvoltage_mv", cfg->overvoltage_mv);
    cJSON_AddNumberToObject(c, "batt_max_c", cfg->batt_max_c);
    cJSON_AddNumberToObject(c, "screen_off_s", cfg->screen_off_s);
    cJSON_AddBoolToObject(c, "rotate180", cfg->rotate180);
    cJSON_AddNumberToObject(c, "contrast", cfg->contrast);
    cJSON_AddBoolToObject(c, "web_enabled", cfg->web_enabled);
    cJSON_AddBoolToObject(c, "wifi_enabled", cfg->wifi_enabled);
    cJSON_AddStringToObject(c, "ssid", cfg->ssid);
    cJSON_AddNumberToObject(c, "cloud_protocol", cfg->cloud_protocol);
    cJSON_AddNumberToObject(c, "report_s", cfg->report_s);
    cJSON_AddNumberToObject(c, "min_temp", cfg->min_temp);
    cJSON_AddBoolToObject(c, "current_reversed", cfg->current_reversed);
    cJSON_AddNumberToObject(c, "max_temp", cfg->max_temp);
    cJSON_AddNumberToObject(c, "step_temp", cfg->step_temp);
    cJSON_AddBoolToObject(c, "pin_enabled", cfg->pin_enabled);
    cJSON_AddNumberToObject(c, "theme", cfg->theme);
    cJSON_AddBoolToObject(c, "flash_on", cfg->flash_on);
    cJSON_AddNumberToObject(c, "flash_bright", cfg->flash_bright);
    cJSON_AddBoolToObject(c, "flash_sos", cfg->flash_sos);
    cJSON_AddBoolToObject(c, "has_api_key", cfg->api_key[0] != '\0');
    cJSON_AddBoolToObject(c, "has_enroll_token", cfg->enroll_token[0] != '\0');
    return c;
}

static cJSON *fault_history_json(void)
{
    cJSON *p = cJSON_CreateObject();
    int n = fault_log_count();
    cJSON_AddNumberToObject(p, "count", n);
    cJSON *arr = cJSON_AddArrayToObject(p, "items");
    for (int i = 0; i < n; i++) {
        fault_log_entry_t e;
        if (!fault_log_get(i, &e)) continue;
        cJSON *it = cJSON_CreateObject();
        cJSON_AddStringToObject(it, "code", e.code);
        cJSON_AddStringToObject(it, "title", e.title);
        cJSON_AddStringToObject(it, "detail", e.detail);
        cJSON_AddNumberToObject(it, "timestamp", (double)e.epoch);
        cJSON_AddNumberToObject(it, "uptime_s", e.uptime_s);
        cJSON_AddItemToArray(arr, it);
    }
    return p;
}

static cJSON *reset_history_json(void)
{
    cJSON *p = cJSON_CreateObject();
    int n = reset_log_count();
    cJSON_AddNumberToObject(p, "count", n);
    cJSON *arr = cJSON_AddArrayToObject(p, "items");
    for (int i = 0; i < n; i++) {
        uint8_t code = 0;
        if (!reset_log_get(i, &code)) continue;
        cJSON *it = cJSON_CreateObject();
        cJSON_AddNumberToObject(it, "code", code);
        cJSON_AddStringToObject(it, "name", reset_log_reason_name(code));
        cJSON_AddItemToArray(arr, it);
    }
    return p;
}

static void storage_usage(uint32_t *used, uint32_t *total)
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

static const char *state_name(void)
{
    app_state_t *st = app_state_get();
    if (st->battery_shutdown) return "shutdown";
    if (st->fault[0]) return "fault";
    if (st->battery_critical) return "critical";
    if (st->battery_low) return "low_battery";
    if (st->duty > 0) return st->temp_ok && st->temp_c >= st->setpoint_c ? "holding" : "heating";
    if (st->heater_on) {
        /* 到温后 PWM 会降为 0，但用户请求仍然开着，应显示保温而不是待机 */
        if (st->temp_ok && st->temp_c >= st->setpoint_c - 0.2f) return "holding";
        return "ready";
    }
    return "idle";
}

static void send_report(void)
{
    app_state_t *st = app_state_get();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "report");
    char msg_id[48];
    snprintf(msg_id, sizeof(msg_id), "esp-%lu-%d", (unsigned long)now_ms(), ++s_report_seq);
    cJSON_AddStringToObject(root, "msg_id", msg_id);
    cJSON_AddStringToObject(root, "device_id", s_uuid);
    cJSON_AddNumberToObject(root, "ts", (double)time(NULL) * 1000.0);
    cJSON_AddNumberToObject(root, "schema_version", CLOUD_SCHEMA_VERSION);

    const esp_app_desc_t *desc = esp_app_get_description();
    cJSON *d = cJSON_AddObjectToObject(root, "data");

    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char macbuf[18];
    snprintf(macbuf, sizeof(macbuf), "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    uint32_t storage_used = 0, storage_total = 0;
    storage_usage(&storage_used, &storage_total);

    cJSON_AddStringToObject(d, "power", "on");
    cJSON_AddBoolToObject(d, "power_on", true);
    cJSON_AddStringToObject(d, "state", state_name());
    cJSON_AddStringToObject(d, "firmware_version", desc->version);
    cJSON_AddStringToObject(d, "build_date", __DATE__);
    cJSON_AddStringToObject(d, "model", MODEL);
    cJSON_AddStringToObject(d, "hardware_revision", HARDWARE_REV);
#if CONFIG_IDF_TARGET_ESP32S3
    cJSON_AddStringToObject(d, "chip", "ESP32-S3");
#else
    cJSON_AddStringToObject(d, "chip", "ESP32-C3");
#endif
    cJSON_AddStringToObject(d, "idf_version", desc->idf_ver);
    cJSON_AddStringToObject(d, "category", CATEGORY);
    cJSON_AddStringToObject(d, "protocol", config_get()->cloud_protocol == 2 ? "official" : "open");
    cJSON_AddNumberToObject(d, "cloud_protocol", config_get()->cloud_protocol);
    cJSON_AddStringToObject(d, "device_name", config_get()->device_name);
    cJSON_AddNumberToObject(d, "uptime_ms", (double)now_ms());

    /* 平台通用设备信息卡片优先读顶层字段 */
    cJSON_AddStringToObject(d, "wifi_ssid", st->wifi_connected ? st->ssid : "");
    cJSON_AddNumberToObject(d, "wifi_rssi", st->wifi_connected ? st->rssi : 0);
    cJSON_AddStringToObject(d, "ip", st->ip);
    cJSON_AddStringToObject(d, "mac", macbuf);
    cJSON_AddNumberToObject(d, "storage_total", storage_total);
    cJSON_AddNumberToObject(d, "storage_free",
                            storage_total > storage_used ? storage_total - storage_used : 0);
    cJSON_AddNumberToObject(d, "storage_used", storage_used);
    cJSON_AddNumberToObject(d, "mem_total", (double)heap_caps_get_total_size(MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(d, "mem_free", (double)esp_get_free_heap_size());
    cJSON_AddNumberToObject(d, "mem_min_free", (double)esp_get_minimum_free_heap_size());
    cJSON_AddNumberToObject(d, "chip_temp", st->chip_temp_ok ? st->chip_temp_c : 0);
    cJSON_AddNumberToObject(d, "chip_temp_c", st->chip_temp_ok ? st->chip_temp_c : 0);
    cJSON_AddBoolToObject(d, "chip_temp_ok", st->chip_temp_ok);

    cJSON_AddNumberToObject(d, "battery", st->battery_pct);
    cJSON_AddBoolToObject(d, "charging", st->charging);
    cJSON_AddBoolToObject(d, "battery_low", st->battery_low);
    cJSON_AddBoolToObject(d, "battery_critical", st->battery_critical);
    cJSON_AddBoolToObject(d, "battery_shutdown", st->battery_shutdown);
    if (st->temp_ok) {
        cJSON_AddNumberToObject(d, "temperature", st->temp_c);
    } else {
        cJSON_AddNullToObject(d, "temperature");
    }
    cJSON_AddBoolToObject(d, "temperature_valid", st->temp_ok);
    cJSON_AddNumberToObject(d, "target_temperature", st->setpoint_c);
    cJSON_AddStringToObject(d, "heater", st->duty > 0 ? "on" : "off");
    cJSON_AddBoolToObject(d, "heater_on", st->heater_on);
    cJSON_AddNumberToObject(d, "heater_duty", st->duty);
    cJSON_AddBoolToObject(d, "heater_current_seen", st->heater_current_seen);
    cJSON_AddBoolToObject(d, "heater_interrupted", st->heater_interrupted);
    cJSON_AddBoolToObject(d, "heater_ignored", st->heater_ignored);
    cJSON_AddBoolToObject(d, "current_limited", st->current_limited);
    cJSON_AddNumberToObject(d, "voltage", st->bus_v);
    cJSON_AddNumberToObject(d, "current", st->current_a);
    cJSON_AddNumberToObject(d, "power_w", st->power_w);
    if (st->remaining_valid) {
        cJSON_AddNumberToObject(d, "remaining_min", st->remaining_min);
    } else {
        cJSON_AddNullToObject(d, "remaining_min");
    }
    cJSON_AddBoolToObject(d, "remaining_valid", st->remaining_valid);
    if (st->charge_valid) {
        cJSON_AddNumberToObject(d, "charge_min", st->charge_min);
    } else {
        cJSON_AddNullToObject(d, "charge_min");
    }
    cJSON_AddBoolToObject(d, "charge_valid", st->charge_valid);
    cJSON_AddBoolToObject(d, "charge_full", st->charge_full);
    cJSON_AddBoolToObject(d, "net_discharge", st->net_discharge);
    cJSON_AddNumberToObject(d, "session_s", st->session_s);
    cJSON_AddNumberToObject(d, "session_min", st->session_s / 60);
    cJSON_AddNumberToObject(d, "last_output_s", st->last_output_s);
    cJSON_AddNumberToObject(d, "total_output_s", st->total_output_s);
    cJSON_AddNumberToObject(d, "timer_min", config_get()->timer_min);
    cJSON_AddBoolToObject(d, "timer_active", st->timer_active);
    uint32_t timer_left = 0;
    if (st->timer_active) {
        uint32_t now = now_ms();
        timer_left = (st->timer_end_ms > now) ? (st->timer_end_ms - now) / 1000U : 0;
    }
    cJSON_AddNumberToObject(d, "timer_left_s", timer_left);
    cJSON_AddNumberToObject(d, "fault_count", fault_log_count());
    cJSON_AddNumberToObject(d, "reset_count", reset_log_count());
    if (st->fault[0]) {
        cJSON_AddStringToObject(d, "fault", st->fault);
    } else {
        cJSON_AddNullToObject(d, "fault");
    }

    cJSON *fault = cJSON_AddObjectToObject(d, "fault_info");
    if (st->fault[0]) {
        cJSON_AddStringToObject(fault, "code", fault_code_name(st->fault));
        cJSON_AddStringToObject(fault, "title", st->fault);
        cJSON_AddStringToObject(fault, "detail", fault_cause_text(st->fault, st->heater_interrupted));
        cJSON_AddNumberToObject(fault, "uptime_s", st->fault_ms / 1000U);
    } else {
        cJSON_AddNullToObject(fault, "code");
    }

    cJSON *settings = cJSON_AddObjectToObject(d, "settings");
    cJSON *cfg_pub = config_public_json();
    cJSON_AddItemToObject(settings, "config", cfg_pub);

    cJSON *limits = cJSON_AddObjectToObject(d, "limits");
    cJSON_AddNumberToObject(limits, "heater_current_limit_a", 3.1);
    cJSON_AddNumberToObject(limits, "heater_current_target_a", 2.8);
    cJSON_AddNumberToObject(limits, "battery_full_mv", BATT_FULL_MV);
    cJSON_AddNumberToObject(limits, "battery_empty_mv", BATT_EMPTY_MV);
    cJSON_AddNumberToObject(limits, "battery_shutdown_mv", config_get()->shutdown_mv);
    cJSON_AddNumberToObject(limits, "overvoltage_v", config_get()->overvoltage_mv / 1000.0);
    cJSON_AddNumberToObject(limits, "overtemp_c", HEATER_MAX_TEMP);
    cJSON_AddNumberToObject(limits, "overtemp_shutdown_s", 3);
    cJSON_AddNumberToObject(limits, "battery_max_c", config_get()->batt_max_c);
    cJSON_AddNumberToObject(limits, "chip_max_c", config_get()->chip_max_c);
    cJSON_AddNumberToObject(limits, "max_temp", config_get()->max_temp);
    cJSON_AddNumberToObject(limits, "min_temp", config_get()->min_temp);
    cJSON_AddNumberToObject(limits, "temp_offset_max", 10.0);
    cJSON_AddNumberToObject(limits, "voltage_offset_max_mv", 1000);
    cJSON_AddNumberToObject(limits, "timer_max_min", 600);
    cJSON_AddNumberToObject(limits, "report_interval_min_s", 5);
    cJSON_AddNumberToObject(limits, "report_interval_max_s", 15);

    cJSON *cap = cJSON_AddArrayToObject(d, "capabilities");
    static const char *caps[] = {
        "heater", "timer", "realtime", "hysteresis", "pid",
        "flashlight", "sos", "calibration", "fault_history",
        "reset_history", "web", "wifi", "cloud", "ota",
        "screen_off", "rotate_screen",
    };
    for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); i++) {
        cJSON_AddItemToArray(cap, cJSON_CreateString(caps[i]));
    }

    esp_reset_reason_t rr = esp_reset_reason();
    cJSON *storage = cJSON_AddObjectToObject(d, "storage");
    cJSON_AddNumberToObject(storage, "used_bytes", storage_used);
    cJSON_AddNumberToObject(storage, "total_bytes", storage_total);
    cJSON_AddNumberToObject(storage, "free_bytes", storage_total > storage_used ? storage_total - storage_used : 0);
    cJSON_AddNumberToObject(storage, "used_percent",
                            storage_total ? (double)storage_used * 100.0 / storage_total : 0);
    cJSON_AddStringToObject(storage, "partition", "ota_0");

    cJSON *system = cJSON_AddObjectToObject(d, "system");
    cJSON_AddNumberToObject(system, "uptime_s", st->uptime_s);
    time_t sys_epoch = time(NULL);
    bool sys_time_ok = sys_epoch > 1700000000LL;
    cJSON_AddBoolToObject(system, "time_synced", sys_time_ok);
    if (sys_time_ok) {
        struct tm tmv;
        localtime_r(&sys_epoch, &tmv);
        char tbuf[24];
        strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &tmv);
        cJSON_AddStringToObject(system, "time_text", tbuf);
    } else {
        cJSON_AddStringToObject(system, "time_text", "未同步");
    }
    cJSON_AddNumberToObject(system, "mem_total", (double)heap_caps_get_total_size(MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(system, "free_heap", esp_get_free_heap_size());
    cJSON_AddNumberToObject(system, "min_free_heap", esp_get_minimum_free_heap_size());
    cJSON_AddBoolToObject(system, "chip_temp_ok", st->chip_temp_ok);
    cJSON_AddNumberToObject(system, "chip_temp_c", st->chip_temp_ok ? st->chip_temp_c : 0);
    cJSON_AddNumberToObject(system, "storage_used_bytes", storage_used);
    cJSON_AddNumberToObject(system, "storage_total_bytes", storage_total);
    cJSON_AddStringToObject(system, "idf_version", desc->idf_ver);
#if CONFIG_IDF_TARGET_ESP32S3
    cJSON_AddStringToObject(system, "chip", "ESP32-S3");
#else
    cJSON_AddStringToObject(system, "chip", "ESP32-C3");
#endif
    cJSON_AddStringToObject(system, "mac", macbuf);
    cJSON_AddNumberToObject(system, "reset_reason", (int)rr);
    cJSON_AddStringToObject(system, "reset_reason_name", reset_log_reason_name((uint8_t)rr));
    cJSON *last_reset = cJSON_AddObjectToObject(system, "last_reset");
    uint8_t last_code = 0;
    if (reset_log_get(0, &last_code)) {
        cJSON_AddNumberToObject(last_reset, "code", last_code);
        cJSON_AddStringToObject(last_reset, "name", reset_log_reason_name(last_code));
    } else {
        cJSON_AddNullToObject(last_reset, "code");
    }

    cJSON *status = cJSON_AddObjectToObject(d, "status");
    cJSON *thermal = cJSON_AddObjectToObject(status, "thermal");
    if (st->temp_ok) {
        cJSON_AddNumberToObject(thermal, "current", st->temp_c);
    } else {
        cJSON_AddNullToObject(thermal, "current");
    }
    cJSON_AddBoolToObject(thermal, "valid", st->temp_ok);
    cJSON_AddNumberToObject(thermal, "target", st->setpoint_c);
    cJSON_AddNumberToObject(thermal, "hysteresis", st->hysteresis_c);
    cJSON_AddNumberToObject(thermal, "duty", st->duty);
    cJSON_AddNumberToObject(thermal, "mode_code", st->mode);
    cJSON_AddStringToObject(thermal, "mode", mode_text(st->mode));
    cJSON *battery = cJSON_AddObjectToObject(status, "battery");
    cJSON_AddNumberToObject(battery, "level", st->battery_pct);
    cJSON_AddBoolToObject(battery, "charging", st->charging);
    cJSON_AddBoolToObject(battery, "low", st->battery_low);
    cJSON_AddBoolToObject(battery, "critical", st->battery_critical);
    cJSON_AddBoolToObject(battery, "shutdown", st->battery_shutdown);
    cJSON_AddNumberToObject(battery, "voltage", st->bus_v);
    cJSON_AddNumberToObject(battery, "current", st->current_a);
    cJSON_AddNumberToObject(battery, "power_w", st->power_w);
    if (st->remaining_valid) {
        cJSON_AddNumberToObject(battery, "remaining_min", st->remaining_min);
    } else {
        cJSON_AddNullToObject(battery, "remaining_min");
    }
    if (st->charge_valid) {
        cJSON_AddNumberToObject(battery, "charge_min", st->charge_min);
    } else {
        cJSON_AddNullToObject(battery, "charge_min");
    }
    cJSON_AddBoolToObject(battery, "charge_valid", st->charge_valid);
    cJSON_AddBoolToObject(battery, "charge_full", st->charge_full);
    cJSON_AddBoolToObject(battery, "net_discharge", st->net_discharge);
    cJSON *network = cJSON_AddObjectToObject(status, "network");
    cJSON_AddStringToObject(network, "type", "wifi");
    cJSON_AddBoolToObject(network, "wifi", st->wifi_connected);
    cJSON_AddBoolToObject(network, "ap", st->ap_active);
    cJSON_AddBoolToObject(network, "web_enabled", config_get()->web_enabled);
    cJSON_AddStringToObject(network, "ssid", st->ssid);
    cJSON_AddStringToObject(network, "ip", st->ip);
    cJSON_AddNumberToObject(network, "rssi", st->rssi);
    cJSON_AddStringToObject(network, "signal", st->rssi > -60 ? "strong" : (st->rssi > -75 ? "medium" : "weak"));
    cJSON_AddNumberToObject(network, "cloud_state", st->cloud_state);
    cJSON_AddStringToObject(network, "cloud_text", cloud_state_label(st->cloud_state));
    cJSON_AddStringToObject(network, "cloud_message", st->cloud_msg);

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (out) {
        ws_send_text(out);
        ESP_LOGI(TAG, "上报 %u 字节 温度=%.1f 占空比=%u 电量=%d%% 内存=%lu",
                 (unsigned)strlen(out), st->temp_c, st->duty, st->battery_pct,
                 (unsigned long)esp_get_free_heap_size());
        cJSON_free(out);
    }
}

static void apply_command(cJSON *root)
{
    cJSON *id = cJSON_GetObjectItem(root, "msg_id");
    cJSON *data = cJSON_GetObjectItem(root, "data");
    cJSON *cmd = data ? cJSON_GetObjectItem(data, "command") : NULL;
    if (!cJSON_IsString(id) || !cJSON_IsString(cmd)) return;

    const char *msg_id = id->valuestring;
    const char *command = cmd->valuestring;
    cJSON *params = data ? cJSON_GetObjectItem(data, "params") : NULL;
    app_state_t *st = app_state_get();
    config_t *cfg = config_get();

    if (strcasecmp(command, "query") == 0 || strcasecmp(command, "get_status") == 0) {
        send_ack(msg_id, command, "ok", state_name());
        send_report();
        return;
    }
    if (strcasecmp(command, "on") == 0) {
        st->heater_on = true;
        st->timer_active = cfg->timer_min > 0;
        if (st->timer_active) st->timer_end_ms = now_ms() + (uint32_t)cfg->timer_min * 60000U;
        send_ack(msg_id, command, "ok", "heating");
        return;
    }
    if (strcasecmp(command, "off") == 0) {
        st->heater_on = false;
        st->timer_active = false;
        send_ack(msg_id, command, "ok", "stopped");
        return;
    }
    if (strcasecmp(command, "set_temperature") == 0) {
        cJSON *c = params ? cJSON_GetObjectItem(params, "celsius") : NULL;
        if (cJSON_IsNumber(c)) {
            float v = (float)c->valuedouble;
            if (v < cfg->min_temp) v = cfg->min_temp;
            if (v > cfg->max_temp) v = cfg->max_temp;
            cfg->setpoint_c = v;
            st->setpoint_c = v;
            config_save();
            char detail[32];
            snprintf(detail, sizeof(detail), "target=%.0f", v);
            send_ack(msg_id, command, "ok", detail);
        } else {
            send_ack(msg_id, command, "error", "bad celsius");
        }
        return;
    }
    if (strcasecmp(command, "set_mode") == 0) {
        cJSON *m = params ? cJSON_GetObjectItem(params, "mode") : NULL;
        bool ok = false;
        if (cJSON_IsString(m)) {
            if (strcmp(m->valuestring, "realtime") == 0) cfg->mode = CTRL_REALTIME;
            else if (strcmp(m->valuestring, "pid") == 0 ||
                     strcmp(m->valuestring, "pwm") == 0) cfg->mode = CTRL_PID;
            else if (strcmp(m->valuestring, "hysteresis") == 0) cfg->mode = CTRL_HYSTERESIS;
            else cfg->mode = CTRL_HYSTERESIS;
            ok = true;
        } else if (cJSON_IsNumber(m)) {
            int v = m->valueint;
            if (v < 0) v = 0;
            if (v > 2) v = 2;
            cfg->mode = (uint8_t)v;
            ok = true;
        }
        if (ok) {
            st->mode = (ctrl_mode_t)cfg->mode;
            config_save();
            send_ack(msg_id, command, "ok", mode_text(cfg->mode));
        } else {
            send_ack(msg_id, command, "error", "bad mode");
        }
        return;
    }
    if (strcasecmp(command, "set_hysteresis") == 0) {
        cJSON *h = params ? cJSON_GetObjectItem(params, "hysteresis") : NULL;
        if (cJSON_IsNumber(h)) {
            float v = (float)h->valuedouble;
            if (v < 0.1f) v = 0.1f;
            if (v > 5.0f) v = 5.0f;
            cfg->hysteresis_c = v;
            st->hysteresis_c = v;
            config_save();
            send_ack(msg_id, command, "ok", "hysteresis updated");
        } else {
            send_ack(msg_id, command, "error", "bad hysteresis");
        }
        return;
    }
    if (strcasecmp(command, "set_timer") == 0) {
        cJSON *m = params ? cJSON_GetObjectItem(params, "minutes") : NULL;
        if (cJSON_IsNumber(m)) {
            int v = m->valueint;
            if (v < 0) v = 0;
            if (v > 600) v = 600;
            cfg->timer_min = (uint16_t)v;
            st->timer_min = (uint16_t)v;
            if (v == 0) {
                st->timer_active = false;
            } else {
                st->timer_active = true;
                st->timer_end_ms = now_ms() + (uint32_t)v * 60000U;
            }
            config_save();
            send_ack(msg_id, command, "ok", "timer updated");
        } else {
            send_ack(msg_id, command, "error", "bad minutes");
        }
        return;
    }
    if (strcasecmp(command, "cancel_timer") == 0) {
        st->timer_active = false;
        send_ack(msg_id, command, "ok", "timer canceled");
        return;
    }
    if (strcasecmp(command, "start_session") == 0) {
        cJSON *m = params ? cJSON_GetObjectItem(params, "minutes") : NULL;
        int minutes = cJSON_IsNumber(m) ? m->valueint : 30;
        if (minutes < 1) minutes = 1;
        if (minutes > 600) minutes = 600;
        st->heater_on = true;
        st->timer_active = true;
        st->timer_end_ms = now_ms() + (uint32_t)minutes * 60000U;
        send_ack(msg_id, command, "ok", "session started");
        return;
    }
    if (strcasecmp(command, "stop_session") == 0) {
        st->timer_active = false;
        st->heater_on = false;
        heater_off();
        send_ack(msg_id, command, "ok", "session stopped");
        return;
    }
    if (strcasecmp(command, "set_screen") == 0) {
        cJSON *v;
        if ((v = params ? cJSON_GetObjectItem(params, "off_s") : NULL) && cJSON_IsNumber(v)) {
            int n = v->valueint;
            if (n < 0) n = 0;
            if (n > 300) n = 300;
            cfg->screen_off_s = (uint16_t)n;
            app_state_get()->screen_on = true;
        }
        if ((v = params ? cJSON_GetObjectItem(params, "rotate") : NULL) && cJSON_IsBool(v)) {
            cfg->rotate180 = cJSON_IsTrue(v);
            ui_set_rotation(cfg->rotate180);
        }
        if ((v = params ? cJSON_GetObjectItem(params, "contrast") : NULL) && cJSON_IsNumber(v)) {
            int n = v->valueint;
            if (n < 0) n = 0;
            if (n > 255) n = 255;
            cfg->contrast = (uint8_t)n;
            ui_set_contrast(cfg->contrast);
        }
        config_save();
        send_ack(msg_id, command, "ok", "screen updated");
        return;
    }
    if (strcasecmp(command, "set_flashlight") == 0) {
        bool on = cfg->flash_on;
        bool sos = cfg->flash_sos;
        int bright = cfg->flash_bright;
        cJSON *v;
        if ((v = params ? cJSON_GetObjectItem(params, "on") : NULL) && cJSON_IsBool(v)) on = cJSON_IsTrue(v);
        if ((v = params ? cJSON_GetObjectItem(params, "brightness") : NULL) && cJSON_IsNumber(v)) bright = v->valueint;
        if ((v = params ? cJSON_GetObjectItem(params, "sos") : NULL) && cJSON_IsBool(v)) sos = cJSON_IsTrue(v);
        if (bright < 0) bright = 0;
        if (bright > 150) bright = 150;
        flashlight_set(on, (uint8_t)bright, sos);
        config_save();
        send_ack(msg_id, command, "ok", "flashlight updated");
        return;
    }
    if (strcasecmp(command, "set_calibration") == 0) {
        cJSON *v;
        if ((v = params ? cJSON_GetObjectItem(params, "temp_offset") : NULL) && cJSON_IsNumber(v)) {
            float t = (float)v->valuedouble;
            if (t < -10.0f) t = -10.0f;
            if (t > 10.0f) t = 10.0f;
            cfg->temp_offset_c = t;
        }
        if ((v = params ? cJSON_GetObjectItem(params, "voltage_offset") : NULL) && cJSON_IsNumber(v)) {
            int mv = v->valueint;
            if (mv < -1000) mv = -1000;
            if (mv > 1000) mv = 1000;
            cfg->voltage_offset_mv = mv;
        }
        if ((v = params ? cJSON_GetObjectItem(params, "current_offset_ma") : NULL) && cJSON_IsNumber(v)) {
            int ma = v->valueint;
            if (ma < -2000) ma = -2000;
            if (ma > 2000) ma = 2000;
            cfg->current_offset_ma = ma;
        }
        config_save();
        send_ack(msg_id, command, "ok", "calibration updated");
        return;
    }
    if (strcasecmp(command, "reset_calibration") == 0) {
        cfg->temp_offset_c = 0.0f;
        cfg->voltage_offset_mv = 0;
        cfg->current_offset_ma = 0;
        config_save();
        send_ack(msg_id, command, "ok", "calibration reset");
        return;
    }
    if (strcasecmp(command, "set_device_name") == 0) {
        cJSON *n = params ? cJSON_GetObjectItem(params, "name") : NULL;
        if (cJSON_IsString(n) && n->valuestring[0]) {
            strlcpy(cfg->device_name, n->valuestring, sizeof(cfg->device_name));
            config_save();
            send_ack(msg_id, command, "ok", "name updated");
        } else {
            send_ack(msg_id, command, "error", "bad name");
        }
        return;
    }
    if (strcasecmp(command, "set_theme") == 0) {
        cJSON *t = params ? cJSON_GetObjectItem(params, "theme") : NULL;
        if (cJSON_IsNumber(t)) {
            cfg->theme = (uint8_t)(t->valueint ? 1 : 0);
            config_save();
            send_ack(msg_id, command, "ok", "theme updated");
        } else {
            send_ack(msg_id, command, "error", "bad theme");
        }
        return;
    }
    if (strcasecmp(command, "set_web") == 0) {
        cJSON *w = params ? cJSON_GetObjectItem(params, "enabled") : NULL;
        if (cJSON_IsBool(w)) {
            cfg->web_enabled = cJSON_IsTrue(w);
            web_server_set_enabled(cfg->web_enabled);
            config_save();
            send_ack(msg_id, command, "ok", cfg->web_enabled ? "web enabled" : "web disabled");
        } else {
            send_ack(msg_id, command, "error", "bad enabled");
        }
        return;
    }
    if (strcasecmp(command, "set_wifi") == 0) {
        cJSON *ssid = params ? cJSON_GetObjectItem(params, "ssid") : NULL;
        cJSON *pass = params ? cJSON_GetObjectItem(params, "password") : NULL;
        if (cJSON_IsString(ssid) && ssid->valuestring[0]) {
            /* 先回 ack，再切换 WiFi；切换过程中连接可能断开 */
            send_ack(msg_id, command, "ok", "wifi connecting");
            wifi_mgr_connect(ssid->valuestring, cJSON_IsString(pass) ? pass->valuestring : "");
        } else {
            send_ack(msg_id, command, "error", "bad ssid");
        }
        return;
    }
    if (strcasecmp(command, "get_config") == 0) {
        send_ack_payload(msg_id, command, "ok", "config", config_public_json());
        return;
    }
    if (strcasecmp(command, "get_faults") == 0) {
        send_ack_payload(msg_id, command, "ok", "fault history", fault_history_json());
        return;
    }
    if (strcasecmp(command, "get_reset_log") == 0) {
        send_ack_payload(msg_id, command, "ok", "reset history", reset_history_json());
        return;
    }
    if (strcasecmp(command, "clear_faults") == 0) {
        fault_log_clear();
        send_ack(msg_id, command, "ok", "fault history cleared");
        return;
    }
    if (strcasecmp(command, "clear_reset_log") == 0) {
        reset_log_clear();
        send_ack(msg_id, command, "ok", "reset history cleared");
        return;
    }
    if (strcasecmp(command, "reboot") == 0) {
        heater_off();
        send_ack(msg_id, command, "ok", "rebooting");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
        return;
    }
    if (strcasecmp(command, "factory_reset") == 0) {
        heater_off();
        send_ack(msg_id, command, "ok", "factory reset");
        vTaskDelay(pdMS_TO_TICKS(500));
        cloud_clear_credentials();
        config_reset_defaults(false);
        fault_log_clear();
        reset_log_clear();
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_restart();
        return;
    }
    if (strcasecmp(command, "set_report_interval") == 0) {
        cJSON *s = params ? cJSON_GetObjectItem(params, "interval_seconds") : NULL;
        if (cJSON_IsNumber(s)) {
            int v = s->valueint;
            if (v < 5) v = 5;
            if (v > 15) v = 15;
            cfg->report_s = (uint16_t)v;
            config_save();
            send_ack(msg_id, command, "ok", "interval updated");
        } else {
            send_ack(msg_id, command, "error", "bad interval");
        }
        return;
    }
    if (strcasecmp(command, "reset_wifi") == 0) {
        wifi_mgr_forget();
        send_ack(msg_id, command, "ok", "wifi cleared");
        return;
    }
    send_ack(msg_id, command, "ignored", "unsupported");
}

static void ws_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_websocket_event_data_t *e = (esp_websocket_event_data_t *)data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        s_ws_connected = true;
        s_unauth = 0;
        set_state(CLOUD_ONLINE, "云端在线");
        ESP_LOGI(TAG, "长连接已建立");
        send_report();
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
        s_ws_connected = false;
        if (app_state_get()->cloud_state == CLOUD_ONLINE) {
            set_state(CLOUD_ERROR, "连接已断开");
        }
        ESP_LOGW(TAG, "长连接已断开");
        break;
    case WEBSOCKET_EVENT_DATA:
        if (e->op_code == 0x09) {
            /* ping 由组件自动回 pong */
            break;
        }
        if (e->op_code == 0x01 && e->data_len > 0) {
            cJSON *root = cJSON_ParseWithLength(e->data_ptr, e->data_len);
            if (!root) return;
            cJSON *type = cJSON_GetObjectItem(root, "type");
            if (cJSON_IsString(type)) {
                if (strcmp(type->valuestring, "command") == 0) {
                    apply_command(root);
                } else if (strcmp(type->valuestring, "ping") == 0) {
                    send_report();
                }
            }
            cJSON_Delete(root);
        }
        break;
    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGW(TAG, "长连接错误");
        break;
    default:
        break;
    }
}

static bool open_ws(void)
{
    if (s_ws_close_req) return false;
    snprintf(s_auth, sizeof(s_auth), "Authorization: Bearer %s\r\n", s_ticket);
    esp_websocket_client_config_t cfg = {
        .uri = WS_URI,
        .headers = s_auth,
        .disable_auto_reconnect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 4096,
        .task_stack = 6144,
        .network_timeout_ms = 12000,
    };
    esp_websocket_client_handle_t client = esp_websocket_client_init(&cfg);
    if (!client) return false;
    ws_lock();
    s_ws = client;
    s_ws_connected = false;
    ws_unlock();
    esp_websocket_register_events(client, WEBSOCKET_EVENT_ANY, ws_event, NULL);
    if (esp_websocket_client_start(client) != ESP_OK) {
        ws_lock();
        if (s_ws == client) s_ws = NULL;
        ws_unlock();
        esp_websocket_client_destroy(client);
        return false;
    }
    for (int i = 0; i < 50 && !s_ws_connected && !s_ws_close_req; i++) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (!s_ws_connected || s_ws_close_req) {
        ws_lock();
        if (s_ws == client) s_ws = NULL;
        s_ws_connected = false;
        ws_unlock();
        esp_websocket_client_stop(client);
        esp_websocket_client_destroy(client);
        return false;
    }
    return true;
}

static void close_ws(void)
{
    ws_lock();
    esp_websocket_client_handle_t client = s_ws;
    s_ws = NULL;
    s_ws_connected = false;
    ws_unlock();
    if (client) {
        esp_websocket_client_stop(client);
        esp_websocket_client_destroy(client);
    }
    s_ws_close_req = false;
}

static void cloud_task(void *arg)
{
    (void)arg;
    derive_uuid();
    load_secret();

    while (1) {
        config_t *cfg = config_get();
        if (s_force || s_ws_close_req) {
            s_force = false;
            s_ws_close_req = false;
            close_ws();
            load_secret();
        }
        if (s_cloud_off || !s_network || cfg->cloud_protocol == 0) {
            if (cfg->cloud_protocol == 0) set_state(CLOUD_OFF, "未启用");
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        ensure_time();
        if (!time_ready()) {
            set_state(CLOUD_ERROR, "时间未同步");
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        if (!s_secret[0]) {
            set_state(cfg->cloud_protocol == 2 ? CLOUD_ENROLLING : CLOUD_OPEN,
                      cfg->cloud_protocol == 2 ? "正在报名" : "正在接入");
            bool ok = (cfg->cloud_protocol == 2) ? enroll_official() : enroll_open();
            if (!ok) {
                vTaskDelay(pdMS_TO_TICKS(10000));
                continue;
            }
        }

        set_state(CLOUD_ENROLLING, "正在注册");
        int code = register_device();
        if (code == 1002) {
            set_state(CLOUD_WAIT_BIND, "已上线，等待绑定");
            vTaskDelay(pdMS_TO_TICKS(10000));
            continue;
        }
        if (code == 1001) {
            s_unauth++;
            set_state(CLOUD_ERROR, "凭证失效");
            if (s_unauth >= 3) {
                nvs_handle_t h;
                if (nvs_open("cloud", NVS_READWRITE, &h) == ESP_OK) {
                    nvs_erase_key(h, "secret");
                    nvs_commit(h);
                    nvs_close(h);
                }
                s_secret[0] = '\0';
                s_unauth = 0;
            }
            vTaskDelay(pdMS_TO_TICKS(10000));
            continue;
        }
        if (code != 1003) {
            set_state(CLOUD_ERROR, "注册失败");
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        if (!open_ws()) {
            set_state(CLOUD_ERROR, "长连接失败");
            vTaskDelay(pdMS_TO_TICKS(3000));
            continue;
        }

        uint32_t last_report = now_ms();
        while (s_ws_connected && s_network && config_get()->cloud_protocol != 0) {
            if (now_ms() - last_report >= (uint32_t)config_get()->report_s * 1000U) {
                last_report = now_ms();
                send_report();
            }
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        close_ws();
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

void cloud_init(void)
{
    if (!s_ws_lock) s_ws_lock = xSemaphoreCreateMutex();
    derive_uuid();
    load_secret();
    xTaskCreate(cloud_task, "cloud", 8192, NULL, 3, NULL);
}

void cloud_on_network(bool up)
{
    s_network = up;
    if (!up) {
        s_ws_close_req = true;
    }
}

void cloud_clear_credentials(void)
{
    s_cloud_off = false;
    s_ws_close_req = true;
    nvs_handle_t h;
    if (nvs_open("cloud", NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_key(h, "secret");
        nvs_commit(h);
        nvs_close(h);
    }
    s_secret[0] = '\0';
    s_force = true;
    set_state(CLOUD_OFF, "凭证已清除");
}

void cloud_action(const char *action)
{
    if (strcmp(action, "connect") == 0 || strcmp(action, "reconnect") == 0 || strcmp(action, "re-enroll") == 0) {
        if (strcmp(action, "re-enroll") == 0) {
            cloud_clear_credentials();
        }
        s_cloud_off = false;
        s_force = true;
    } else if (strcmp(action, "disconnect") == 0) {
        s_cloud_off = true;
        s_ws_close_req = true;
        set_state(CLOUD_OFF, "已断开");
    } else if (strcmp(action, "clear_secret") == 0) {
        cloud_clear_credentials();
    } else if (strcmp(action, "clear_protocol") == 0) {
        config_t *cfg = config_get();
        cfg->api_key[0] = '\0';
        cfg->enroll_token[0] = '\0';
        config_save();
        cloud_clear_credentials();
    }
}

const char *cloud_state_text(void)
{
    return "云端";
}

bool cloud_is_active(void)
{
    return config_get()->cloud_protocol != 0;
}






