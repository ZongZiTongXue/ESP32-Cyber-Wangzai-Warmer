#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void weather_init(void);
void weather_on_network(bool up);
void weather_request_now(void);

/* 返回 false 表示还没有成功数据；buf 内容为不含“天气：”的展示文本。 */
bool weather_get_text(char *buf, size_t len);
bool weather_attempted(void);
int weather_http_status(void);

#ifdef __cplusplus
}
#endif
