#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t board_i2c_init(i2c_master_bus_handle_t *out_bus);
/* 从设备把 SDA 拉死时恢复总线（约 10 秒一次即可，不要频繁调用） */
esp_err_t board_i2c_reset(void);

#ifdef __cplusplus
}
#endif
