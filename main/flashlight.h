#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void flashlight_init(void);
void flashlight_apply(void);
void flashlight_set(bool on, uint8_t brightness, bool sos);
/* 故障/警告指示灯：直接驱动 PWM，不改配置、不走渐亮，避免闪一下就灭 */
void flashlight_indicator(bool on);

#ifdef __cplusplus
}
#endif
