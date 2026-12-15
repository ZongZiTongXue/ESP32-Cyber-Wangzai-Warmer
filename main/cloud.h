#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void cloud_init(void);
void cloud_on_network(bool up);
void cloud_clear_credentials(void);
void cloud_action(const char *action);
bool cloud_is_active(void);
const char *cloud_state_text(void);

#ifdef __cplusplus
}
#endif
