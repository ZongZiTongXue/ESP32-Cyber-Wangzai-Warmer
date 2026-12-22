#pragma once

#include "config.h"

#define INA_SHUNT_OHM 0.1f

/* INA219 母线读数取自 VIN-。反接时此端已在电池侧，不再补偿分流压降。 */
static inline float battery_terminal_v(float bus_v, float raw_a, bool reversed)
{
    return reversed ? bus_v : bus_v + raw_a * INA_SHUNT_OHM;
}

static inline float calibrated_current_a(float raw_a, bool reversed, int offset_ma)
{
    return (reversed ? -raw_a : raw_a) + offset_ma / 1000.0f;
}

/* 首次有效读数越线就停热。无效采样或手动清除故障均不能解除过压联锁。 */
static inline bool overvoltage_latched(bool latched, bool valid, float volts, const config_t *cfg)
{
    if (!valid) return latched;
    int limit = cfg->overvoltage_mv;
    if (limit < MIN_OVERVOLTAGE_MV || limit > MAX_OVERVOLTAGE_MV) limit = MAX_OVERVOLTAGE_MV;
    /* 以分流补偿的最小单位 10 µV 比较。2100 × 0.004f 略大于 8.40f。 */
    int measured = (int)(volts * 100000.0f + 0.5f);
    return measured > (limit - (latched ? 100 : 0)) * 100;
}

static inline bool must_power_off(bool valid, float volts, const config_t *cfg)
{
    return valid && (volts < MIN_SHUTDOWN_MV / 1000.0f || volts < cfg->shutdown_mv / 1000.0f);
}

/* 掉压立即暂停。回升后持续 5 秒且高出低电线 100 mV 才恢复，避免反复连接。 */
static inline bool pause_network(bool paused, bool valid, float volts, int empty_mv,
                                 const config_t *cfg, uint32_t now, uint32_t *since)
{
    int limit = cfg->low_stop_mv > empty_mv ? cfg->low_stop_mv : empty_mv;
    if (!valid || volts < (limit + 100) / 1000.0f) {
        *since = 0;
        return paused || (valid && volts <= limit / 1000.0f);
    }
    if (!paused) return false;
    if (!*since) *since = now;
    return now - *since < 5000U;
}
