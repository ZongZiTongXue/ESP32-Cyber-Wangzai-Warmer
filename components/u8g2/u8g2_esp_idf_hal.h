#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "u8g2.h"

#ifdef __cplusplus
extern "C" {
#endif

uint8_t u8x8_byte_esp_idf_i2c(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr);
uint8_t u8x8_gpio_and_delay_esp_idf(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr);

esp_err_t u8g2_esp_idf_i2c_init(u8g2_t *u8g2, i2c_master_bus_handle_t bus,
                                uint8_t addr7, const u8g2_cb_t *rotation,
                                uint32_t speed_hz);

#ifdef __cplusplus
}
#endif
