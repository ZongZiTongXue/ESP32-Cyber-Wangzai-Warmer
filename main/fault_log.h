#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FAULT_LOG_MAX 20

typedef struct {
    int64_t epoch;           /* 0 = 时间未同步 */
    uint32_t uptime_s;       /* 发生时的运行时间 */
    char code[8];            /* "E 03" */
    char title[24];          /* "加热异常" */
    char detail[64];         /* 可能原因 */
} fault_log_entry_t;

void fault_log_init(void);
void fault_log_add(const char *title, const char *detail);
void fault_log_clear(void);
int fault_log_count(void);
bool fault_log_get(int index, fault_log_entry_t *out);   /* 0 = 最新 */

const char *fault_code_name(const char *title);
const char *fault_cause_text(const char *title, bool interrupted);

#ifdef __cplusplus
}
#endif
