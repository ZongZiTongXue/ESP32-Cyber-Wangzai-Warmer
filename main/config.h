#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char device_name[33];

    float setpoint_c;
    uint8_t mode;            /* ctrl_mode_t */
    float hysteresis_c;
    float temp_offset_c;
    int voltage_offset_mv;
    int current_offset_ma;
    uint16_t timer_min;
    uint16_t low_stop_mv;     /* 低于此值停止加热 */
    uint16_t low_lock_mv;     /* 低于此值禁止再次加热 */
    uint16_t shutdown_mv;     /* 低于此值直接关闭系统 */
    uint8_t timer_action;     /* 0=只停加热，1=停加热并断电 */
    uint8_t power_limit_w;    /* 0=OFF，1..30W */
    bool allow_charge_heat;   /* 充电时允许加热，默认关闭 */
    uint8_t direct_mode;      /* 0=关，1=轻耗电直驱，2=慢充直驱 */
    uint8_t direct_charge_w;  /* 慢充直驱目标充电功率 1..15W */
    uint16_t reserve_min;     /* 预约加热延迟，0=关闭 */
    uint8_t ds18b20_level;    /* 1..10，默认 6 */
    uint8_t heater_sens;      /* 加热异常检测灵敏度 1..10，默认 3，越大越容易报 */
    int16_t batt_max_c;       /* 加热时允许的最高电池温度，-15..50，默认 45 */
    int16_t chip_max_c;       /* 主控温度上限，40..100，默认 65 */
    uint16_t batt_capacity_mah; /* 标称容量，默认 5200 */
    uint16_t screen_off_s;
    bool rotate180;
    uint8_t contrast;

    bool web_enabled;
    bool wifi_enabled;
    char ssid[33];
    char pass[65];

    uint8_t cloud_protocol;  /* 0 off, 1 open, 2 official */
    char api_key[96];
    char enroll_token[96];
    char uapi_key[96];       /* UAPI 天气接口密钥，uapi- 开头 */
    char weather_city[64];   /* 留空按 IP 定位；可填 合肥市/安徽省合肥市/合肥市瑶海区 */
    uint16_t report_s;

    int16_t min_temp;
    int16_t max_temp;
    int16_t step_temp;

    bool debug_mode;
    bool pin_enabled;
    char pin[8];
    uint8_t theme;

    bool flash_on;
    uint8_t flash_bright;
    bool flash_sos;
} config_t;

void config_init(void);
void config_load(void);
void config_save(void);
void config_reset_defaults(bool keep_wifi);
config_t *config_get(void);

#ifdef __cplusplus
}
#endif


