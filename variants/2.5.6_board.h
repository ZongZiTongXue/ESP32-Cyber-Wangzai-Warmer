#pragma once

#include "driver/gpio.h"

/* ESP32-C3 SuperMini / C3-Mini，4MB Flash，旧版 PCB */
#define BOARD_HW_VERSION   "2.5.6"
#define BOARD_OTA_TAG      "WZ-HW-2.5.6"

#define PIN_I2C_SDA        3
#define PIN_I2C_SCL        4
#define PIN_DS18B20        5
#define PIN_BATT_TEMP      2   /* 电池温度传感器预留，默认功能关闭 */
#define PIN_HEATER         6   /* 旧版 PCB 加热 PWM，高有效 */
#define PIN_HEATER_AUX     0   /* 新版 PCB 加热 PWM，高有效 */
#define HEATER_AUX_INVERT  0   /* GPIO0 非 strapping，默认低 */
#define PIN_KEY1           7
#define PIN_KEY2           9   /* 复用 BOOT 键 */
#define PIN_FLASHLIGHT     1   /* 手电筒 PWM */
#define PIN_LED            8
#define PIN_BOOT           9
#define PIN_POWER          10  /* 自锁电源控制：低脉冲关机，默认高 */

#define BOARD_I2C_PORT     I2C_NUM_0
#define BOARD_I2C_HZ       400000

#define OLED_ADDR          0x3C
#define INA219_ADDR        0x40

#define BATT_CELLS         2
#define BATT_FULL_MV       8300
#define BATT_EMPTY_MV      6300
#define BATT_CAPACITY_MAH  5200

#define HEATER_MAX_TEMP    53.0f
#define HEATER_MIN_MV      6300







