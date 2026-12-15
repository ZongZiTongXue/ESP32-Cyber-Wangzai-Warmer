#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BTN_NONE = 0,
    BTN_K1_SHORT,
    BTN_K2_SHORT,
    BTN_K1_LONG,
    BTN_K2_LONG,
    BTN_K1_LONG2,
    BTN_K2_LONG2,
    BTN_COMBO,
} btn_event_t;

void buttons_init(void);
bool buttons_get_event(btn_event_t *ev, uint32_t timeout_ms);
bool buttons_any_down(void);

#ifdef __cplusplus
}
#endif
