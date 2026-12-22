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

void app_state_push_temp(float temp_c)
{
    app_state_lock();
    s_state.hist[s_state.hist_head] = temp_c;
    s_state.hist_ms[s_state.hist_head] = (uint32_t)(esp_timer_get_time() / 1000);
    s_state.hist_head = (s_state.hist_head + 1) % HIST_POINTS;
    if (s_state.hist_count < HIST_POINTS) {
        s_state.hist_count++;
    }
    app_state_unlock();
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

