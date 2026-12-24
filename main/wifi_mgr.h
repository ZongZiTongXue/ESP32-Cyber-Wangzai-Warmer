#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void wifi_mgr_init(void);
void wifi_mgr_apply_tx_power(void);
/* 网络模块是否已经初始化完成：屏幕比网络先启动，这期间禁止碰 WiFi 接口 */
bool wifi_mgr_ready(void);
void wifi_mgr_start_sntp(void);
void wifi_mgr_enable_sta(void);
void wifi_mgr_disable_sta(void);
void wifi_mgr_enter_provisioning(void);
void wifi_mgr_force_ap(void);
void wifi_mgr_connect_or_ap(void);
void wifi_mgr_exit_provisioning(void);
void wifi_mgr_service_power(void);
bool wifi_mgr_is_provisioning(void);
bool wifi_mgr_connect(const char *ssid, const char *pass);
void wifi_mgr_forget(void);
bool wifi_mgr_forget_ssid(const char *ssid);
void wifi_mgr_factory_reset_keep_wifi(void);
/* 返回发现数量，负值表示低电暂停、未就绪、忙或扫描失败。 */
int wifi_mgr_scan(char *out, size_t len);
int wifi_mgr_profiles(char ssids[][33], int max);
void wifi_mgr_idle_off(void);

#ifdef __cplusplus
}
#endif
