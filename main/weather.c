#include "weather.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "cJSON.h"

#include "config.h"

static const char *TAG = "天气";
static const char *WEATHER_URL = "https://uapis.cn/api/v1/misc/weather";

static SemaphoreHandle_t s_lock;
static bool s_net;
static bool s_force;
static bool s_attempted;
static bool s_have;
static char s_text[160];
static char s_report[32];
static uint32_t s_last_ms;
static bool s_last_ok;
static int s_http_status;

static void url_encode(const char *in, char *out, size_t len)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p && n + 4 < len) {
        unsigned char c = *p++;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out[n++] = (char)c;
        } else {
            out[n++] = '%';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 0x0F];
        }
    }
    out[n] = '\0';
}

static void trim_suffix(char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    if (n >= m && strcmp(s + n - m, suffix) == 0) s[n - m] = '\0';
}

static void copy_part(char *dst, size_t len, const cJSON *item)
{
    if (cJSON_IsString(item) && item->valuestring[0]) {
        strlcpy(dst, item->valuestring, len);
    } else {
        strlcpy(dst, "--", len);
    }
}

static bool fetch_weather(void)
{
    config_t *cfg = config_get();
    s_http_status = 0;

    char url[384];
    if (cfg->weather_city[0]) {
        char enc[256];
        url_encode(cfg->weather_city, enc, sizeof(enc));
        snprintf(url, sizeof(url), "%s?city=%s", WEATHER_URL, enc);
    } else {
        strlcpy(url, WEATHER_URL, sizeof(url));
    }

    esp_http_client_config_t hc = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
        .buffer_size = 2048,
        .user_agent = "wangzai-warmer/3.1.6",
    };
    esp_http_client_handle_t client = esp_http_client_init(&hc);
    if (!client) return false;

    /* 不填 Key 时走 UAPI 免费额度；填了才带 Bearer，绝不拼到 URL。 */
    if (cfg->uapi_key[0]) {
        char bearer[128];
        snprintf(bearer, sizeof(bearer), "Bearer %s", cfg->uapi_key);
        esp_http_client_set_header(client, "Authorization", bearer);
    }
    esp_http_client_set_header(client, "Accept", "application/json");

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "连接失败：%s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return false;
    }
    int content_len = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    s_http_status = status;
    (void)content_len;

    char body[2048];
    int total = 0;
    while (total < (int)sizeof(body) - 1) {
        int n = esp_http_client_read(client, body + total, (int)sizeof(body) - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    body[total] = '\0';
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (status != 200) {
        ESP_LOGW(TAG, "HTTP %d：%.120s", status, body);
        return false;
    }

    cJSON *root = cJSON_Parse(body);
    if (!root) {
        ESP_LOGW(TAG, "JSON 解析失败");
        return false;
    }

    char city[24], district[24], weather[24], wind_dir[24], wind_power[16];
    copy_part(city, sizeof(city), cJSON_GetObjectItem(root, "city"));
    copy_part(district, sizeof(district), cJSON_GetObjectItem(root, "district"));
    copy_part(weather, sizeof(weather), cJSON_GetObjectItem(root, "weather"));
    copy_part(wind_dir, sizeof(wind_dir), cJSON_GetObjectItem(root, "wind_direction"));
    copy_part(wind_power, sizeof(wind_power), cJSON_GetObjectItem(root, "wind_power"));

    cJSON *t = cJSON_GetObjectItem(root, "temperature");
    cJSON *h = cJSON_GetObjectItem(root, "humidity");
    cJSON *rt = cJSON_GetObjectItem(root, "report_time");
    int temp = cJSON_IsNumber(t) ? (int)(t->valuedouble + (t->valuedouble >= 0 ? 0.5 : -0.5)) : 0;
    int hum = cJSON_IsNumber(h) ? h->valueint : 0;
    char report[32] = "--";
    if (cJSON_IsString(rt) && rt->valuestring[0]) strlcpy(report, rt->valuestring, sizeof(report));

    if (strcmp(city, "--") == 0) city[0] = '\0';
    if (strcmp(district, "--") == 0) district[0] = '\0';
    trim_suffix(city, "市");
    trim_suffix(district, "区");
    trim_suffix(district, "县");

    char loc[48];
    if (city[0] && district[0]) snprintf(loc, sizeof(loc), "%s%s", city, district);
    else if (city[0]) strlcpy(loc, city, sizeof(loc));
    else if (district[0]) strlcpy(loc, district, sizeof(loc));
    else strlcpy(loc, "未知", sizeof(loc));

    char text[160];
    if (cJSON_IsNumber(t) && cJSON_IsNumber(h)) {
        snprintf(text, sizeof(text), "%s %s %d℃ %d%% %s%s", loc,
                 strcmp(weather, "--") ? weather : "",
                 temp, hum,
                 strcmp(wind_dir, "--") ? wind_dir : "",
                 strcmp(wind_power, "--") ? wind_power : "");
    } else {
        snprintf(text, sizeof(text), "%s %s", loc, weather);
    }
    cJSON_Delete(root);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_text, text, sizeof(s_text));
    strlcpy(s_report, report, sizeof(s_report));
    s_have = true;
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "%s（%s）", text, report);
    return true;
}

static void weather_task(void *arg)
{
    (void)arg;
    while (1) {
        if (!s_net) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
        uint32_t interval = s_last_ok ? 10U * 60U * 1000U : 5U * 60U * 1000U;
        if (!s_force && s_last_ms && now - s_last_ms < interval) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        s_force = false;
        s_attempted = true;
        s_last_ok = fetch_weather();
        s_last_ms = now;
        /* 短睡轮询，网页刚填 Key 时 weather_request_now() 最多 5 秒生效 */
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

void weather_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    xTaskCreate(weather_task, "weather", 8192, NULL, 2, NULL);
}

void weather_on_network(bool up)
{
    s_net = up;
    if (up) {
        s_force = true;
        s_last_ms = 0;
    }
}

void weather_request_now(void)
{
    s_force = true;
    s_last_ms = 0;
}

bool weather_get_text(char *buf, size_t len)
{
    if (!buf || len == 0) return false;
    bool ok = false;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_have) {
        strlcpy(buf, s_text, len);
        ok = true;
    } else {
        buf[0] = '\0';
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return ok;
}

bool weather_attempted(void)
{
    return s_attempted;
}

int weather_http_status(void)
{
    return s_http_status;
}
