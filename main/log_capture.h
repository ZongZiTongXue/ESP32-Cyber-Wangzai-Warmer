#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void log_capture_init(void);
size_t log_capture_read(char *out, size_t len);

#ifdef __cplusplus
}
#endif
