#include "fault_log.h"

#include <string.h>
#include <time.h>
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "故障记录";
static const char *NS = "fault";
static const char *KEY = "log";
static const uint32_t MAGIC = 0x57465A31;   /* WFZ1 */

typedef struct {
    uint32_t magic;
    uint16_t count;
    uint16_t head;          /* 下一条写入位置 */
    fault_log_entry_t entries[FAULT_LOG_MAX];
} fault_store_t;

static fault_store_t s_store;
static SemaphoreHandle_t s_lock;

static void lock(void)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    if (s_lock) xSemaphoreGive(s_lock);
}

static void save_locked(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "打开 NVS 失败：%s", esp_err_to_name(err));
        return;
    }
    err = nvs_set_blob(h, KEY, &s_store, sizeof(s_store));
    if (err == ESP_OK) err = nvs_commit(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "写入 NVS 失败：%s", esp_err_to_name(err));
    }
    nvs_close(h);
}

static bool time_is_valid(int64_t epoch)
{
    return epoch > 1700000000LL;
}

void fault_log_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    memset(&s_store, 0, sizeof(s_store));
    s_store.magic = MAGIC;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_OK) {
        fault_store_t tmp;
        size_t len = sizeof(tmp);
        if (nvs_get_blob(h, KEY, &tmp, &len) == ESP_OK &&
            len == sizeof(tmp) && tmp.magic == MAGIC &&
            tmp.count <= FAULT_LOG_MAX && tmp.head < FAULT_LOG_MAX) {
            memcpy(&s_store, &tmp, sizeof(tmp));
        }
        nvs_close(h);
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "读取 NVS 失败：%s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "历史故障 %u 条", (unsigned)s_store.count);
}

const char *fault_code_name(const char *title)
{
    if (!title) return "E 00";
    if (strcmp(title, "温度传感器异常") == 0) return "E 01";
    if (strcmp(title, "功率传感器异常") == 0) return "E 02";
    if (strcmp(title, "加热异常") == 0) return "E 03";
    if (strcmp(title, "温度偏高") == 0) return "E 04";
    if (strcmp(title, "电量过低") == 0) return "E 05";
    if (strcmp(title, "过流") == 0) return "E 06";
    if (strcmp(title, "加热失控") == 0) return "E 07";
    if (strcmp(title, "电压异常") == 0) return "E 08";
    if (strcmp(title, "加热驱动异常") == 0) return "E 09";
#if CONFIG_WANGZAI_BATT_TEMP
    if (strcmp(title, "电池温度传感器异常") == 0) return "E 10";
    if (strcmp(title, "电池温度过高") == 0) return "E 11";
#endif
    if (strcmp(title, "主控温度过高") == 0) return "E 12";
    return "E 00";
}

const char *fault_cause_text(const char *title, bool interrupted)
{
    if (!title) return "可能内部电路异常";
    if (strcmp(title, "温度传感器异常") == 0) return "可能温度传感器损坏或接触不良";
    if (strcmp(title, "功率传感器异常") == 0) return "可能功率传感器损坏或接触不良";
    if (strcmp(title, "加热异常") == 0) {
        if (interrupted) return "可能加热丝接触不良或MOS损坏";
        return "可能加热丝断路或MOS未导通";
    }
    if (strcmp(title, "温度偏高") == 0) return "温度过高，可能散热异常或传感器贴附不良";
    if (strcmp(title, "电量过低") == 0) return "电池电压过低，可能电量耗尽或电池老化";
    if (strcmp(title, "过流") == 0) return "可能加热丝短路或MOS击穿，超过3.1A";
    if (strcmp(title, "加热失控") == 0) return "关断后仍有电流，可能MOS击穿或加热回路短路";
    if (strcmp(title, "电压异常") == 0) return "电池电压过高或电压采样异常";
    if (strcmp(title, "加热驱动异常") == 0) return "加热PWM初始化失败，可能GPIO或LEDC冲突";
#if CONFIG_WANGZAI_BATT_TEMP
    if (strcmp(title, "电池温度传感器异常") == 0) return "电池温度传感器断线、短路或CRC异常";
    if (strcmp(title, "电池温度过高") == 0) return "电池温度超过设定上限，已禁止加热";
#endif
    if (strcmp(title, "主控温度过高") == 0) return "主控温度过高，可能散热异常";
    return "可能内部电路异常，建议断电重启";
}

void fault_log_add(const char *title, const char *detail)
{
    if (!title || !title[0]) return;
    lock();
    fault_log_entry_t *e = &s_store.entries[s_store.head];
    memset(e, 0, sizeof(*e));
    e->epoch = (int64_t)time(NULL);
    if (!time_is_valid(e->epoch)) e->epoch = 0;
    e->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000LL);
    strlcpy(e->code, fault_code_name(title), sizeof(e->code));
    strlcpy(e->title, title, sizeof(e->title));
    strlcpy(e->detail, detail ? detail : fault_cause_text(title, false), sizeof(e->detail));
    s_store.head = (uint16_t)((s_store.head + 1) % FAULT_LOG_MAX);
    if (s_store.count < FAULT_LOG_MAX) s_store.count++;
    save_locked();
    unlock();
    ESP_LOGW(TAG, "%s %s", e->code, title);
}

void fault_log_clear(void)
{
    lock();
    s_store.count = 0;
    s_store.head = 0;
    memset(s_store.entries, 0, sizeof(s_store.entries));
    save_locked();
    unlock();
}

int fault_log_count(void)
{
    lock();
    int n = s_store.count;
    unlock();
    return n;
}

bool fault_log_get(int index, fault_log_entry_t *out)
{
    if (!out) return false;
    lock();
    bool ok = false;
    if (index >= 0 && index < s_store.count) {
        int pos = (s_store.head + FAULT_LOG_MAX - 1 - index) % FAULT_LOG_MAX;
        memcpy(out, &s_store.entries[pos], sizeof(*out));
        ok = true;
    }
    unlock();
    return ok;
}
