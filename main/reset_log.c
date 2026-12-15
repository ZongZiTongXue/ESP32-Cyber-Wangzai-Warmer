#include "reset_log.h"

#include <string.h>
#include "nvs.h"
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "重启记录";
static const char *NS = "rst";
static const char *KEY = "log";
static const uint32_t MAGIC = 0x52535431;   /* RST1 */

typedef struct {
    uint32_t magic;
    uint16_t count;
    uint16_t head;
    uint8_t codes[RESET_LOG_MAX];
} reset_store_t;

static reset_store_t s_store;

static void save_store(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "打开 NVS 失败：%s", esp_err_to_name(err));
        return;
    }
    err = nvs_set_blob(h, KEY, &s_store, sizeof(s_store));
    if (err == ESP_OK) err = nvs_commit(h);
    if (err != ESP_OK) ESP_LOGW(TAG, "写入 NVS 失败：%s", esp_err_to_name(err));
    nvs_close(h);
}

static void add_code(uint8_t code)
{
    s_store.codes[s_store.head] = code;
    s_store.head = (uint16_t)((s_store.head + 1) % RESET_LOG_MAX);
    if (s_store.count < RESET_LOG_MAX) s_store.count++;
    save_store();
}

void reset_log_init(void)
{
    memset(&s_store, 0, sizeof(s_store));
    s_store.magic = MAGIC;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_OK) {
        reset_store_t tmp;
        size_t len = sizeof(tmp);
        if (nvs_get_blob(h, KEY, &tmp, &len) == ESP_OK &&
            len == sizeof(tmp) && tmp.magic == MAGIC &&
            tmp.count <= RESET_LOG_MAX && tmp.head < RESET_LOG_MAX) {
            memcpy(&s_store, &tmp, sizeof(tmp));
        }
        nvs_close(h);
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "读取 NVS 失败：%s", esp_err_to_name(err));
    }

    uint8_t code = (uint8_t)esp_reset_reason();
    if (reset_log_is_abnormal(code)) {
        add_code(code);
        ESP_LOGW(TAG, "记录异常重启：%02X %s", code, reset_log_reason_name(code));
    }
    ESP_LOGI(TAG, "异常重启记录 %u 条", (unsigned)s_store.count);
}

void reset_log_clear(void)
{
    s_store.count = 0;
    s_store.head = 0;
    memset(s_store.codes, 0, sizeof(s_store.codes));
    save_store();
}

int reset_log_count(void)
{
    return s_store.count;
}

bool reset_log_get(int index, uint8_t *code)
{
    if (!code || index < 0 || index >= s_store.count) return false;
    int pos = (s_store.head + RESET_LOG_MAX - 1 - index) % RESET_LOG_MAX;
    *code = s_store.codes[pos];
    return true;
}

const char *reset_log_reason_name(uint8_t code)
{
    switch (code) {
    case 0: return "未知";
    case 1: return "上电";
    case 2: return "外部复位";
    case 3: return "软件重启";
    case 4: return "程序异常";
    case 5: return "中断看门狗";
    case 6: return "任务看门狗";
    case 7: return "看门狗";
    case 8: return "深睡唤醒";
    case 9: return "欠压";
    case 10: return "SDIO";
    case 11: return "USB";
    case 12: return "JTAG";
    case 13: return "EFUSE";
    case 14: return "电源毛刺";
    case 15: return "CPU 锁死";
    default: return "未知";
    }
}

bool reset_log_is_abnormal(uint8_t code)
{
    switch (code) {
    case 4:   /* panic */
    case 5:   /* int wdt */
    case 6:   /* task wdt */
    case 7:   /* wdt */
    case 9:   /* brownout */
    case 13:  /* efuse */
    case 14:  /* power glitch */
    case 15:  /* cpu lockup */
        return true;
    default:
        /* 上电、外部复位、软件重启、深睡、SDIO/USB/JTAG 都算正常 */
        return false;
    }
}
