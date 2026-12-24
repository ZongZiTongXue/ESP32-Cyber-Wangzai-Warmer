#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CTRL_REALTIME = 0,
    CTRL_HYSTERESIS = 1,
    CTRL_PID = 2,
} ctrl_mode_t;

typedef enum {
    CLOUD_OFF = 0,
    CLOUD_OPEN,
    CLOUD_OFFICIAL,
    CLOUD_ENROLLING,
    CLOUD_WAIT_APPROVAL,
    CLOUD_WAIT_BIND,
    CLOUD_ONLINE,
    CLOUD_ERROR,
} cloud_state_t;

#define HIST_POINTS 360

typedef struct {
    float temp_c;
    bool temp_ok;
    bool ina_ok;
    bool ina_ignored;
    uint32_t ina_ms;
    float bus_v;
    float current_a;
    float power_w;
    int battery_pct;
    bool charging;
    bool battery_low;
    bool battery_critical;
    bool battery_shutdown;
    volatile bool network_paused;
    bool sample_reversed;
    float remaining_min;
    bool remaining_valid;
    float charge_min;
    bool charge_valid;
    bool charge_full;
    bool net_discharge;

    float setpoint_c;
    ctrl_mode_t mode;
    float hysteresis_c;
    bool heater_on;
    bool heater_current_seen;
    bool heater_interrupted;
    bool heater_ignored;
    bool current_limited;
    bool direct_active;
    float direct_target_w;
    uint8_t duty;
    uint32_t session_s;
    uint32_t last_output_s;
    uint32_t total_output_s;
    uint16_t timer_min;
    bool timer_active;
    uint32_t timer_end_ms;
    bool reserve_active;
    uint32_t reserve_end_ms;
    uint16_t reserve_min;

    bool wifi_connected;
    bool ap_active;
    bool web_enabled;
    char ip[16];
    char ssid[33];
    int rssi;

    cloud_state_t cloud_state;
    char uuid[16];
    char cloud_msg[48];

    bool screen_on;
    float chip_temp_c;
    bool chip_temp_ok;
    float batt_temp_c;
    bool batt_temp_ok;
    char fault[32];
    uint32_t fault_ms;
    uint32_t uptime_s;

    uint32_t sensors_ready_ms; /* 最近一轮完整有效采样，失败则清零 */
} app_state_t;

void app_state_init(void);
void app_state_lock(void);
void app_state_unlock(void);
app_state_t *app_state_get(void);
void app_state_copy(app_state_t *out);

typedef struct {
    uint32_t ms;
    int16_t temp_centi, batt_centi; /* INT16_MIN 表示缺测 */
    int16_t mv, ma;                /* mv == 0 表示本轮功率采样无效 */
    int16_t power_centi;
    uint8_t duty;
} history_sample_t;

void app_state_push_sample(bool main_ok, bool batt_ok, bool power_ok);
size_t app_state_history(history_sample_t *out); /* out 至少 HIST_POINTS 项 */
void app_state_set_fault(const char *fault);
void app_state_clear_fault(void);

#ifdef __cplusplus
}
#endif


