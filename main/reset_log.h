#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RESET_LOG_MAX 30

void reset_log_init(void);
void reset_log_clear(void);
int reset_log_count(void);
bool reset_log_get(int index, uint8_t *code);   /* 0 = 最新 */

const char *reset_log_reason_name(uint8_t code);
bool reset_log_is_abnormal(uint8_t code);

#ifdef __cplusplus
}
#endif
