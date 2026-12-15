#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t heater_init(void);
bool heater_is_ready(void);
void heater_set_duty(uint8_t percent);
void heater_off(void);
bool heater_is_on(void);

#ifdef __cplusplus
}
#endif
