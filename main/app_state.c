#include "app_state.h"

#include <string.h>
#include "esp_timer.h"

static app_state_t s_state;
static SemaphoreHandle_t s_lock;

void app_state_init(void)
{
    memset(&s_state, 0, sizeof(s_state));
    s_state.setpoint_c = 40.0f;
    s_state.mode = CTRL_PID;
    s_state.hysteresis_c = 0.5f;
    s_state.timer_min = 120;
    s_state.temp_ok = false;
    s_state.ina_ok = false;
    s_state.ina_ignored = false;
    s_state.screen_on = true;
    s_state.remaining_valid = false;
    s_state.battery_pct = 0;
    s_state.battery_low = false;
    s_state.battery_critical = false;
    s_state.battery_shutdown = false;
    s_lock = xSemaphoreCreateRecursiveMutex();
}

void app_state_lock(void)
{
    xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
}

void app_state_unlock(void)
{
    xSemaphoreGiveRecursive(s_lock);
}

app_state_t *app_state_get(void)
{
    return &s_state;
}

void app_state_copy(app_state_t *out)
{
    app_state_lock();
    memcpy(out, &s_state, sizeof(*out));
    app_state_unlock();
}

/* 历史独立于实时状态，避免每秒把整个环形缓冲复制到 HTTP 任务栈上。 */
static history_sample_t s_history[HIST_POINTS];
static size_t s_head, s_count;

static int16_t rounded(float v)
{
    return (int16_t)(v < 0 ? v - 0.5f : v + 0.5f);
}

void app_state_push_sample(bool main_ok, bool batt_ok, bool power_ok)
{
    app_state_lock();
    s_history[s_head] = (history_sample_t){
        .ms = (uint32_t)(esp_timer_get_time() / 1000),
        .temp_centi = main_ok ? rounded(s_state.temp_c * 100) : INT16_MIN,
        .batt_centi = batt_ok ? rounded(s_state.batt_temp_c * 100) : INT16_MIN,
        .mv = power_ok ? rounded(s_state.bus_v * 1000) : 0,
        .ma = power_ok ? rounded(s_state.current_a * 1000) : 0,
        .power_centi = power_ok ? rounded(s_state.power_w * 100) : 0,
        .duty = s_state.duty,
    };
    s_head = (s_head + 1) % HIST_POINTS;
    if (s_count < HIST_POINTS) ++s_count;
    app_state_unlock();
}

size_t app_state_history(history_sample_t *out)
{
    app_state_lock();
    size_t n = s_count;
    for (size_t i = 0; i < n; ++i)
        out[i] = s_history[(s_head + HIST_POINTS - n + i) % HIST_POINTS];
    app_state_unlock();
    return n;
}

void app_state_set_fault(const char *fault)
{
    app_state_lock();
    strlcpy(s_state.fault, fault, sizeof(s_state.fault));
    s_state.fault_ms = (uint32_t)(esp_timer_get_time() / 1000);
    app_state_unlock();
}

void app_state_clear_fault(void)
{
    app_state_lock();
    s_state.fault[0] = '\0';
    s_state.fault_ms = 0;
    app_state_unlock();
}

