#include "wifi_mgr.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
#include "esp_sntp.h"
#include "board.h"
#include "app_state.h"
#include "config.h"
#include "ui.h"
#include "web_server.h"
#include "cloud.h"
#include "weather.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "网络";
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static bool s_started;
static bool s_provisioning;
static bool s_ap_running;
static volatile bool s_ap_loop;
static bool s_ap_only;
static bool s_provision_if_fail;
static int s_retry;
static TaskHandle_t s_dns_task;
static esp_timer_handle_t s_retry_timer;
static esp_timer_handle_t s_prov_timer;
static bool s_prov_pending;
static bool s_prov_connected;
static bool s_sntp_started;
static bool s_boot_scanning;
static volatile bool s_inited;
static SemaphoreHandle_t s_scan_lock;

static bool paused(void)
{
    return app_state_get()->network_paused;
}

bool wifi_mgr_ready(void)
{
    return s_inited;
}

#define WIFI_PROFILE_MAX 4
typedef struct {
    char ssid[33];
    char pass[65];
} wifi_profile_t;
static wifi_profile_t s_profiles[WIFI_PROFILE_MAX];
static int s_profile_count;

static void profiles_load(void)
{
    s_profile_count = 0;
    nvs_handle_t h;
    if (nvs_open("wprof", NVS_READONLY, &h) != ESP_OK) return;
    for (int i = 0; i < WIFI_PROFILE_MAX; i++) {
        char ks[8], kp[8], ssid[33] = {0}, pass[65] = {0};
        size_t sl = sizeof(ssid), pl = sizeof(pass);
        snprintf(ks, sizeof(ks), "s%d", i);
        snprintf(kp, sizeof(kp), "p%d", i);
        if (nvs_get_str(h, ks, ssid, &sl) == ESP_OK && ssid[0]) {
            if (nvs_get_str(h, kp, pass, &pl) != ESP_OK) pass[0] = '\0';
            strlcpy(s_profiles[s_profile_count].ssid, ssid, sizeof(s_profiles[s_profile_count].ssid));
            strlcpy(s_profiles[s_profile_count].pass, pass, sizeof(s_profiles[s_profile_count].pass));
            s_profile_count++;
        }
    }
    nvs_close(h);
}

static void profiles_save(void)
{
    nvs_handle_t h;
    if (nvs_open("wprof", NVS_READWRITE, &h) != ESP_OK) return;
    for (int i = 0; i < WIFI_PROFILE_MAX; i++) {
        char ks[8], kp[8];
        snprintf(ks, sizeof(ks), "s%d", i);
        snprintf(kp, sizeof(kp), "p%d", i);
        if (i < s_profile_count) {
            nvs_set_str(h, ks, s_profiles[i].ssid);
            nvs_set_str(h, kp, s_profiles[i].pass);
        } else {
            nvs_erase_key(h, ks);
            nvs_erase_key(h, kp);
        }
    }
    nvs_commit(h);
    nvs_close(h);
}

static void profile_add(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return;
    for (int i = 0; i < s_profile_count; i++) {
        if (strcmp(s_profiles[i].ssid, ssid) == 0) {
            strlcpy(s_profiles[i].pass, pass ? pass : "", sizeof(s_profiles[i].pass));
            profiles_save();
            return;
        }
    }
    if (s_profile_count >= WIFI_PROFILE_MAX) {
        memmove(&s_profiles[0], &s_profiles[1], sizeof(wifi_profile_t) * (WIFI_PROFILE_MAX - 1));
        s_profile_count = WIFI_PROFILE_MAX - 1;
    }
    strlcpy(s_profiles[s_profile_count].ssid, ssid, sizeof(s_profiles[s_profile_count].ssid));
    strlcpy(s_profiles[s_profile_count].pass, pass ? pass : "", sizeof(s_profiles[s_profile_count].pass));
    s_profile_count++;
    profiles_save();
}

static bool profile_best(char *ssid, size_t slen, char *pass, size_t plen)
{
    if (s_profile_count <= 0) return false;
    if (!s_scan_lock) s_scan_lock = xSemaphoreCreateMutex();
    if (!s_scan_lock || xSemaphoreTake(s_scan_lock, pdMS_TO_TICKS(100)) != pdTRUE) return false;

    bool found = false;
    wifi_scan_config_t sc = {
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time.active.min = 100,
        .scan_time.active.max = 300,
    };
    if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
        uint16_t count = 16;
        wifi_ap_record_t recs[16];
        if (esp_wifi_scan_get_ap_records(&count, recs) == ESP_OK) {
            int best = -1, best_rssi = -127;
            for (int i = 0; i < count; i++) {
                for (int j = 0; j < s_profile_count; j++) {
                    if (strcmp((const char *)recs[i].ssid, s_profiles[j].ssid) == 0 &&
                        recs[i].rssi > best_rssi) {
                        best = j;
                        best_rssi = recs[i].rssi;
                    }
                }
            }
            if (best >= 0) {
                strlcpy(ssid, s_profiles[best].ssid, slen);
                strlcpy(pass, s_profiles[best].pass, plen);
                ESP_LOGI(TAG, "自动选择最强 WiFi：%s (%d dBm)", ssid, best_rssi);
                found = true;
            }
        }
    }
    xSemaphoreGive(s_scan_lock);
    return found;
}

void wifi_mgr_start_sntp(void)
{
    if (paused()) return;
    if (s_sntp_started) return;
    setenv("TZ", "CST-8", 1);
    tzset();
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    /* 联网后每 10 分钟重新同步一次系统时间 */
    esp_sntp_set_sync_interval(10U * 60U * 1000U);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "ntp1.aliyun.com");
    esp_sntp_setservername(2, "pool.ntp.org");
    esp_sntp_init();
    s_sntp_started = true;
    ESP_LOGI(TAG, "SNTP 已启动");
}

static void update_state(void)
{
    app_state_t *st = app_state_get();
    wifi_ap_record_t ap;
    st->wifi_connected = false;
    st->ap_active = s_ap_running;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        st->wifi_connected = true;
        strlcpy(st->ssid, (const char *)ap.ssid, sizeof(st->ssid));
        st->rssi = ap.rssi;
    }
    esp_netif_ip_info_t ip;
    if (s_sta_netif && esp_netif_get_ip_info(s_sta_netif, &ip) == ESP_OK && ip.ip.addr != 0) {
        snprintf(st->ip, sizeof(st->ip), IPSTR, IP2STR(&ip.ip));
    } else {
        st->ip[0] = '\0';
    }
}

static void dns_task(void *arg)
{
    (void)arg;
    int sock = -1;
    while (sock < 0) {
        sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        struct sockaddr_in addr = {
            .sin_family = AF_INET,
            .sin_port = htons(53),
            .sin_addr.s_addr = htonl(INADDR_ANY),
        };
        if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            ESP_LOGW(TAG, "DNS 绑定 53 端口失败：%d", errno);
            close(sock);
            sock = -1;
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }
    ESP_LOGI(TAG, "配网 DNS 服务就绪");

    uint8_t buf[512];
    while (1) {
        if (!s_ap_loop) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &flen);
        if (n < 12) {
            if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                vTaskDelay(pdMS_TO_TICKS(200));
            }
            continue;
        }

        uint8_t resp[512];
        memcpy(resp, buf, n);
        resp[2] = 0x81; /* QR=1, RD=1 */
        resp[3] = 0x80;
        resp[6] = 0x00;
        resp[7] = 0x01; /* ANCOUNT=1 */
        resp[8] = 0x00; resp[9] = 0x00;
        resp[10] = 0x00; resp[11] = 0x00;

        int len = n;
        resp[len++] = 0xC0;
        resp[len++] = 0x0C;
        resp[len++] = 0x00; resp[len++] = 0x01;
        resp[len++] = 0x00; resp[len++] = 0x01;
        resp[len++] = 0x00; resp[len++] = 0x00; resp[len++] = 0x00; resp[len++] = 0x3C;
        resp[len++] = 0x00; resp[len++] = 0x04;
        resp[len++] = 192; resp[len++] = 168; resp[len++] = 4; resp[len++] = 1;

        sendto(sock, resp, len, 0, (struct sockaddr *)&from, flen);
    }
}

void wifi_mgr_apply_tx_power(void)
{
    if (!s_started || paused()) return;
    /* 驱动使用 0.25 dBm 为单位。保留 PHY 和地区限制，记录驱动回读的上限。 */
    int dbm = config_get()->wifi_tx_dbm;
    esp_err_t err = esp_wifi_set_max_tx_power((int8_t)(4 * dbm));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "设置 WiFi 发射功率失败：%s", esp_err_to_name(err));
        return;
    }
    int8_t actual;
    if (esp_wifi_get_max_tx_power(&actual) == ESP_OK)
        ESP_LOGI(TAG, "WiFi 发射上限 请求 %d dBm，驱动 %.2f dBm", dbm, actual / 4.0);
}

static void start_ap(void)
{
    if (paused()) return;
    if (s_ap_running) return;
    wifi_config_t ap = { 0 };
    strlcpy((char *)ap.ap.ssid, "旺仔暖手罐 Pro", sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen((char *)ap.ap.ssid);
    ap.ap.password[0] = '\0';
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_OPEN;

    esp_wifi_set_mode(s_ap_only ? WIFI_MODE_AP : WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (!s_started) {
        ESP_ERROR_CHECK(esp_wifi_start());
        s_started = true;
    }
    wifi_mgr_apply_tx_power();
    s_ap_running = true;
    s_ap_loop = true;
    app_state_get()->ap_active = true;
    if (!s_dns_task) {
        xTaskCreate(dns_task, "dns", 3072, NULL, 3, &s_dns_task);
    }
    ESP_LOGW(TAG, "配网热点已开启：旺仔暖手罐 Pro（开放）/ 192.168.4.1");
}

static void stop_ap(void)
{
    if (!s_ap_running) return;
    s_ap_running = false;
    s_ap_loop = false;
    s_ap_only = false;
    app_state_get()->ap_active = false;
    esp_wifi_set_mode(WIFI_MODE_STA);
    wifi_mgr_apply_tx_power();
    ESP_LOGW(TAG, "配网热点已关闭");
}

static void start_prov_timer(uint64_t us)
{
    if (!s_prov_timer) return;
    esp_timer_stop(s_prov_timer);
    esp_timer_start_once(s_prov_timer, us);
}

static void retry_timer_cb(void *arg)
{
    if (paused()) return;
    (void)arg;
    if (s_ap_only) return;
    config_t *cfg = config_get();
    if (cfg->wifi_enabled && cfg->ssid[0] && s_retry <= 5) {
        esp_wifi_connect();
    }
}

static void prov_timer_cb(void *arg)
{
    if (paused()) return;
    (void)arg;
    if (s_prov_connected) {
        s_prov_connected = false;
        if (s_provisioning) {
            s_provisioning = false;
            s_ap_only = false;
            stop_ap();
            ui_show_provision(false);
            ui_toast("配网成功");
        }
        return;
    }
    s_prov_pending = false;
    if (s_provision_if_fail) {
        s_provision_if_fail = false;
        s_retry = 0;
        ESP_LOGW(TAG, "连接失败，改为开启配网热点");
        wifi_mgr_enter_provisioning();
    } else if (s_provisioning) {
        start_ap();
    }
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (paused()) return;
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START) {
            if (!s_boot_scanning && config_get()->wifi_enabled && config_get()->ssid[0]) {
                esp_wifi_connect();
            }
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            app_state_get()->wifi_connected = false;
            app_state_get()->ip[0] = '\0';
            if (s_ap_only) {
                return;
            }
            if (config_get()->wifi_enabled && s_retry < 5) {
                s_retry++;
                if (s_retry_timer) esp_timer_start_once(s_retry_timer, 1000000);
                else esp_wifi_connect();
            } else if (!s_prov_pending) {
                s_prov_pending = true;
                start_prov_timer(1000000);
            }
        } else if (id == WIFI_EVENT_AP_STACONNECTED) {
            ESP_LOGI(TAG, "设备已连接配网热点");
            ui_notice("已连接到设备");
            ui_show_provision(false);
        } else if (id == WIFI_EVENT_AP_START) {
            s_ap_running = true;
        } else if (id == WIFI_EVENT_AP_STOP) {
            s_ap_running = false;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_retry = 0;
        s_provision_if_fail = false;
        if (s_retry_timer) esp_timer_stop(s_retry_timer);
        update_state();
        ESP_LOGI(TAG, "已获取 IP：%s", app_state_get()->ip);
        ui_show_message("网络已连接", app_state_get()->ip);
        wifi_mgr_start_sntp();
        web_server_on_network(true);
        cloud_on_network(true);
        weather_on_network(true);
        if (s_provisioning) {
            s_prov_connected = true;
            start_prov_timer(1500000);
        }
    }
}

static void ensure_started(bool ap)
{
    if (paused()) return;
    if (!s_started) {
        esp_wifi_set_mode(ap ? WIFI_MODE_APSTA : WIFI_MODE_STA);
        ESP_ERROR_CHECK(esp_wifi_start());
        s_started = true;
    }
    wifi_mgr_apply_tx_power();
}

void wifi_mgr_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event_handler, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    s_scan_lock = xSemaphoreCreateMutex();

    esp_timer_create_args_t retry_args = {
        .callback = retry_timer_cb,
        .name = "wifi_retry",
    };
    esp_timer_create_args_t prov_args = {
        .callback = prov_timer_cb,
        .name = "wifi_prov",
    };
    if (esp_timer_create(&retry_args, &s_retry_timer) != ESP_OK) {
        ESP_LOGW(TAG, "重连定时器创建失败");
        s_retry_timer = NULL;
    }
    if (esp_timer_create(&prov_args, &s_prov_timer) != ESP_OK) {
        ESP_LOGW(TAG, "配网定时器创建失败");
        s_prov_timer = NULL;
    }

    app_state_t *st = app_state_get();
    profiles_load();
    config_t *ccfg = config_get();
    if (ccfg->ssid[0]) {
        profile_add(ccfg->ssid, ccfg->pass);
    }
    strlcpy(st->ssid, ccfg->ssid, sizeof(st->ssid));

    if (paused()) {
        s_inited = true;
        return;
    }
    if (esp_reset_reason() == ESP_RST_BROWNOUT) {
        /* 欠压复位后先不自动开 WiFi，避免上电即再次欠压形成复位循环 */
        ESP_LOGW(TAG, "欠压复位后本次不自动连接 WiFi，请检查供电后再手动开启");
        s_inited = true;
        return;
    }
    if (ccfg->wifi_enabled && (ccfg->ssid[0] || s_profile_count > 0)) {
        /* 启动时扫描已保存的 WiFi，选信号最强的一个 */
        s_boot_scanning = true;
        ensure_started(false);
        char best_ssid[33] = { 0 }, best_pass[65] = { 0 };
        if (profile_best(best_ssid, sizeof(best_ssid), best_pass, sizeof(best_pass))) {
            strlcpy(ccfg->ssid, best_ssid, sizeof(ccfg->ssid));
            strlcpy(ccfg->pass, best_pass, sizeof(ccfg->pass));
            config_save();
        } else if (!ccfg->ssid[0] && s_profile_count > 0) {
            strlcpy(ccfg->ssid, s_profiles[0].ssid, sizeof(ccfg->ssid));
            strlcpy(ccfg->pass, s_profiles[0].pass, sizeof(ccfg->pass));
            config_save();
        }
        s_boot_scanning = false;
        wifi_mgr_enable_sta();
    }
    s_inited = true;
}

void wifi_mgr_enable_sta(void)
{
    if (paused()) return;
    ensure_started(s_ap_running);
    wifi_config_t sta = { 0 };
    strlcpy((char *)sta.sta.ssid, config_get()->ssid, sizeof(sta.sta.ssid));
    strlcpy((char *)sta.sta.password, config_get()->pass, sizeof(sta.sta.password));
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    s_retry = 0;
    esp_wifi_connect();
}

void wifi_mgr_disable_sta(void)
{
    esp_wifi_disconnect();
    app_state_get()->wifi_connected = false;
    app_state_get()->ip[0] = '\0';
    cloud_on_network(false);
    weather_on_network(false);
}

void wifi_mgr_enter_provisioning(void)
{
    if (paused()) return;
    s_ap_only = false;
    s_provisioning = true;
    s_prov_connected = false;
    s_prov_pending = false;
    if (s_retry_timer) esp_timer_stop(s_retry_timer);
    if (s_prov_timer) esp_timer_stop(s_prov_timer);
    start_ap();
    web_server_start(true);
    ui_show_provision(true);
}

void wifi_mgr_force_ap(void)
{
    if (paused()) return;
    s_ap_only = true;
    s_provisioning = true;
    s_prov_connected = false;
    s_prov_pending = false;
    if (s_retry_timer) esp_timer_stop(s_retry_timer);
    if (s_prov_timer) esp_timer_stop(s_prov_timer);
    if (s_started) {
        esp_wifi_disconnect();
    }
    start_ap();
    web_server_start(true);
    ui_show_provision(true);
    ESP_LOGW(TAG, "强制 AP 模式：不连接已保存的 WiFi");
}

static volatile bool s_connect_task;

static void connect_scan_task(void *arg)
{
    (void)arg;
    if (!s_started) ensure_started(false);
    char best_ssid[33] = { 0 }, best_pass[65] = { 0 };
    bool found = profile_best(best_ssid, sizeof(best_ssid), best_pass, sizeof(best_pass));
    config_t *cfg = config_get();

    /* 扫描偶发漏掉时，仍尝试当前保存的网络；失败后由回调自动开后台。 */
    if (paused()) {
        s_connect_task = false;
        vTaskDelete(NULL);
        return;
    }
    if (!found && cfg->ssid[0]) {
        strlcpy(best_ssid, cfg->ssid, sizeof(best_ssid));
        strlcpy(best_pass, cfg->pass, sizeof(best_pass));
        found = true;
    }

    if (found) {
        if (s_ap_running) {
            s_provisioning = false;
            s_ap_only = false;
            s_prov_connected = false;
            if (s_prov_timer) esp_timer_stop(s_prov_timer);
            stop_ap();
            ui_show_provision(false);
        }
        strlcpy(cfg->ssid, best_ssid, sizeof(cfg->ssid));
        strlcpy(cfg->pass, best_pass, sizeof(cfg->pass));
        cfg->wifi_enabled = true;
        config_save();
        s_provision_if_fail = true;
        ui_show_message("正在连接 WiFi", cfg->ssid);
        wifi_mgr_enable_sta();
    } else {
        ESP_LOGW(TAG, "扫描不到已保存 WiFi，开启网页后台");
        ui_show_message("未找到已保存 WiFi", "正在开启网页后台");
        wifi_mgr_enter_provisioning();
    }
    s_connect_task = false;
    vTaskDelete(NULL);
}

void wifi_mgr_connect_or_ap(void)
{
    if (paused()) return;
    app_state_t *st = app_state_get();
    if (st->wifi_connected && st->ip[0]) {
        char line[40];
        snprintf(line, sizeof(line), "IP：%s", st->ip);
        ui_show_message(st->ssid[0] ? st->ssid : "WiFi 已连接", line);
        return;
    }
    if (s_connect_task) return;
    s_connect_task = true;
    ui_show_message("正在扫描 WiFi", "请稍候");
    xTaskCreate(connect_scan_task, "wifi_scan", 4096, NULL, 4, NULL);
}

void wifi_mgr_exit_provisioning(void)
{
    s_provisioning = false;
    s_ap_only = false;
    s_prov_connected = false;
    s_prov_pending = false;
    if (s_prov_timer) esp_timer_stop(s_prov_timer);
    ui_show_provision(false);
    if (!config_get()->web_enabled) {
        stop_ap();
    }
}

/* 网络启停可能阻塞，交给后台任务处理，温控循环只更新暂停状态。 */
void wifi_mgr_service_power(void)
{
    static bool suspended;
    if (!s_inited) return;
    if (!paused()) {
        if (suspended) {
            suspended = false;
            if (config_get()->wifi_enabled && (config_get()->ssid[0] || s_profile_count)) {
                wifi_mgr_connect_or_ap();
            }
        }
        return;
    }
    if (suspended && !s_started && !s_provisioning && !s_ap_running) return;
    suspended = true;
    if (s_retry_timer) esp_timer_stop(s_retry_timer);
    if (s_prov_timer) esp_timer_stop(s_prov_timer);
    if (s_provisioning) ui_show_provision(false);
    s_provisioning = s_prov_pending = s_prov_connected = s_provision_if_fail = false;
    s_ap_loop = s_ap_running = s_ap_only = false;
    if (s_started) {
        esp_err_t err = esp_wifi_stop();
        if (err == ESP_OK || err == ESP_ERR_WIFI_NOT_STARTED) s_started = false;
    }
    app_state_t *st = app_state_get();
    st->wifi_connected = st->ap_active = false;
    st->ip[0] = '\0';
    cloud_on_network(false);
    weather_on_network(false);
    web_server_set_enabled(false);
    ESP_LOGW(TAG, "低电保护：WiFi/AP 及后台已暂停");
}

bool wifi_mgr_is_provisioning(void)
{
    return s_provisioning;
}

bool wifi_mgr_connect(const char *ssid, const char *pass)
{
    if (paused() || !ssid || !ssid[0]) return false;
    config_t *cfg = config_get();
    strlcpy(cfg->ssid, ssid, sizeof(cfg->ssid));
    strlcpy(cfg->pass, pass ? pass : "", sizeof(cfg->pass));
    cfg->wifi_enabled = true;
    cfg->web_enabled = true;
    config_save();
    profile_add(cfg->ssid, cfg->pass);

    s_ap_only = false;
    ensure_started(s_ap_running);
    if (s_ap_running) {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
        wifi_mgr_apply_tx_power();
    }
    wifi_config_t sta = { 0 };
    strlcpy((char *)sta.sta.ssid, cfg->ssid, sizeof(sta.sta.ssid));
    strlcpy((char *)sta.sta.password, cfg->pass, sizeof(sta.sta.password));
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    s_retry = 0;
    esp_wifi_disconnect();
    return esp_wifi_connect() == ESP_OK;
}

bool wifi_mgr_forget_ssid(const char *ssid)
{
    if (!ssid || !ssid[0]) return false;
    int found = -1;
    for (int i = 0; i < s_profile_count; i++) {
        if (strcmp(s_profiles[i].ssid, ssid) == 0) { found = i; break; }
    }
    if (found < 0) return false;
    for (int i = found; i + 1 < s_profile_count; i++) {
        s_profiles[i] = s_profiles[i + 1];
    }
    s_profile_count--;
    profiles_save();

    config_t *cfg = config_get();
    bool current = strcmp(cfg->ssid, ssid) == 0;
    if (current) {
        /* 不在 HTTP 响应发送前强行断开，避免删除当前网络时页面收不到结果。 */
        cfg->ssid[0] = '\0';
        cfg->pass[0] = '\0';
        cfg->wifi_enabled = false;
        config_save();
    }
    return true;
}

void wifi_mgr_forget(void)
{
    config_t *cfg = config_get();
    cfg->ssid[0] = '\0';
    cfg->pass[0] = '\0';
    cfg->wifi_enabled = false;
    config_save();
    s_profile_count = 0;
    profiles_save();
    esp_wifi_disconnect();
    app_state_get()->wifi_connected = false;
    app_state_get()->ip[0] = '\0';
    cloud_on_network(false);
    weather_on_network(false);
}

void wifi_mgr_factory_reset_keep_wifi(void)
{
    /* 保留 WiFi，只把业务配置恢复默认 */
    cloud_clear_credentials();
    config_reset_defaults(true);
}

int wifi_mgr_profiles(char ssids[][33], int max)
{
    int n = s_profile_count < max ? s_profile_count : max;
    for (int i = 0; i < n; i++) {
        strlcpy(ssids[i], s_profiles[i].ssid, 33);
    }
    return n;
}

static size_t append_json_ssid(char *out, size_t len, size_t off, const uint8_t *ssid)
{
    if (off >= len) return off;
    for (size_t i = 0; i < 32 && ssid[i] != 0 && off + 2 < len; i++) {
        uint8_t ch = ssid[i];
        if (ch == '\"' || ch == '\\') {
            out[off++] = '\\';
            out[off++] = (char)ch;
        } else if (ch >= 0x20 && ch != 0x7f) {
            out[off++] = (char)ch;
        } else {
            out[off++] = '?';
        }
    }
    if (off < len) out[off] = 0;
    return off;
}

int wifi_mgr_scan(char *out, size_t len)
{
    if (!out || len < 4) return -1;
    snprintf(out, len, "[]");
    if (paused()) return -2;
    if (!s_inited) return -3;
    if (!s_scan_lock) s_scan_lock = xSemaphoreCreateMutex();
    if (!s_scan_lock || xSemaphoreTake(s_scan_lock, 0) != pdTRUE) return -4;

    int result = -5;
    do {
        ensure_started(s_ap_running);
        if (!s_started) break;
        wifi_scan_config_t sc = {
            .show_hidden = true,
            .scan_type = WIFI_SCAN_TYPE_ACTIVE,
            .scan_time.active.min = 100,
            .scan_time.active.max = 300,
        };
        esp_err_t err = esp_wifi_scan_start(&sc, true);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "WiFi 扫描启动失败：%s", esp_err_to_name(err));
            break;
        }
        uint16_t count = 32;
        wifi_ap_record_t recs[32];
        err = esp_wifi_scan_get_ap_records(&count, recs);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "WiFi 扫描结果读取失败：%s", esp_err_to_name(err));
            result = -6;
            break;
        }
        size_t off = 0;
        off += (size_t)snprintf(out + off, len - off, "[");
        uint16_t written = 0;
        for (uint16_t i = 0; i < count && off + 80 < len; i++) {
            if (written++) off += (size_t)snprintf(out + off, len - off, ",");
            off += (size_t)snprintf(out + off, len - off, "{\"ssid\":\"");
            off = append_json_ssid(out, len, off, recs[i].ssid);
            off += (size_t)snprintf(out + off, len - off, "\",\"rssi\":%d,\"auth\":%d}", recs[i].rssi, recs[i].authmode);
        }
        if (off < len) snprintf(out + off, len - off, "]");
        result = (int)written;
    } while (0);
    xSemaphoreGive(s_scan_lock);
    return result;
}

void wifi_mgr_idle_off(void)
{
    if (s_ap_running || s_provisioning) return;
    if (cloud_is_active()) return;
    if (s_started) {
        esp_wifi_stop();
        s_started = false;
        ESP_LOGW(TAG, "WiFi 已停止（本地模式）");
    }
}


