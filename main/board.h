#pragma once

#include "sdkconfig.h"
#define WANGZAI_HAS_BATT_TEMP (CONFIG_WANGZAI_BATT_TEMP && !CONFIG_WANGZAI_BOARD_PCB_2_5_6)

#if CONFIG_WANGZAI_BOARD_PCB_2_5_6
#include "board_legacy_local.h"
#else
#include "driver/gpio.h"

/* ESP32-C3 SuperMini / C3-Mini，4MB Flash，新版 PCB */
#define BOARD_HW_VERSION   "3.0.0"
#define BOARD_OTA_TAG      "WZ-HW-3.0.0"

#define PIN_I2C_SDA        3
#define PIN_I2C_SCL        4
#define PIN_DS18B20        5
#define PIN_BATT_TEMP      2   /* 电池仓 DS18B20，外部 4.7k 上拉到 3V3 */
#define PIN_HEATER         10  /* 新版：GPIO10 加热 PWM，高有效 */
#define PIN_HEATER_AUX     (-1)
#define HEATER_AUX_INVERT  0
#define PIN_KEY1           7
#define PIN_KEY2           0   /* 新版：K2 独立 GPIO0，不再复用 BOOT */
#define PIN_FLASHLIGHT     1   /* 手电筒 PWM */
#define PIN_LED            8
#define PIN_BOOT           9   /* 新版：BOOT 独立 GPIO9 */
#define PIN_POWER          6   /* 新版：GPIO6 自锁电源，高保持，低脉冲关机 */

#define BOARD_I2C_PORT     I2C_NUM_0
#define BOARD_I2C_HZ       400000

#define OLED_ADDR          0x3C
#define INA219_ADDR        0x40

#define BATT_CELLS         2
#define BATT_FULL_MV       8400
#define BATT_EMPTY_MV      6300
#define BATT_CAPACITY_MAH  5200

#define HEATER_MAX_TEMP    53.0f
#define HEATER_MIN_MV      6300
#endif
