#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t ds18b20_init(int gpio_num);
esp_err_t ds18b20_config_gpio(int gpio_num);
esp_err_t ds18b20_set_resolution_gpio(int gpio_num, int level);
/* 启动一次转换（12bit，需要约 750ms） */
bool ds18b20_start_conversion(void);
bool ds18b20_start_conversion_gpio(int gpio_num);
/* 读取最近一次转换结果 */
bool ds18b20_read_temp(float *temp_c);
bool ds18b20_read_temp_gpio(int gpio_num, float *temp_c);
/* 读 ROM 校验家族码 + CRC，用来区分“真的接了传感器”和总线悬空/假读数 */
bool ds18b20_present_gpio(int gpio_num);
bool ds18b20_present(void);

#ifdef __cplusplus
}
#endif
