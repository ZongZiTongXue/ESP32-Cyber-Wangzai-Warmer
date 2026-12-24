#include "control.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "app_state.h"
#include "config.h"
#include "heater.h"
#include "ui.h"
#include "power.h"
#include "power_policy.h"
#include "flashlight.h"
#include "wifi_mgr.h"
#include "fault_log.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "温控";

#define HEATER_CURRENT_LIMIT_A 3.1f
#define HEATER_CURRENT_TARGET_A 2.8f
#define HEATER_STUCK_CURRENT_A 0.4f

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static int battery_pct_from_mv(float v)
{
    float pct = (v * 1000.0f - BATT_EMPTY_MV) / (BATT_FULL_MV - BATT_EMPTY_MV) * 100.0f;
    if (pct > 100) pct = 100;
    return (int)(pct + (pct >= 0 ? 0.5f : -0.5f));
}

static bool s_heater_want;
static uint32_t s_on_since;
static uint32_t s_temp_bad_since;
static uint32_t s_last_ms;
static uint32_t s_last_data_log;
static uint32_t s_network_recovery_ms;
static bool s_last_reversed;
static uint32_t s_ina_bad_since;
static uint32_t s_duty_stable_since;
static uint32_t s_p_win_ms;
static float s_p_win_min;
static float s_p_win_max;
static uint32_t s_heat_ripple_ms;
static float s_heat_ripple_min;
static float s_heat_ripple_max;
static uint32_t s_heat_low_ms;
static uint8_t s_heat_low_n;
static uint32_t s_heat_ina_ms;
static bool s_heat_retest;
static uint32_t s_heat_retest_ms;
static uint32_t s_last_batt_log;
static uint32_t s_overtemp_since;
static bool s_overtemp_shutdown_started;
static bool s_est_init;
static float s_est_vf;
static float s_est_if;
static float s_est_last_vf;
static float s_est_last_if;
static float s_est_r = 0.15f;
static int16_t s_est_vhist[900];
static int16_t s_est_ihist[900];
static uint16_t s_est_idx;
static uint16_t s_est_count;
static uint32_t s_est_hist_ms;
static float s_est_smooth;
static uint32_t s_est_hold_until;
#define SOC_WIN 40
static float s_soc_hist[SOC_WIN];
static uint32_t s_soc_hist_ms[SOC_WIN];
static uint8_t s_soc_idx;
static uint8_t s_soc_count;
static uint32_t s_soc_sample_ms;
static float s_chg_start_pct;
static uint32_t s_chg_start_ms;
static bool s_chg_tracking;
static bool s_chg_init;
static uint32_t s_chg_last_ms;
static float s_chg_last_mv;
static float s_chg_min;
static bool s_chg_valid;
static uint8_t s_current_cap = 100;
static uint32_t s_current_cap_ms;
static uint32_t s_oc_since;
static bool s_current_limited;
static bool s_overvoltage;
static uint32_t s_stuck_since;
static float s_pid_i;
static float s_pid_prev_temp;
static float s_pid_last_target;
static bool s_pid_seeded;
static int s_duty_applied;
static int s_duty_last;
static bool s_output_active;
static uint32_t s_session_ms;
static uint32_t s_total_ms;
static uint32_t s_duty_update_ms;
static uint32_t s_no_current_grace;
static uint32_t s_leak_since;
static uint32_t s_batt_bad_since;
static uint32_t s_chip_bad_since;
static uint32_t s_severe_since;
static uint32_t s_chg_probe_next;
static uint32_t s_chg_probe_until;
static uint32_t s_chg_probe_start;
static bool s_chg_probe_active;
static bool s_chg_probe_from_drop;
static bool s_charge_latched;
static uint32_t s_no_charge_since;
static float s_last_power;
static int s_last_duty;
static uint32_t s_last_power_ms;
static uint8_t s_sudden_drop_count;
static int s_power_cap = 100;
static uint32_t s_power_cap_ms;
static uint32_t s_power_ina_ms;
static int s_direct_duty = -1;
static float s_direct_power;
static uint32_t s_direct_ms;
static uint32_t s_direct_unplug_ms;

static int est_soc_from_ocv(float mv)
{
    static const int16_t tab[][2] = {
        { 6000, 0 }, { 6300, 3 }, { 6500, 8 }, { 6700, 15 },
        { 6900, 24 }, { 7100, 35 }, { 7300, 48 }, { 7500, 62 },
        { 7700, 75 }, { 7900, 86 }, { 8100, 94 }, { BATT_FULL_MV, 100 },
    };
    if (mv <= tab[0][0]) return tab[0][1];
    for (int i = 1; i < (int)(sizeof(tab) / sizeof(tab[0])); i++) {
        if (mv <= tab[i][0]) {
            float span = (float)(tab[i][0] - tab[i - 1][0]);
            return tab[i - 1][1] +
                   (int)((mv - tab[i - 1][0]) / span *
                         (tab[i][1] - tab[i - 1][1]) + 0.5f);
        }
    }
    return 100;
}

/* 返回 mV/min 斜率、窗口平均电流(A)、电流波动范围(A)。 */
static bool est_window_slope(int seconds, float *slope, float *avg_i, float *range_a)
{
    if (seconds < 10 || s_est_count < seconds) return false;
    int end = (s_est_idx + 900 - 1) % 900;
    int start = (end - seconds + 1 + 900) % 900;
    double sx = 0, sy = 0, sxy = 0, sxx = 0;
    int imin = 32767, imax = -32768;
    int n = 0;
    for (int k = 0; k < seconds; k++) {
        int p = (start + k) % 900;
        double x = k;
        double y = s_est_vhist[p];
        sx += x; sy += y; sxy += x * y; sxx += x * x;
        int ia = s_est_ihist[p];
        if (ia < imin) imin = ia;
        if (ia > imax) imax = ia;
        n++;
    }
    double den = n * sxx - sx * sx;
    if (n < 2 || fabs(den) < 1e-9) return false;
    *slope = (float)((n * sxy - sx * sy) / den) * 60.0f;
    double si = 0;
    for (int k = 0; k < seconds; k++) {
        int p = (start + k) % 900;
        si += s_est_ihist[p];
    }
    *avg_i = (float)(si / n) / 1000.0f;
    *range_a = (float)(imax - imin) / 1000.0f;
    return true;
}

static uint32_t s_dbg_last_ms;

static bool fault_is_severe(const char *fault)
{
    if (!fault || !fault[0]) return false;
    return strcmp(fault, "温度偏高") == 0 ||
           strcmp(fault, "过流") == 0 ||
           strcmp(fault, "加热失控") == 0 ||
           strcmp(fault, "电压异常") == 0 ||
           strcmp(fault, "加热驱动异常") == 0 ||
           strcmp(fault, "主控温度过高") == 0
#if CONFIG_WANGZAI_BATT_TEMP
           || strcmp(fault, "电池温度过高") == 0
#endif
           ;
}

static void set_fault_once(const char *text)
{
    app_state_t *st = app_state_get();
    if (config_get()->debug_mode) {
        uint32_t now = now_ms();
        /* 调试模式所有故障共用 30 秒节流，避免温度/功率两条交替刷屏 */
        if (now - s_dbg_last_ms >= 30000U) {
            ESP_LOGW(TAG, "调试模式忽略故障：%s", text);
            s_dbg_last_ms = now;
        }
        return;
    }
    if (st->fault[0] == '\0') {
        app_state_set_fault(text);
        fault_log_add(text, fault_cause_text(text, st->heater_interrupted));
        ESP_LOGW(TAG, "故障：%s", text);
    }
}

/* 仅允许开机首轮请求。联锁不满足时不排队，恢复后也不会自行补热。 */
static bool boot_heat_allowed(const app_state_t *st, const config_t *cfg, uint32_t now)
{
    if (!cfg->auto_heat || cfg->debug_mode || !heater_is_ready() || st->fault[0] ||
        st->battery_shutdown || st->network_paused || st->battery_low || st->battery_critical ||
        st->heater_on || st->reserve_active || !st->sensors_ready_ms ||
        now - st->sensors_ready_ms > 1500U || !st->ina_ok || now - st->ina_ms > 1500U ||
        st->sample_reversed != cfg->current_reversed || st->current_a > 0.8f ||
        (!cfg->allow_charge_heat && (st->charging || st->current_a < -0.05f)) ||
        !st->temp_ok || st->temp_c >= HEATER_MAX_TEMP || cfg->setpoint_c > HEATER_MAX_TEMP ||
        !st->chip_temp_ok || st->chip_temp_c >= cfg->chip_max_c) return false;
#if CONFIG_WANGZAI_BATT_TEMP
    if (!st->batt_temp_ok || st->batt_temp_c >= cfg->batt_max_c) return false;
#endif
    return true;
}

static void control_task(void *arg)
{
    bool boot_request = arg != NULL;
    s_last_ms = now_ms();

    while (1) {
        app_state_t *st = app_state_get();
        config_t *cfg = config_get();
        uint32_t now = now_ms();
        uint32_t elapsed = now - s_last_ms;
        if (elapsed == 0) elapsed = 1;
        s_last_ms = now;

        /* 同一轮保护使用同一份电压、方向和有效标志。 */
        app_state_lock();
        bool valid_voltage = st->ina_ok;
        float voltage = st->bus_v;
        float power_w = st->power_w;
        float current_a = st->current_a;
        uint32_t ina_ms = st->ina_ms;
        bool reversed = st->sample_reversed;
        app_state_unlock();
        if (must_power_off(valid_voltage, voltage, cfg)) {
            st->battery_shutdown = true;
            st->network_paused = true;
            st->heater_on = st->timer_active = st->reserve_active = false;
            st->duty = 0;
            heater_off();
            flashlight_indicator(false);
            set_fault_once("电量过低");
            power_off();
        }
        s_overvoltage = overvoltage_latched(s_overvoltage, valid_voltage, voltage, cfg);
        if (s_overvoltage) {
            st->heater_on = st->timer_active = st->reserve_active = false;
            heater_off();
            set_fault_once("电压异常");
        } else if (valid_voltage && strcmp(st->fault, "电压异常") == 0) {
            app_state_clear_fault();
        }
        st->network_paused = pause_network(st->network_paused, valid_voltage, voltage,
                                           BATT_EMPTY_MV, cfg, now, &s_network_recovery_ms);
        /* 低压保护进入后立即停止 Wi-Fi、网页后台和云端，恢复后再按原配置重连。 */
        wifi_mgr_service_power();
        if (reversed != s_last_reversed) {
            /* 方向变更前的充放电判定和估算历史不能用于新方向。 */
            s_last_reversed = reversed;
            s_charge_latched = s_chg_init = s_chg_tracking = s_chg_valid = false;
            s_no_charge_since = s_est_count = s_soc_count = 0;
            s_est_init = s_chg_probe_active = false;
            s_est_smooth = s_direct_power = 0;
            s_est_r = 0.15f;
            s_est_hold_until = 0;
            s_stuck_since = s_leak_since = 0;
            st->remaining_valid = false;
        }
        st->setpoint_c = cfg->setpoint_c;
        st->mode = (ctrl_mode_t)cfg->mode;
        st->hysteresis_c = cfg->hysteresis_c;
        st->battery_pct = battery_pct_from_mv(voltage);
        st->charge_full = (st->battery_pct >= 100 && !st->heater_on &&
                           fabsf(st->current_a) <= 0.5f);
        if (st->current_a < -0.05f) {
            s_charge_latched = true;
            s_no_charge_since = 0;
        } else if (!st->heater_on && st->current_a > 0.03f) {
            /* 拔掉充电器后 1.5 秒内就允许再次开加热，不用等 5 秒 */
            if (s_no_charge_since == 0) s_no_charge_since = now;
            if (now - s_no_charge_since > 1500U) s_charge_latched = false;
        } else if (st->heater_on) {
            s_no_charge_since = 0;
        }
        st->charging = (st->current_a < -0.05f || s_charge_latched) && !st->charge_full;
        if (st->charging && !s_chg_tracking) {
            s_chg_tracking = true;
            s_chg_start_pct = (float)st->battery_pct;
            s_chg_start_ms = now;
        } else if (!st->charging) {
            s_chg_tracking = false;
        }
        st->net_discharge = st->heater_on && !st->charging && st->current_a > 0.05f;
        if (st->charge_full) {
            st->charge_min = 0.0f;
            st->charge_valid = false;
            s_chg_init = false;
            s_chg_valid = false;
        } else if (st->charging && st->ina_ok) {
            float mv_now = st->bus_v * 1000.0f;
            if (!s_chg_init) {
                s_chg_init = true;
                s_chg_last_ms = now;
                s_chg_last_mv = mv_now;
                s_chg_valid = false;
            } else if (now - s_chg_last_ms >= 60000U) {
                float mins = (float)(now - s_chg_last_ms) / 60000.0f;
                float rise = mv_now - s_chg_last_mv;
                s_chg_last_ms = now;
                s_chg_last_mv = mv_now;
                /* 按电压上升速度估算：每分钟涨多少 mV，还差多少 mV。 */
                if (rise >= 5.0f && mv_now < (float)BATT_FULL_MV) {
                    float rate = rise / mins;
                    float minutes = ((float)BATT_FULL_MV - mv_now) / rate;
                    if (minutes < 1.0f) minutes = 1.0f;
                    if (minutes > 6039.0f) minutes = 6039.0f;
                    s_chg_min = minutes;
                    s_chg_valid = minutes < 6039.0f;
                } else {
                    s_chg_valid = false;
                }
            }
            st->charge_min = s_chg_min;
            st->charge_valid = s_chg_valid;
            /* 电压基线还没建立时，用容量+充电电流给一个可用的初始估计。 */
            if (!st->charge_valid && st->battery_pct >= 0 && st->battery_pct < 100) {
                float amps = -st->current_a;
                if (amps > 0.05f) {
                    float minutes = (100.0f - st->battery_pct) / 100.0f *
                                    (float)cfg->batt_capacity_mah / amps * 60.0f * 1.10f;
                    if (minutes < 1.0f) minutes = 1.0f;
                    if (minutes > 6039.0f) minutes = 6039.0f;
                    st->charge_min = minutes;
                    st->charge_valid = true;
                }
            }
            if (s_chg_tracking && now - s_chg_start_ms >= 180000U &&
                st->battery_pct > s_chg_start_pct + 0.5f &&
                st->battery_pct < 100) {
                float rate = (st->battery_pct - s_chg_start_pct) /
                             ((float)(now - s_chg_start_ms) / 60000.0f);
                if (rate > 0.02f) {
                    float minutes = (100.0f - st->battery_pct) / rate;
                    if (minutes >= 1.0f && minutes < 6039.0f) {
                        st->charge_min = minutes;
                        st->charge_valid = true;
                    }
                }
            }
        } else {
            s_chg_init = false;
            s_chg_valid = false;
            st->charge_valid = false;
        }
        /* 电压阈值使用校准后的有效测量值，不用舍入后的百分比决定断电。 */
        bool below_stop = voltage > 1.0f && voltage < cfg->low_stop_mv / 1000.0f;
        bool below_lock = voltage > 1.0f && voltage < cfg->low_lock_mv / 1000.0f;
        st->battery_low = below_lock;
        st->battery_critical = voltage > 1.0f && st->battery_pct <= -10;
        if (st->battery_critical) {
            set_fault_once("电量过低");
        } else if (strcmp(st->fault, "电量过低") == 0 &&
                   st->battery_pct > -5 && !st->battery_shutdown) {
            app_state_clear_fault();
        }
        if (below_stop && st->heater_on) {
            st->heater_on = false;
            st->timer_active = false;
            heater_off();
            ui_show_message("低电量保护", "已停止加热");
            ESP_LOGW(TAG, "低电压 %.2fV < %umV，停止加热", st->bus_v, cfg->low_stop_mv);
        }
        if (below_lock) {
            /* 低于锁定阈值后不再允许重新开启加热，直到电压恢复 */
            st->heater_on = false;
            st->timer_active = false;
            heater_off();
        }

        if (!heater_is_ready()) {
            set_fault_once("加热驱动异常");
        }

        /* ---- 安全联锁 ---- */
        /* 过温硬保护：主温度或电池温度 >53℃ 持续 3 秒 → 直接断电。
           电池温度平时由可配置的 batt_max_c（默认 45℃）先停加热。 */
        bool main_over = st->temp_ok && st->temp_c > HEATER_MAX_TEMP;
#if CONFIG_WANGZAI_BATT_TEMP
        bool batt_over = st->batt_temp_ok && st->batt_temp_c > HEATER_MAX_TEMP;
#else
        bool batt_over = false;
#endif
        if (main_over || batt_over) {
            if (main_over) set_fault_once("温度偏高");
            /* 过温立即停止加热，并撤销用户加热请求 */
            st->heater_on = false;
            st->timer_active = false;
            heater_off();
            if (s_overtemp_since == 0) s_overtemp_since = now;
            if (!s_overtemp_shutdown_started && now - s_overtemp_since >= 3000U) {
                s_overtemp_shutdown_started = true;
                ESP_LOGW(TAG, "温度持续高于 %.0f℃ 超过 3s（主/电池），强制关机", HEATER_MAX_TEMP);
                ui_show_overtemp_shutdown();
                vTaskDelay(pdMS_TO_TICKS(1000));
                power_off();
            }
        } else {
            s_overtemp_since = 0;
        }
        if (!st->temp_ok) {
            if (s_temp_bad_since == 0) s_temp_bad_since = now;
            if (now - s_temp_bad_since > 5000) {
                set_fault_once("温度传感器异常");
            }
        } else {
            s_temp_bad_since = 0;
        }
        if (!st->ina_ok) {
            if (s_ina_bad_since == 0) s_ina_bad_since = now;
            if (!st->ina_ignored && now - s_ina_bad_since > 5000) {
                set_fault_once("功率传感器异常");
            }
        } else {
            s_ina_bad_since = 0;
            st->ina_ignored = false;
        }
#if CONFIG_WANGZAI_BATT_TEMP
        if (st->batt_temp_ok) {
            s_batt_bad_since = 0;
            int batt_limit = cfg->batt_max_c;
            if (batt_limit < -15) batt_limit = -15;
            if (batt_limit > 50) batt_limit = 50;
            if (st->batt_temp_c > (float)batt_limit) {
                set_fault_once("电池温度过高");
                st->heater_on = false;
                st->timer_active = false;
                heater_off();
            } else if (strcmp(st->fault, "电池温度过高") == 0 &&
                       st->batt_temp_c < (float)(batt_limit - 3)) {
                app_state_clear_fault();
            } else if (strcmp(st->fault, "电池温度传感器异常") == 0) {
                app_state_clear_fault();
            }
        } else {
            if (s_batt_bad_since == 0) s_batt_bad_since = now;
            if (now - s_batt_bad_since > 10000U) {
                set_fault_once("电池温度传感器异常");
            }
        }
#else
        s_batt_bad_since = 0;
#endif
        if (st->chip_temp_ok && st->chip_temp_c > (float)cfg->chip_max_c) {
            if (s_chip_bad_since == 0) s_chip_bad_since = now;
            if (now - s_chip_bad_since > 1000U) {
                set_fault_once("主控温度过高");
                st->heater_on = false;
                st->timer_active = false;
                heater_off();
            }
            if (now - s_chip_bad_since >= 15000U) {
                ESP_LOGE(TAG, "主控温度持续高于 %d℃ 超过 15s，强制断电", (int)cfg->chip_max_c);
                ui_show_message("主控温度过高", "15秒未恢复，正在断电");
                vTaskDelay(pdMS_TO_TICKS(800));
                power_off();
            }
        } else {
            s_chip_bad_since = 0;
            if (strcmp(st->fault, "主控温度过高") == 0 &&
                (!st->chip_temp_ok || st->chip_temp_c < (float)(cfg->chip_max_c - 5))) {
                app_state_clear_fault();
            }
        }
        bool blocked = s_overvoltage || st->fault[0] != '\0';
        bool measurement_ready = reversed == cfg->current_reversed;
        if (boot_request) {
            boot_request = false;
            if (!blocked && !below_stop && measurement_ready && boot_heat_allowed(st, cfg, now)) {
                st->timer_active = cfg->timer_min > 0;
                if (st->timer_active) st->timer_end_ms = now + (uint32_t)cfg->timer_min * 60000U;
                st->heater_on = true;
                ui_toast("开机自动加热");
                ESP_LOGI(TAG, "开机自动加热，目标 %.1f℃", cfg->setpoint_c);
            } else {
                ui_toast("已跳过自动加热");
                ESP_LOGW(TAG, "开机条件不满足，已跳过自动加热");
            }
        }
        bool want = st->heater_on && !blocked && !below_stop && measurement_ready;

        /* 预约加热：到点重新检查全部联锁，不强制启动。 */
        if (st->reserve_active && (int32_t)(now - st->reserve_end_ms) >= 0) {
            bool ok = !blocked && !below_stop && measurement_ready && st->temp_ok &&
                      !(st->charging && !cfg->allow_charge_heat);
#if CONFIG_WANGZAI_BATT_TEMP
            ok = ok && st->batt_temp_ok && st->batt_temp_c <= (float)cfg->batt_max_c;
#endif
            st->reserve_active = false;
            if (ok) {
                st->heater_on = true;
                st->timer_active = cfg->timer_min > 0;
                if (st->timer_active) st->timer_end_ms = now + (uint32_t)cfg->timer_min * 60000U;
                ui_show_message("预约加热", "条件满足，开始加热");
                ESP_LOGI(TAG, "预约加热启动");
            } else {
                ui_show_message("预约加热取消", "存在故障或条件不满足");
                ESP_LOGW(TAG, "预约加热启动条件不满足");
            }
        }

        /* 充电联锁：默认充电时禁止加热，必须先关闭加热输出。 */
        if (st->charging && !cfg->allow_charge_heat && st->heater_on) {
            st->heater_on = false;
            st->timer_active = false;
            heater_off();
            ui_show_message("充电中无法加热", "断开充电后可加热");
            ESP_LOGW(TAG, "充电中，已关闭加热");
        }

        want = want && st->heater_on;

        /* 未请求加热但电池持续有 >0.8A 放电：漏电/加热丝未关；
           持续 3 秒直接切断总电源。调试模式也保留这条安全保护。 */
        if (st->ina_ok && st->duty == 0 && st->current_a > 0.8f) {
            if (s_leak_since == 0) s_leak_since = now;
            if (now - s_leak_since >= 3000U) {
                ESP_LOGE(TAG, "未加热持续 %.2fA，判定漏电/加热未关，关闭总电源",
                         st->current_a);
                set_fault_once("输出漏电");
                st->heater_on = false;
                st->timer_active = false;
                heater_off();
                ui_show_message("检测到漏电", "正在关闭总电源");
                vTaskDelay(pdMS_TO_TICKS(800));
                power_off();
            }
        } else {
            s_leak_since = 0;
        }
        if (cfg->mode != CTRL_PID) {
            s_pid_i = 0.0f;
            s_pid_seeded = false;
        }

        /* ---- 加热控制 ---- */
        uint8_t duty = 0;
        if (want && st->temp_ok) {
            float target = st->setpoint_c;
            if (cfg->mode == CTRL_REALTIME) {
                duty = (st->temp_c < target) ? 100 : 0;
            } else if (cfg->mode == CTRL_PID) {
                /* 真正的 PID：比例 + 积分 + 微分，按实际时间步长计算。
                   P 负责接近目标时线性降功率，I 补稳态损耗，D 抑制冲过头。 */
                if (!s_pid_seeded || fabsf(target - s_pid_last_target) > 0.05f) {
                    bool cold_start = (!s_pid_seeded && s_duty_applied == 0 &&
                                       st->temp_c < target - 5.0f);
                    s_pid_i = 0.0f;
                    s_pid_prev_temp = st->temp_c;
                    s_pid_last_target = target;
                    s_pid_seeded = true;
                    if (cold_start) {
                        /* 冷启动先上最高档，接近目标后再按 1W/3s 往下收 */
                        s_duty_applied = 100;
                        s_duty_update_ms = now;
                        s_no_current_grace = now + 4000;
                    }
                }
                float dt = (float)elapsed / 1000.0f;
                if (dt < 0.05f) dt = 0.05f;
                if (dt > 1.0f) dt = 1.0f;

                float err = target - st->temp_c;
                float deriv = (st->temp_c - s_pid_prev_temp) / dt;
                s_pid_prev_temp = st->temp_c;
                if (deriv > 2.0f) deriv = 2.0f;
                if (deriv < -2.0f) deriv = -2.0f;

                /* 积分限幅，避免长时间达不到目标时积分饱和 */
                float i_next = s_pid_i + 0.45f * err * dt;
                if (i_next > 25.0f) i_next = 25.0f;
                if (i_next < 0.0f) i_next = 0.0f;

                float out = 14.0f * err + i_next - 18.0f * deriv;
                if (err <= -0.8f) out = 0.0f;
                if (out > 100.0f) {
                    out = 100.0f;
                    if (err > 0.0f) i_next = s_pid_i; /* 饱和时停止积分 */
                }
                if (out < 0.0f) out = 0.0f;
                s_pid_i = i_next;

                int pwm = (int)(out + 0.5f);
                if (pwm > 100) pwm = 100;
                if (pwm < 0) pwm = 0;
                /* 接近目标时保留一个很小的保温档，避免 1A↔0 反复跳。 */
                if (pwm == 0 && err > -0.8f) pwm = 5;
                duty = (uint8_t)pwm;
            } else {
                float h = cfg->hysteresis_c > 0.05f ? cfg->hysteresis_c : 0.5f;
                if (!s_heater_want) {
                    if (st->temp_c <= target - h - 0.5f) s_heater_want = true;
                } else {
                    if (st->temp_c >= target + h) s_heater_want = false;
                }
                duty = s_heater_want ? 100 : 0;
            }
        } else {
            s_heater_want = false;
            s_pid_i = 0;
            s_pid_seeded = false;
        }

        if (want && duty > 0 && s_on_since == 0) {
            s_on_since = now;
        }
        if (duty == 0) {
            s_on_since = 0;
        }

        /* 加热无电流检测（E03）放在最终占空比确定之后统一判断，见下方。 */

        /* 3.1A 上限：先按 2.8A 目标降占空比，持续压不下去才报过流 */
        if (st->ina_ok && want && duty > 0) {
            if (st->current_a > HEATER_CURRENT_LIMIT_A) {
                int target = (int)((float)duty * HEATER_CURRENT_TARGET_A / st->current_a);
                if (target < 5) target = 5;
                if (target < s_current_cap) s_current_cap = (uint8_t)target;
                s_current_cap_ms = now;
                if (!s_current_limited) {
                    s_current_limited = true;
                    ESP_LOGW(TAG, "电流超 3.1A：限功率到 %u%%，当前 %.2fA",
                             s_current_cap, st->current_a);
                }
                if (s_oc_since == 0) s_oc_since = now;
                if (now - s_oc_since > 2000) {
                    set_fault_once("过流");
                    st->heater_on = false;
                    st->timer_active = false;
                    duty = 0;
                    heater_off();
                }
            } else {
                s_oc_since = 0;
                if (st->current_a < 2.5f && s_current_cap < 100 &&
                    now - s_current_cap_ms > 1000) {
                    s_current_cap++;
                    s_current_cap_ms = now;
                }
            }
            if (s_current_cap < duty) duty = s_current_cap;
        } else {
            s_current_cap = 100;
            s_oc_since = 0;
            s_current_limited = false;
        }

        /* 用户设置的输出功率上限：只按放电功率计算，充电时不参与；
           优先级高于 PID/输出模式，但低于过流/故障保护。 */
        if (cfg->power_limit_w > 0 && valid_voltage && want && current_a > 0.05f &&
            (duty > 0 || s_duty_last > 0)) {
            /* 一帧 INA 数据只调一次。传感器更新慢于温控任务。 */
            if (ina_ms != s_power_ina_ms) {
                s_power_ina_ms = ina_ms;
                float limit = (float)cfg->power_limit_w;
                if (power_w > limit) {
                    int applied = s_duty_last ? s_duty_last : duty;
                    int target = (int)(applied * limit / power_w);
                    if (target < 5) target = 5;
                    if (target < s_power_cap) s_power_cap = target;
                    s_power_cap_ms = now;
                    s_no_current_grace = now + 5000;
                } else if (power_w < limit - 0.3f && s_power_cap < 100 &&
                           now - s_power_cap_ms > 700U) {
                    s_power_cap += (s_power_cap < 95) ? 2 : 1;
                    s_power_cap_ms = now;
                    s_no_current_grace = now + 5000;
                }
            }
            if (s_power_cap < duty) duty = (uint8_t)s_power_cap;
        } else {
            s_power_cap = 100;
        }

        /* PID 输出按“功率台阶”缓慢变化：约每 3 秒 1W（6%），
           降功率 1W/3s；明显超调时允许 2W/3s。过流/故障/停止直接归零。 */
        if (cfg->mode == CTRL_PID && want && !blocked && st->heater_on) {
            if (now - s_duty_update_ms >= 3000U) {
                s_duty_update_ms = now;
                if (s_duty_applied < duty) {
                    int step = 6;
                    s_duty_applied += (duty - s_duty_applied > step) ? step : (duty - s_duty_applied);
                } else if (s_duty_applied > duty) {
                    int step = (duty == 0 || s_duty_applied - duty > 20) ? 12 : 6;
                    s_duty_applied -= (s_duty_applied - duty > step) ? step : (s_duty_applied - duty);
                }
            }
            /* 正常调温缓变，保护降档立即生效。 */
            if (s_duty_applied > s_current_cap) s_duty_applied = s_current_cap;
            if (s_duty_applied > s_power_cap) s_duty_applied = s_power_cap;
            duty = (uint8_t)s_duty_applied;
        } else {
            s_duty_applied = duty;
            s_duty_update_ms = now;
        }

        /* 直驱供电：只通过加热 PWM 调节电池根部净功率，不是物理旁路。
           模式1目标0W（允许±0.5W，最高1W）；模式2目标负功率慢充。 */
        bool direct_active = cfg->direct_mode > 0 && cfg->allow_charge_heat &&
                             st->charging && want &&
                             st->temp_ok && st->temp_c < st->setpoint_c - 0.3f;
        st->direct_active = direct_active;
        st->direct_target_w = cfg->direct_mode == 1 ? 0.0f : -(float)cfg->direct_charge_w;
        if (direct_active) {
            /* 慢调：每 800ms 最多 2%–4%，滤波更重。
               原来 600ms 调 6%，一次拉太多，功率过冲后又被当成“突降”，
               既抖又容易误触发 E03。 */
            s_direct_power += 0.12f * (st->power_w - s_direct_power);
            if (s_direct_duty < 0) s_direct_duty = duty;
            if (now - s_direct_ms >= 800U) {
                s_direct_ms = now;
                float err = st->direct_target_w - s_direct_power;
                int step = 2;
                if (fabsf(err) > 2.0f) step = 3;
                if (fabsf(err) > 5.0f) step = 4;
                if (err < -0.4f) s_direct_duty -= step;
                else if (err > 0.4f) s_direct_duty += step;
                if (cfg->direct_mode == 1 && s_direct_power > 1.0f) s_direct_duty -= 1;
                if (s_direct_duty < 0) s_direct_duty = 0;
                if (s_direct_duty > 100) s_direct_duty = 100;
                ESP_LOGI(TAG, "直驱 net=%.2fW target=%.2fW duty=%d%%",
                         s_direct_power, st->direct_target_w, s_direct_duty);
            }
            duty = (uint8_t)s_direct_duty;
            if (s_current_cap < duty) duty = (uint8_t)s_current_cap;
            if (s_power_cap < duty) duty = (uint8_t)s_power_cap;

            /* 直驱时占空比已经压到最低，功率却还是正的：
               说明充电器被拔掉了，恢复“未充电”状态并退出直驱。 */
            if (s_direct_duty <= 2 && st->power_w > 0.15f) {
                if (s_direct_unplug_ms == 0) {
                    s_direct_unplug_ms = now;
                } else if (now - s_direct_unplug_ms >= 3000U) {
                    s_direct_unplug_ms = 0;
                    s_charge_latched = false;
                    st->charging = false;
                    s_sudden_drop_count = 0;
                    ESP_LOGW(TAG, "直驱时占空比最低仍有输出，判定充电器已拔出");
                }
            } else {
                s_direct_unplug_ms = 0;
            }
        } else {
            s_direct_duty = -1;
            s_direct_power = st->power_w;
            s_direct_unplug_ms = 0;
        }

        /* 高功率加热时充电电流可能被正向净电流掩盖。只有检测到
           “占空比稳定但功率突然腰斩”才短暂关断，等 INA219 出新的采样再判断。
           不做例行停顿：那会让智控模式每分钟突然关断 MOS 一秒多。 */
        if (s_chg_probe_next == 0) s_chg_probe_next = now + 60000U;
        if (st->ina_ok && now - s_last_power_ms >= 500U) {
            float drop = s_last_power - st->power_w;
            bool stable_duty = abs((int)duty - s_last_duty) <= 8;
            /* 3 秒功率包络：实时/回差模式本来就在通断，功率归零是正常现象，
               不能当成充电器插入或加热回路故障。 */
            bool smooth_power = (s_p_win_max - s_p_win_min) <= s_p_win_max * 0.4f;
            if (want && !st->charging &&
                (!cfg->allow_charge_heat || cfg->direct_mode > 0) &&
                smooth_power && stable_duty && s_last_power > 4.0f &&
                st->power_w < s_last_power * 0.45f && drop > 3.0f) {
                s_chg_probe_next = now;
                s_chg_probe_from_drop = true;
                ESP_LOGW(TAG, "功率突降 %.2fW→%.2fW，暂停加热检测充电/回路",
                         s_last_power, st->power_w);
            }
            /* 包络更新放在判定之后，避免这次掉功率把窗口本身判成不平稳 */
            if (now - s_p_win_ms >= 3000U) {
                s_p_win_ms = now;
                s_p_win_min = st->power_w;
                s_p_win_max = st->power_w;
            } else {
                if (st->power_w < s_p_win_min) s_p_win_min = st->power_w;
                if (st->power_w > s_p_win_max) s_p_win_max = st->power_w;
            }
            s_last_power = st->power_w;
            s_last_duty = duty;
            s_last_power_ms = now;
        }
        if (!want || !st->heater_on || st->charging) s_chg_probe_from_drop = false;
        if (s_chg_probe_active) {
            bool fresh = st->ina_ms >= s_chg_probe_start;
            if ((int32_t)(now - s_chg_probe_until) >= 0 && fresh) {
                s_chg_probe_active = false;
                s_charge_latched = (st->current_a < -0.05f);
                st->charging = s_charge_latched;
                if (s_chg_probe_from_drop && !s_charge_latched &&
                    cfg->direct_mode == 0 && cfg->mode == CTRL_PID) {
                    if (++s_sudden_drop_count >= 2) {
                        s_sudden_drop_count = 0;
                        set_fault_once("加热异常");
                        ESP_LOGW(TAG, "功率突降且关断后电流非负，判定加热回路异常");
                    }
                } else if (s_charge_latched) {
                    s_sudden_drop_count = 0;
                }
                s_chg_probe_from_drop = false;
            } else {
                duty = 0;
            }
        /* 只在“功率突然腰斩”时才暂停加热去测充电，不再每 60 秒例行停顿。
           例行停顿会让智控模式每隔一分钟关断 MOS 一秒多，看起来像突然断电，
           采样落在停顿窗口里还会被误当成断流。 */
        } else if (want && !st->charging && s_chg_probe_from_drop &&
                   (!cfg->allow_charge_heat || cfg->direct_mode > 0) &&
                   (int32_t)(now - s_chg_probe_next) >= 0) {
            s_chg_probe_active = true;
            s_chg_probe_start = now;
            s_chg_probe_until = now + 700U;
            s_chg_probe_next = now + 60000U;
            duty = 0;
        }

        /* ---- 加热无电流检测（E03）----
           规则：占空比稳定 3 秒以上、功率波动在允许范围内、连续多个“新鲜”
           INA219 采样都没有电流，才认为加热回路可能断路。
           第一次命中只暂停 2 秒复测，电流恢复就继续运行；再次命中才记 E03。
           灵敏度 1–10（网页“更多设置”，默认 3）：越大越容易报，越小越稳。 */
        if (!st->heater_on) {
            st->heater_current_seen = false;
            st->heater_interrupted = false;
            st->heater_ignored = false;
            s_heat_low_n = 0;
            s_heat_low_ms = 0;
            s_heat_retest = false;
        } else {
            uint8_t sens = cfg->heater_sens;
            if (sens < 1) sens = 1;
            if (sens > 10) sens = 10;
            const float k = (float)(sens - 1) / 9.0f;             /* 0 稳 → 1 灵 */
            float low_a = 0.04f + 0.08f * k;                      /* 0.04–0.12A */
            int need_n = 20 - (int)(14.0f * k);                   /* 20–6 个采样 */
            uint32_t need_ms = 14000U - (uint32_t)(10000.0f * k); /* 14–4s */
            float ripple_lim = 1.0f + 2.0f * k;                   /* 1–3W */

            /* 5 秒窗口内的功率波动 */
            if (now - s_heat_ripple_ms >= 5000U) {
                s_heat_ripple_ms = now;
                s_heat_ripple_min = st->power_w;
                s_heat_ripple_max = st->power_w;
            } else {
                if (st->power_w < s_heat_ripple_min) s_heat_ripple_min = st->power_w;
                if (st->power_w > s_heat_ripple_max) s_heat_ripple_max = st->power_w;
            }
            float ripple = s_heat_ripple_max - s_heat_ripple_min;

            if (duty != s_duty_last) s_duty_stable_since = now;
            bool duty_stable = (now - s_duty_stable_since) >= 3000U;
            bool cand = want && st->ina_ok && !st->charging && !s_chg_probe_active &&
                        !st->heater_ignored && duty >= 30 && duty_stable &&
                        now >= s_no_current_grace;

            if (!cand) {
                s_heat_low_n = 0;
                s_heat_low_ms = 0;
            } else if (st->ina_ms != s_heat_ina_ms) {
                /* 每个 INA219 新采样只计一次，避免同一次读数被循环重复累加 */
                s_heat_ina_ms = st->ina_ms;
                bool low = st->current_a < low_a;
                if (low && ripple <= ripple_lim) {
                    if (s_heat_low_n == 0) s_heat_low_ms = now;
                    if (s_heat_low_n < 200) s_heat_low_n++;
                } else {
                    s_heat_low_n = 0;
                    s_heat_low_ms = 0;
                    if (!low) {
                        st->heater_current_seen = true;
                        s_heat_retest = false;   /* 电流回来了，复测通过 */
                    }
                }
            }

            /* 完全没电流时允许更快确认 */
            bool dead = st->current_a < 0.01f && duty >= 80 && ripple <= ripple_lim;
            int n_req = dead ? 4 : need_n;
            uint32_t ms_req = dead ? 2500U : need_ms;

            if (s_heat_low_n >= n_req && s_heat_low_ms &&
                (now - s_heat_low_ms) >= ms_req) {
                if (!s_heat_retest) {
                    s_heat_retest = true;
                    s_heat_retest_ms = now;
                    s_heat_low_n = 0;
                    s_heat_low_ms = 0;
                    ESP_LOGW(TAG, "加热电流持续偏低（灵敏度 %u），暂停 2 秒复测", sens);
                } else {
                    st->heater_interrupted = true;
                    set_fault_once("加热异常");
                    ESP_LOGW(TAG, "复测仍无电流，判定加热回路异常");
                    s_heat_retest = false;
                    s_heat_low_n = 0;
                    s_heat_low_ms = 0;
                    duty = 0;
                }
            }
            /* 复测：强制关断 2 秒，看电流是否恢复 */
            if (s_heat_retest && (now - s_heat_retest_ms) < 2000U) duty = 0;
        }

        /* 在写 PWM 前复核联锁，避免 PID 或直驱延续上次的输出。 */
        if (!want || !st->heater_on || st->fault[0] || st->sample_reversed != cfg->current_reversed) {
            duty = 0;
        }
        if (duty != s_duty_last) {
            /* PID 正在爬升/回落时允许电流暂态；稳定后才做断流判断。 */
            s_no_current_grace = now + 5000;
        }
        s_duty_last = duty;

        st->current_limited = s_current_limited;
        heater_set_duty(duty);
        st->duty = duty;

        /* 关断后仍有明显电流，判断为 MOSFET/加热回路失控 */
        if (st->ina_ok && duty == 0 && st->current_a > HEATER_STUCK_CURRENT_A) {
            if (s_stuck_since == 0) s_stuck_since = now;
            if (now - s_stuck_since > 1500) {
                set_fault_once("加热失控");
                st->heater_on = false;
                st->timer_active = false;
                heater_off();
                st->duty = 0;
            }
        } else {
            s_stuck_since = 0;
        }

        /* 单次输出从开启加热计时到任意原因停止；累计输出只在本次运行内累加。 */
        bool output_active = st->heater_on && !st->fault[0] && !st->battery_low;
        if (output_active && !s_output_active) {
            s_session_ms = 0;
            s_output_active = true;
        }
        if (output_active) {
            s_session_ms += elapsed;
            s_total_ms += elapsed;
            st->session_s = s_session_ms / 1000;
            st->total_output_s = s_total_ms / 1000;
        } else if (s_output_active) {
            st->last_output_s = s_session_ms / 1000;
            st->session_s = st->last_output_s;
            s_output_active = false;
        }

        /* ---- 定时关机 ---- */
        if (st->timer_active) {
            if ((int32_t)(now - st->timer_end_ms) >= 0) {
                st->timer_active = false;
                st->heater_on = false;
                heater_off();
                st->duty = 0;
                if (cfg->timer_action == 0) {
                    ESP_LOGI(TAG, "定时结束：已停止加热，系统保持运行");
                    ui_show_message("定时结束", "已停止加热");
                } else {
                    ESP_LOGW(TAG, "定时关机：先停加热，再切断总电源");
                    ui_show_message("定时关机", "正在关闭电源");
                    vTaskDelay(pdMS_TO_TICKS(800));
                    power_off();
                }
            }
        }

        /* ---- 剩余时间：电压+电流+斜率混合估算 ----
           电压先做低通，再用充放电电流补偿内阻压降；斜率取 5 分钟窗口，
           平台期或电流不稳时回退到“标称容量×OCV电量/平均电流”。 */
        if (!s_est_init) {
            s_est_init = true;
            s_est_vf = st->bus_v;
            s_est_if = st->current_a;
            s_est_last_vf = s_est_vf;
            s_est_last_if = s_est_if;
        } else {
            s_est_vf += 0.10f * (st->bus_v - s_est_vf);
            s_est_if += 0.10f * (st->current_a - s_est_if);
        }
        if (s_est_if != 0.0f) {
            float di = s_est_if - s_est_last_if;
            float dv = s_est_vf - s_est_last_vf;
            if (fabsf(di) > 0.30f) {
                float r = -dv / di;
                if (r > 0.02f && r < 0.50f) s_est_r = s_est_r * 0.90f + r * 0.10f;
            }
            s_est_last_if = s_est_if;
            s_est_last_vf = s_est_vf;
        }
        if (now - s_est_hist_ms >= 1000U) {
            s_est_hist_ms = now;
            s_est_vhist[s_est_idx] = (int16_t)(s_est_vf * 1000.0f);
            s_est_ihist[s_est_idx] = (int16_t)(s_est_if * 1000.0f);
            s_est_idx = (s_est_idx + 1) % 900;
            if (s_est_count < 900) s_est_count++;
        }
        /* 电量百分比滑动窗口，仅记录真实加热、非充电阶段。 */
        if (st->heater_on && !st->charging && st->ina_ok &&
            now - s_soc_sample_ms >= 30000U) {
            s_soc_sample_ms = now;
            s_soc_hist[s_soc_idx] = (float)st->battery_pct;
            s_soc_hist_ms[s_soc_idx] = now;
            s_soc_idx = (s_soc_idx + 1) % SOC_WIN;
            if (s_soc_count < SOC_WIN) s_soc_count++;
        }

        if (!st->ina_ok || st->charging || s_est_if < 0.08f) {
            if (st->charging) st->remaining_valid = false;
            else if ((int32_t)(now - s_est_hold_until) >= 0 && st->remaining_valid) {
                /* 保持上一次有效结果 2 分钟，避免刚停加热就跳 99h */
            } else {
                st->remaining_valid = false;
            }
        } else {
            float slope = 0, avg_i = s_est_if, range_a = 0;
            bool have_slope = est_window_slope(300, &slope, &avg_i, &range_a);
            if (!have_slope || range_a > 0.6f) {
                float s60, a60, r60;
                if (est_window_slope(60, &s60, &a60, &r60) && r60 <= 0.6f) {
                    slope = s60; avg_i = a60; range_a = r60; have_slope = true;
                } else {
                    have_slope = false;
                }
            }
            if (avg_i < 0.08f) avg_i = s_est_if;
            float ocv_mv = (s_est_vf + s_est_if * s_est_r) * 1000.0f;
            if (ocv_mv < 6000.0f) ocv_mv = 6000.0f;
            if (ocv_mv > BATT_FULL_MV) ocv_mv = BATT_FULL_MV;
            int soc = est_soc_from_ocv(ocv_mv);
            float t_cap = 0.0f;
            if (soc > 0 && avg_i > 0.08f) {
                t_cap = (float)soc / 100.0f * (float)cfg->batt_capacity_mah /
                        avg_i * 60.0f;
            }
            float t_pct = 0.0f;
            if (s_soc_count >= 4) {
                int oldest = (s_soc_idx + SOC_WIN - s_soc_count) % SOC_WIN;
                uint32_t dt = now - s_soc_hist_ms[oldest];
                float drop = s_soc_hist[oldest] - (float)st->battery_pct;
                if (dt >= 120000U && dt <= 900000U && drop >= 1.0f) {
                    float rate = drop / ((float)dt / 60000.0f);
                    if (rate > 0.01f) {
                        t_pct = (float)st->battery_pct / rate;
                    }
                }
            }
            float t = t_cap;
            if (t_pct > 0.5f) {
                if (t > 0.5f) t = t * 0.55f + t_pct * 0.45f;
                else t = t_pct;
            }
            if (have_slope && slope < -0.6f && slope > -30.0f &&
                s_est_vf * 1000.0f > (float)cfg->low_stop_mv) {
                float t_slope = (s_est_vf * 1000.0f - (float)cfg->low_stop_mv) / -slope;
                if (t_slope > 0.5f && t_cap > 0.5f &&
                    t_slope > t_cap * 0.25f && t_slope < t_cap * 5.0f) {
                    t = t_slope * 0.70f + t_cap * 0.30f;
                }
            }
            if (t > 0.5f) {
                if (t < 1.0f) t = 1.0f;
                if (t > 6039.0f) t = 6039.0f;
                if (s_est_smooth <= 0.0f) s_est_smooth = t;
                else s_est_smooth = s_est_smooth * 0.70f + t * 0.30f;
                st->remaining_min = s_est_smooth;
                st->remaining_valid = true;
                s_est_hold_until = now + 120000U;
            } else if ((int32_t)(now - s_est_hold_until) >= 0 && st->remaining_valid) {
                /* 保持旧值 */
            } else {
                st->remaining_valid = false;
            }
        }

        if (now - s_last_batt_log >= 60000) {
            s_last_batt_log = now;
            char rem[16];
            if (st->remaining_min >= 6039.0f) {
                strlcpy(rem, "99h99m", sizeof(rem));
            } else {
                int rm = (int)st->remaining_min;
                snprintf(rem, sizeof(rem), "%dh%02dm", rm / 60, rm % 60);
            }
            ESP_LOGW("电量", "滤波=%.3fV 电流=%.2fA 剩余=%s 有效=%d",
                     s_est_vf, s_est_if, rem,
                     st->remaining_valid ? 1 : 0);
        }

        /* ---- 故障自动恢复 ---- */
        if (st->fault[0]) {
            if (strcmp(st->fault, "温度偏高") == 0 && st->temp_ok && st->temp_c < 45.0f) {
                app_state_clear_fault();
            } else if (strcmp(st->fault, "温度传感器异常") == 0 && st->temp_ok) {
                app_state_clear_fault();
            } else if (strcmp(st->fault, "功率传感器异常") == 0 &&
                       (st->ina_ok || st->ina_ignored)) {
                app_state_clear_fault();
            }
        }

        /* 严重故障持续 15 秒仍未恢复：记录并直接切断整机电源。 */
        if (fault_is_severe(st->fault)) {
            if (s_severe_since == 0) s_severe_since = now;
            if (now - s_severe_since >= 15000U) {
                ESP_LOGE(TAG, "严重故障 %s 持续15秒，强制断电", st->fault);
                ui_show_message("严重故障", "15秒未恢复，正在断电");
                vTaskDelay(pdMS_TO_TICKS(800));
                power_off();
            }
        } else {
            s_severe_since = 0;
        }

        st->uptime_s = now / 1000;

        if (now - s_last_data_log >= 1000) {
            s_last_data_log = now;
            const char *mode = st->mode == CTRL_REALTIME ? "实时"
                             : (st->mode == CTRL_PID ? "智控" : "回差");
            const char *state = st->fault[0] ? "故障"
                              : (st->battery_low ? "低电"
                              : (st->duty > 0 ? "加热"
                              : (st->heater_on ? "保温" : "关闭")));
            int left_min = -1;
            if (st->timer_active) {
                int32_t ms = (int32_t)(st->timer_end_ms - now);
                left_min = ms > 0 ? (int)(ms / 60000) : 0;
            }
            char timer[16];
            if (st->timer_active) {
                snprintf(timer, sizeof(timer), "%d分", left_min);
            } else {
                strlcpy(timer, "关", sizeof(timer));
            }
            ESP_LOGI("系统", "状态=%s 模式=%s 目标=%.1f 占空=%u 定时=%s 电量=%d%% 网页=%d 网络=%d 云端=%d",
                     state, mode, st->setpoint_c, st->duty, timer,
                     st->battery_pct, config_get()->web_enabled ? 1 : 0,
                     st->wifi_connected ? 1 : 0, st->cloud_state);
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void control_start(bool auto_heat)
{
    xTaskCreate(control_task, "control", 4096, auto_heat ? config_get() : NULL, 7, NULL);
}














