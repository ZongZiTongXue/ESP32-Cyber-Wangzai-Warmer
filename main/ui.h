#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_init(i2c_master_bus_handle_t bus);
bool ui_boot_frame(uint32_t elapsed_ms);
#define UI_BOOT_MS 1950U
void ui_task_start(void);
void ui_toast(const char *text);
void ui_notice(const char *text);
void ui_show_message(const char *title, const char *line);
void ui_show_shutdown(void);
void ui_show_overtemp_shutdown(void);
void ui_show_provision(bool on);
void ui_wake(void);
void ui_set_rotation(bool rotate);
void ui_set_contrast(uint8_t contrast);

#ifdef __cplusplus
}
#endif

