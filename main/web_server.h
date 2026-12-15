#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void web_server_init(void);
void web_server_start(bool force);
void web_server_set_enabled(bool enabled);
void web_server_on_network(bool up);

#ifdef __cplusplus
}
#endif
