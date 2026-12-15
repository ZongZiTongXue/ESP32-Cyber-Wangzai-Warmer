#pragma once

#include <stdbool.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float shunt_mv;    /* 分流电阻压降 mV */
    float bus_v;       /* INA219 母线电压（VIN-，未补偿） */
    float battery_v;   /* 母线 + I×0.1Ω（只补分流，不含线损） */
    float current_a;   /* 放电为正 */
    float power_w;
} ina219_data_t;

esp_err_t ina219_init(i2c_master_bus_handle_t bus, uint8_t addr);
/* 芯片掉电/复位会丢配置，重新写 CONFIG + CAL 即可恢复，不用重启整机 */
esp_err_t ina219_rewrite_config(void);
bool ina219_read(ina219_data_t *out);

#ifdef __cplusplus
}
#endif



