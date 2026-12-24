#include "ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "u8g2.h"
#include "u8g2_esp_idf_hal.h"
#include "driver/i2c_master.h"
#include "board.h"
#include "app_state.h"
#include "config.h"
#include "buttons.h"
#include "heater.h"
#include "wifi_mgr.h"
#include "web_server.h"
#include "cloud.h"
#include "weather.h"
#include "power.h"
#include "flashlight.h"
#include "fault_log.h"
#include "reset_log.h"
#include "esp_timer.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_image_format.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ssd1306.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"



typedef enum {
    UI_HOME = 0,
    UI_SETTINGS,
    UI_EDIT,
    UI_SUBPAGE,
    UI_PROVISION,
    UI_ALERT,
    UI_POWEROFF,
} ui_state_t;

typedef enum {
    SUB_MODE = 0,
    SUB_NETWORK,
    SUB_SCREEN,
    SUB_SCREEN_OFF,
    SUB_CAL,
    SUB_FLASH,
    SUB_RESTORE,
    SUB_ABOUT,
    SUB_FAULTS,
    SUB_HELP,
    SUB_RESET_LOG,
} sub_kind_t;

static u8g2_t s_lcd;
static ui_state_t s_state = UI_HOME;
static sub_kind_t s_sub;
static uint8_t s_title_idx;
static uint8_t s_content_idx;
static uint32_t s_title_ms;
static uint32_t s_content_ms;
static uint32_t s_manual_ms;
static uint32_t s_activity_ms;
static uint32_t s_blink_ms;
static uint32_t s_toast_ms;
static uint32_t s_limit_ms;
static char s_toast[40];

static bool s_screen_on = true;
static bool s_provision;
static uint32_t s_provision_until;
static uint32_t s_prov_scroll_start;
static char s_msg_title[24];
static char s_msg_line[40];
static uint32_t s_msg_until;
static uint32_t s_msg_start;
static uint8_t s_sel;
static uint8_t s_scroll;
static uint8_t s_sub_sel;
static uint8_t s_about_page;
static uint32_t s_author_start;
static uint32_t s_temp_save_at;
static bool s_fault_detail;
static uint8_t s_fault_index;
static uint32_t s_fault_scroll_start;
static bool s_help_detail;
static uint8_t s_help_topic;
static uint32_t s_help_scroll_start;
static int s_edit_value;
static bool s_edit_timer;
static bool s_edit_reserve;
static bool s_edit_flash;
static bool s_edit_power;
static uint32_t s_power_click_ms;
static int s_power_click_dir;
static uint32_t s_flash_click_ms;
static int s_flash_click_dir;
static bool s_flash_pending;
static int s_flash_pending_dir;
static uint32_t s_flash_pending_ms;
static uint8_t s_flash_orig;
static uint32_t s_temp_click_ms;
static int s_temp_click_dir;
static int s_cal_mode;
static bool s_cal_pending;
static int s_cal_pending_dir;
static uint32_t s_cal_pending_ms;
static bool s_blink_on;
static uint32_t s_saved_until;
static uint32_t s_poweroff_until;
static uint32_t s_settings_ms;
static char s_notice_text[24];
static bool s_ready;
static bool s_title_scroll;
static uint32_t s_title_period_ms = 2000;
static uint32_t s_critical_start;
static uint32_t s_critical_k2_ms;
static bool s_critical_active;

static void draw_poweroff(void);

#define CRITICAL_K2_DOUBLE_MS 600U
static bool s_shutdown_page;
static bool s_shutdown_overtemp;
static char s_scroll_title[65];
static uint32_t s_scroll_start;
static ui_state_t s_last_state = UI_HOME;

static i2c_master_bus_handle_t __attribute__((unused)) try_oled_bus(int port, int sda, int scl, uint8_t *addr)
{
#if CONFIG_IDF_TARGET_ESP32S3
    (void)port;
    i2c_master_bus_config_t cfg = {
        .i2c_port = (i2c_port_t)port,
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    esp_err_t err = i2c_new_master_bus(&cfg, &bus);
    if (err != ESP_OK) {
        ESP_LOGE("屏幕", "OLED 总线 SDA=%d SCL=%d 初始化失败：%s", sda, scl, esp_err_to_name(err));
        return NULL;
    }
    uint8_t a = OLED_ADDR;
    bool found = (i2c_master_probe(bus, a, 50) == ESP_OK);
    if (!found && i2c_master_probe(bus, 0x3D, 50) == ESP_OK) {
        a = 0x3D;
        found = true;
    }
    if (!found) {
        i2c_del_master_bus(bus);
        return NULL;
    }
    *addr = a;
    ESP_LOGI("屏幕", "OLED 在备用总线 SDA=%d SCL=%d，地址 0x%02X", sda, scl, a);
    return bus;
#else
    (void)port; (void)sda; (void)scl; (void)addr;
    return NULL;
#endif
}

static const char *SETTINGS[] = {
    "设定温度", "控温模式", "手电筒", "网页后台",
    "网络连接", "屏幕设置", "定时关机", "定时预约", "限制输出功率", "校准与补偿", "历史故障",
    "重启记录", "操作说明", "恢复出厂", "系统断电", "关于",
};
#define SETTINGS_COUNT (sizeof(SETTINGS) / sizeof(SETTINGS[0]))

static const char *HELP_NAMES[] = { "POWER", "K1", "K2", "K1+K2" };

static const char *HELP_SUMMARY[] = { "总电源开关", "+/返回/设置", "-/确认/网页后台", "开关加热" };
static const char *HELP_DETAIL[4][3] = {
    { "总电源开关", "中间按钮", "单击切换系统总电源开关" },
    { "主界面：短按切换/长按进入设置", "设置页：短按上移/长按返回", "编辑页：短按减小/长按取消" },
    { "主界面：短按切换/长按2秒手电或网页后台", "设置页：短按下移/长按进入", "编辑页：短按增大/长按保存" },
    { "同时长按：开关加热", "低电：不允许开启", "故障：立即停止加热" },
};

#define SETTINGS_IDLE_MS 60000U

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static const char *chip_name(void)
{
#if CONFIG_IDF_TARGET_ESP32S3
    return "ESP32-S3";
#elif CONFIG_IDF_TARGET_ESP32C3
    return "ESP32-C3";
#else
    return "ESP32";
#endif
}

/* 跑马灯：先停 1 秒，向左完整滚出屏幕，再停一下，从右边缘重新滚入。 */
static int marquee_once_x(const char *text, int max_w, uint32_t elapsed, int start_x, bool center)
{
    int w = (int)u8g2_GetUTF8Width(&s_lcd, text);
    if (w <= max_w) {
        return center ? (128 - w) / 2 : start_x;
    }
    if (elapsed < 1000) return start_x;
    int x = start_x - (int)((elapsed - 1000) / 40);
    if (x < -w) x = -w;
    return x;
}

static int marquee_x(const char *text, int max_w, uint32_t elapsed, int start_x, bool center);

static uint32_t s_hist_scroll_start;

static void draw_history_row(int number, const char *text, int y,
                             bool selected, bool numbered)
{
    if (selected) {
        u8g2_DrawBox(&s_lcd, 0, y - 11, 128, 13);
        u8g2_SetDrawColor(&s_lcd, 0);
    } else {
        u8g2_SetDrawColor(&s_lcd, 1);
    }

    int text_x = 4;
    int text_w = 124;
    if (numbered) {
        char num[4];
        snprintf(num, sizeof(num), "%d", number);
        u8g2_SetDrawColor(&s_lcd, 1);
        u8g2_DrawBox(&s_lcd, 2, y - 11, 17, 13);
        u8g2_SetDrawColor(&s_lcd, 0);
        int nw = (int)u8g2_GetUTF8Width(&s_lcd, num);
        u8g2_DrawUTF8(&s_lcd, 2 + (17 - nw) / 2, y, num);
        u8g2_SetDrawColor(&s_lcd, selected ? 0 : 1);
        text_x = 24;
        text_w = 102;
    }

    u8g2_SetClipWindow(&s_lcd, text_x, y - 11, 127, y + 2);
    int x = marquee_x(text, text_w, now_ms() - s_hist_scroll_start, text_x, false);
    u8g2_DrawUTF8(&s_lcd, x, y, text);
    u8g2_SetMaxClipWindow(&s_lcd);
    u8g2_SetDrawColor(&s_lcd, 1);
}

static int marquee_x(const char *text, int max_w, uint32_t elapsed, int start_x, bool center)
{
    int w = (int)u8g2_GetUTF8Width(&s_lcd, text);
    if (w <= max_w) {
        return center ? (128 - w) / 2 : start_x;
    }
    const uint32_t step_ms = 40;
    const uint32_t hold_ms = 1000;
    const uint32_t gap_ms = 300;
    if (elapsed < hold_ms) return start_x;

    uint32_t d = elapsed - hold_ms;
    uint32_t first = ((uint32_t)start_x + (uint32_t)w) * step_ms + gap_ms;
    if (d < first) return start_x - (int)(d / step_ms);

    d -= first;
    uint32_t second = (128U + (uint32_t)w) * step_ms + gap_ms;
    d %= second;
    return 128 - (int)(d / step_ms);
}

static void draw_notice_title(const char *text);

static void draw_title(const char *text)
{
    if (s_saved_until > now_ms() && s_notice_text[0]) {
        draw_notice_title(s_notice_text);
        return;
    }
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int w = (int)u8g2_GetUTF8Width(&s_lcd, text);
    int x = (128 - w) / 2;
    if (strcmp(text, s_scroll_title) != 0) {
        strlcpy(s_scroll_title, text, sizeof(s_scroll_title));
        s_scroll_start = now_ms();
    }
    if (x < 0) {
        s_title_scroll = true;
        /* 至少留够一轮“停 1 秒 + 完整滚出 + 从右滚入”的时间 */
        s_title_period_ms = 2000U + (uint32_t)(w + 128) * 40U;
        x = marquee_x(text, 128, now_ms() - s_scroll_start, 8, false);
    } else {
        s_title_scroll = false;
        s_title_period_ms = 2000;
    }
    u8g2_DrawUTF8(&s_lcd, x, 15, text);
}

static void draw_notice_title(const char *text)
{
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int w = (int)u8g2_GetUTF8Width(&s_lcd, text);
    int x = (128 - w) / 2;
    if (x < 0) x = 0;
    u8g2_DrawBox(&s_lcd, 0, 0, 128, 16);
    u8g2_SetDrawColor(&s_lcd, 0);
    u8g2_DrawUTF8(&s_lcd, x, 15, text);
    u8g2_SetDrawColor(&s_lcd, 1);
}

static const char *mode_name(int mode)
{
    switch (mode) {
    case CTRL_REALTIME: return "实时";
    case CTRL_HYSTERESIS: return "回差";
    case CTRL_PID: return "智控";
    default: return "回差";
    }
}

const char *ui_mode_name(int mode);
const char *ui_mode_name(int mode) { return mode_name(mode); }

static void home_title(char *buf, size_t len)
{
    app_state_t *st = app_state_get();
    switch (s_title_idx) {
    case 0:
        strlcpy(buf, config_get()->screen_title[0] ? config_get()->screen_title : "旺仔暖手罐 Pro", len);
        break;
    case 1:
        if (!st->heater_on) {
            strlcpy(buf, st->session_s > 0 ? "已停止加热" : "未开始加热", len);
        } else if (st->duty > 0) {
            strlcpy(buf, "正在努力升温", len);
        } else {
            strlcpy(buf, "正在努力恒温", len);
        }
        break;
    case 2:
        strlcpy(buf, st->wifi_connected ? "已联网" : "未联网", len);
        break;
    default:
        if (st->fault[0]) {
            strlcpy(buf, st->fault, len);
        } else if (st->network_paused && st->battery_pct > 0) {
            strlcpy(buf, "低电保护，暂停联网", len);
        } else if (st->battery_pct <= 0) {
            strlcpy(buf, "严重亏电，请立即充电！", len);
        } else if (st->battery_pct <= 10) {
            strlcpy(buf, "电量过低，请立即充电", len);
        } else if (st->battery_pct <= 20) {
            strlcpy(buf, "电量不足，请尽快充电", len);
        } else if (st->battery_pct <= 30) {
            strlcpy(buf, "电量较低，建议充电", len);
        } else if (!st->temp_ok) {
            strlcpy(buf, "温度传感器异常", len);
        } else {
            strlcpy(buf, "设备状态良好", len);
        }
        break;
    }
}

static void draw_battery_badge(void)
{
    app_state_t *st = app_state_get();
    char b[8];
    snprintf(b, sizeof(b), "%d%%", st->battery_pct);
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int w = (int)u8g2_GetUTF8Width(&s_lcd, b);
    u8g2_DrawUTF8(&s_lcd, 124 - w, 15, b);
}

static void draw_home(void)
{
    app_state_t *st = app_state_get();
    char title[65];
    home_title(title, sizeof(title));
    if (s_content_idx == 6) {
        strlcpy(title, "时间与天气", sizeof(title));
    }
    if (s_title_idx == 2 && s_content_idx != 6) {
        u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
        u8g2_DrawUTF8(&s_lcd, 6, 15, title);
        draw_battery_badge();
    } else {
        draw_title(title);
    }

    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    char line[180];

    switch (s_content_idx) {
    case 0:
        snprintf(line, sizeof(line), "设定：%.1f ℃", st->setpoint_c);
        u8g2_DrawUTF8(&s_lcd, 6, 36, line);
        if (st->temp_ok) {
            snprintf(line, sizeof(line), "当前：%.1f ℃", st->temp_c);
        } else {
            strlcpy(line, "当前：NC ℃", sizeof(line));
        }
        u8g2_DrawUTF8(&s_lcd, 6, 54, line);
        break;
    case 1:
#if WANGZAI_HAS_BATT_TEMP
        if (st->batt_temp_ok) {
            snprintf(line, sizeof(line), "电池：%.1f℃", st->batt_temp_c);
        } else {
            snprintf(line, sizeof(line), "电量：%d%%", st->battery_pct);
        }
#else
        snprintf(line, sizeof(line), "电量：%d%%", st->battery_pct);
#endif
        u8g2_DrawUTF8(&s_lcd, 6, 36, line);
        if (st->ina_ok) {
            snprintf(line, sizeof(line), "功耗：%.2f W", st->power_w);
        } else {
            strlcpy(line, "功耗：--", sizeof(line));
        }
        u8g2_DrawUTF8(&s_lcd, 6, 57, line);
        break;
    case 2:
        if (st->ina_ok) {
            snprintf(line, sizeof(line), "电压：%.2f V", st->bus_v);
        } else {
            strlcpy(line, "电压：--", sizeof(line));
        }
        u8g2_DrawUTF8(&s_lcd, 6, 36, line);
        if (st->ina_ok) {
            snprintf(line, sizeof(line), "电流：%.2f A", st->current_a);
        } else {
            strlcpy(line, "电流：--", sizeof(line));
        }
        u8g2_DrawUTF8(&s_lcd, 6, 57, line);
        break;
    case 3:
        if (st->charge_full) {
            u8g2_DrawUTF8(&s_lcd, 6, 36, "电池：已充满");
            strlcpy(line, "预计：已满", sizeof(line));
        } else if (st->charging) {
            u8g2_DrawUTF8(&s_lcd, 6, 36, "电池：充电中");
            if (st->charge_valid && st->charge_min < 6039.0f) {
                int m = (int)st->charge_min;
                snprintf(line, sizeof(line), "预计：%dh%02dm", m / 60, m % 60);
            } else {
                /* 超过 100% 仍在小电流涓流充电，无法可靠估计 */
                strlcpy(line, "预计：99h99m", sizeof(line));
            }
        } else if (st->current_a > 0.05f || st->heater_on) {
            u8g2_DrawUTF8(&s_lcd, 6, 36, "电池：放电中");
            if (st->remaining_valid && st->remaining_min < 6039.0f) {
                int m = (int)st->remaining_min;
                snprintf(line, sizeof(line), "预计：%dh%02dm", m / 60, m % 60);
            } else {
                strlcpy(line, "预计：99h99m", sizeof(line));
            }
        } else {
            u8g2_DrawUTF8(&s_lcd, 6, 36, "电池：待机");
            strlcpy(line, "预计：99h99m", sizeof(line));
        }
        u8g2_DrawUTF8(&s_lcd, 6, 57, line);
        break;
    case 4:
        /* 恢复字号；IP 过长时横向滚动，没有 IP 时只显示 --，不滚动 */
        snprintf(line, sizeof(line), "后台：%s", st->ip[0] ? st->ip : "--");
        {
            int ix = marquee_x(line, 124, now_ms() - s_content_ms, 4, false);
            u8g2_DrawUTF8(&s_lcd, ix, 36, line);
        }
        u8g2_DrawUTF8(&s_lcd, 4, 57, st->wifi_connected ? "状态：已联网" : "状态：未联网");
        break;
    case 5:
        snprintf(line, sizeof(line), "UUID：%s", st->uuid[0] ? st->uuid : "NSG-");
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        u8g2_DrawUTF8(&s_lcd, 4, 36, line);
        u8g2_DrawUTF8(&s_lcd, 4, 57, "版本：v" WANGZAI_VERSION);
        break;
    case 6: {
        uint32_t phase = (now_ms() - s_content_ms) % 5000U;
        time_t t = time(NULL);
        struct tm tm_now;
        bool time_ok = t > 1700000000 && localtime_r(&t, &tm_now);
        if (time_ok && phase < 2000U) {
            char ymd[16];
            strftime(ymd, sizeof(ymd), "%Y-%m-%d", &tm_now);
            snprintf(line, sizeof(line), "日期：%s", ymd);
        } else if (time_ok) {
            char hm[16];
            strftime(hm, sizeof(hm), "%H:%M:%S", &tm_now);
            snprintf(line, sizeof(line), "时间：%s", hm);
        } else {
            strlcpy(line, "时间：--", sizeof(line));
        }
        u8g2_DrawUTF8(&s_lcd, 4, 36, line);

        char wt[160];
        bool have = weather_get_text(wt, sizeof(wt));
        int wstatus = weather_http_status();
        if (have) {
            snprintf(line, sizeof(line), "天气：%s", wt);
        } else if (!st->wifi_connected || wstatus == 0) {
            strlcpy(line, "天气：未知", sizeof(line));
        } else if (wstatus != 200) {
            snprintf(line, sizeof(line), "天气：错误 %d", wstatus);
        } else {
            strlcpy(line, "天气：未知", sizeof(line));
        }
        int wx = marquee_x(line, 124, now_ms() - s_content_ms, 4, false);
        u8g2_DrawUTF8(&s_lcd, wx, 57, line);
        break;
    }
    default:
        break;
    }
}

static void uptime_text(char *buf, size_t len)
{
    uint32_t s = app_state_get()->uptime_s;
    uint32_t d = s / 86400UL;
    uint32_t h = (s / 3600UL) % 24UL;
    uint32_t m = (s / 60UL) % 60UL;
    uint32_t sec = s % 60UL;
    char tmp[40];
    size_t n = 0;
    if (d) n += snprintf(tmp + n, sizeof(tmp) - n, "%lud", (unsigned long)d);
    if (h) n += snprintf(tmp + n, sizeof(tmp) - n, "%luh", (unsigned long)h);
    if (m) n += snprintf(tmp + n, sizeof(tmp) - n, "%lum", (unsigned long)m);
    /* 运行时间始终带秒，避免 14m 看起来没有秒单位 */
    snprintf(tmp + n, sizeof(tmp) - n, "%lus", (unsigned long)sec);
    strlcpy(buf, tmp, len);
}

static void storage_text(char *buf, size_t len)
{
    static char cache[24];
    static bool done;
    if (done) {
        strlcpy(buf, cache, len);
        return;
    }
    const esp_partition_t *p = esp_ota_get_running_partition();
    uint32_t total = p ? p->size : 0;
    uint32_t used = 0;
    if (p) {
        esp_partition_pos_t pos = { .offset = p->address, .size = p->size };
        esp_image_metadata_t meta;
        if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta) == ESP_OK) {
            used = meta.image_len;
        }
    }
    if (used && total) {
        snprintf(cache, sizeof(cache), "%.1f/%.1fMB", used / 1048576.0f, total / 1048576.0f);
    } else if (total) {
        snprintf(cache, sizeof(cache), "--/%.1fMB", total / 1048576.0f);
    } else {
        strlcpy(cache, "--", sizeof(cache));
    }
    done = true;
    strlcpy(buf, cache, len);
}

static void timer_text(int m, char *buf, size_t len)
{
    if (m <= 0) {
        strlcpy(buf, "OFF", len);
    } else if (m < 60) {
        snprintf(buf, len, "%dm", m);
    } else {
        snprintf(buf, len, "%dh%02dm", m / 60, m % 60);
    }
}

static void settings_value(int idx, char *buf, size_t len)
{
    app_state_t *st = app_state_get();
    config_t *cfg = config_get();
    switch (idx) {
    case 0: snprintf(buf, len, "%.0f℃", cfg->setpoint_c); break;
    case 1: strlcpy(buf, mode_name(cfg->mode), len); break;
    case 2:
        if (!cfg->flash_on) strlcpy(buf, "OFF", len);
        else snprintf(buf, len, "%u%%", cfg->flash_bright);
        break;
    case 3: strlcpy(buf, app_state_get()->network_paused ? "暂停" : (cfg->web_enabled ? "开" : "关"), len); break;
    case 4:
        if (st->wifi_connected) strlcpy(buf, "已连接", len);
        else strlcpy(buf, "未连接", len);
        break;
    case 5:
        if (cfg->screen_off_s == 0) strlcpy(buf, "常亮", len);
        else snprintf(buf, len, "%ds", cfg->screen_off_s);
        break;
    case 6:
        timer_text(cfg->timer_min, buf, len);
        break;
    case 7: {
        uint32_t now = now_ms();
        if (st->reserve_active && (int32_t)(st->reserve_end_ms - now) > 0) {
            int left = (int)((st->reserve_end_ms - now + 59999U) / 60000U);
            snprintf(buf, len, "%d 分后", left);
        } else {
            strlcpy(buf, "OFF", len);
        }
        break;
    }
    case 8:
        if (cfg->power_limit_w == 0) strlcpy(buf, "OFF", len);
        else snprintf(buf, len, "%uW", cfg->power_limit_w);
        break;
    case 9:
        if (cfg->temp_offset_c == 0.0f && cfg->voltage_offset_mv == 0 &&
            cfg->current_offset_ma == 0) {
            strlcpy(buf, "默认", len);
        } else if (cfg->voltage_offset_mv == 0 && cfg->current_offset_ma == 0) {
            snprintf(buf, len, "%+.1f℃", cfg->temp_offset_c);
        } else if (cfg->temp_offset_c == 0.0f && cfg->current_offset_ma == 0) {
            snprintf(buf, len, "%+dmV", cfg->voltage_offset_mv);
        } else if (cfg->temp_offset_c == 0.0f && cfg->voltage_offset_mv == 0) {
            snprintf(buf, len, "%+dmA", cfg->current_offset_ma);
        } else {
            strlcpy(buf, "已校准", len);
        }
        break;
    case 10:
        if (fault_log_count() > 0) snprintf(buf, len, "%d 条", fault_log_count());
        else strlcpy(buf, "无", len);
        break;
    case 11:
        if (reset_log_count() > 0) snprintf(buf, len, "%d 条", reset_log_count());
        else strlcpy(buf, "无", len);
        break;
    case 12: buf[0] = '\0'; break;
    case 13: buf[0] = '\0'; break;
    case 14: buf[0] = '\0'; break;
    default: strlcpy(buf, "v" WANGZAI_VERSION, len); break;
    }
}

static void show_notice(const char *text)
{
    strlcpy(s_notice_text, text, sizeof(s_notice_text));
    s_saved_until = now_ms() + 3000;
}

static void show_saved(void)
{
    show_notice("已保存");
}

static void draw_settings(void)
{
    if (s_saved_until > now_ms() && s_notice_text[0]) draw_notice_title(s_notice_text); else draw_title("系统选项");
    u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
    for (int i = 0; i < 3; i++) {
        int idx = s_scroll + i;
        if (idx >= (int)SETTINGS_COUNT) break;
        int y = 28 + i * 16;
        char val[24];
        settings_value(idx, val, sizeof(val));

        if (idx == s_sel) {
            u8g2_DrawBox(&s_lcd, 0, y - 11, 128, 13);
            u8g2_SetDrawColor(&s_lcd, 0);
            u8g2_DrawUTF8(&s_lcd, 4, y, SETTINGS[idx]);
            if (val[0]) {
                int w = (int)u8g2_GetUTF8Width(&s_lcd, val);
                u8g2_DrawUTF8(&s_lcd, 124 - w, y, val);
            }
            u8g2_SetDrawColor(&s_lcd, 1);
        } else {
            u8g2_DrawUTF8(&s_lcd, 4, y, SETTINGS[idx]);
            if (val[0]) {
                int w = (int)u8g2_GetUTF8Width(&s_lcd, val);
                u8g2_DrawUTF8(&s_lcd, 124 - w, y, val);
            }
        }
    }
}

static void draw_edit(void)
{
    config_t *cfg = config_get();
    char title[48];
    if (s_cal_mode == 1) {
        snprintf(title, sizeof(title), "温度补偿 %+.1f℃", s_edit_value / 10.0f);
    } else if (s_cal_mode == 2) {
        snprintf(title, sizeof(title), "电压补偿 %+dmV", s_edit_value);
    } else if (s_cal_mode == 3) {
        snprintf(title, sizeof(title), "电流补偿 %+dmA", s_edit_value);
    } else {
        snprintf(title, sizeof(title), "%s", s_edit_power ? "限制输出功率" :
                 (s_edit_reserve ? "定时预约" :
                  (s_edit_timer ? "定时关机" : (s_edit_flash ? "手电筒亮度" : "设定温度"))));
    }
    if (s_saved_until > now_ms() && s_notice_text[0]) draw_notice_title(s_notice_text); else draw_title(title);

    if (s_cal_mode) {
        app_state_t *st = app_state_get();
        char live[32];
        char after[32];
        if (s_cal_mode == 1) {
            float raw = st->temp_c - cfg->temp_offset_c;
            float adjusted = raw + s_edit_value / 10.0f;
            if (st->temp_ok) {
                snprintf(live, sizeof(live), "实时 %.1f℃", raw);
                snprintf(after, sizeof(after), "校准后 %.1f℃", adjusted);
            } else {
                strlcpy(live, "实时 --", sizeof(live));
                strlcpy(after, "校准后 --", sizeof(after));
            }
        } else if (s_cal_mode == 2) {
            float raw = st->bus_v - cfg->voltage_offset_mv / 1000.0f;
            float adjusted = raw + s_edit_value / 1000.0f;
            if (st->ina_ok) {
                snprintf(live, sizeof(live), "实时 %.2fV", raw);
                snprintf(after, sizeof(after), "校准后 %.2fV", adjusted);
            } else {
                strlcpy(live, "实时 --", sizeof(live));
                strlcpy(after, "校准后 --", sizeof(after));
            }
        } else {
            float raw = st->current_a - cfg->current_offset_ma / 1000.0f;
            float adjusted = raw + s_edit_value / 1000.0f;
            if (st->ina_ok) {
                snprintf(live, sizeof(live), "实时 %.2fA", raw);
                snprintf(after, sizeof(after), "校准后 %.2fA", adjusted);
            } else {
                strlcpy(live, "实时 --", sizeof(live));
                strlcpy(after, "校准后 --", sizeof(after));
            }
        }
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        int lw = (int)u8g2_GetUTF8Width(&s_lcd, live);
        u8g2_DrawUTF8(&s_lcd, (128 - lw) / 2, 28, live);

        u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
        int aw = (int)u8g2_GetUTF8Width(&s_lcd, after);
        u8g2_DrawUTF8(&s_lcd, (128 - aw) / 2, 47, after);
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        u8g2_DrawHLine(&s_lcd, 0, 48, 128);
        u8g2_DrawUTF8(&s_lcd, 2, 61, "-/返回");
        u8g2_DrawUTF8(&s_lcd, 88, 61, "+/保存");
        return;
    }

    char val[16];
    bool timer_off = (s_edit_timer || s_edit_power) && s_edit_value == 0;
    if (timer_off) {
        strlcpy(val, "OFF", sizeof(val));
    } else if (s_edit_timer) {
        timer_text(s_edit_value, val, sizeof(val));
    } else if (s_edit_power) {
        snprintf(val, sizeof(val), "%dW", s_edit_value);
    } else {
        snprintf(val, sizeof(val), "%d", s_edit_value);
    }

    if (timer_off) {
        u8g2_SetFont(&s_lcd, u8g2_font_helvB18_tf);
        int w = (int)u8g2_GetUTF8Width(&s_lcd, val);
        u8g2_DrawUTF8(&s_lcd, (128 - w) / 2, 44, val);
    } else {
        u8g2_SetFont(&s_lcd, u8g2_font_helvB24_tf);
        int w = (int)u8g2_GetUTF8Width(&s_lcd, val);
        if (s_blink_on) {
            u8g2_DrawUTF8(&s_lcd, (128 - w) / 2, 44, val);
        }
        if (s_edit_flash) {
            u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
            u8g2_DrawUTF8(&s_lcd, 98, 44, "%");
        } else if (!s_edit_timer && !s_edit_power) {
            u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
            u8g2_DrawUTF8(&s_lcd, 96, 44, "℃");
        }
    }

    u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
    u8g2_DrawHLine(&s_lcd, 0, 48, 128);
    u8g2_DrawUTF8(&s_lcd, 2, 61, "-/返回");
    u8g2_DrawUTF8(&s_lcd, 88, 61, s_edit_flash ? "+/完成" : "+/保存");
}

static void draw_subpage(void)
{
    char title[32];
    const char *opts[6];
    int count = 0;

    switch (s_sub) {
    case SUB_MODE:
        strlcpy(title, "控温模式", sizeof(title));
        opts[0] = "实时"; opts[1] = "回差"; opts[2] = "智控"; count = 3;
        break;
    case SUB_NETWORK:
        strlcpy(title, "网络连接", sizeof(title));
        opts[0] = "WiFi 开关"; opts[1] = "网页后台"; opts[2] = "查看 IP"; count = 3;
        break;
    case SUB_SCREEN:
        strlcpy(title, "屏幕设置", sizeof(title));
        opts[0] = "自动息屏"; opts[1] = "旋转屏幕"; count = 2;
        break;
    case SUB_CAL:
        snprintf(title, sizeof(title), "校准与补偿 %d/2", s_sub_sel / 3 + 1);
        opts[0] = "温度补偿"; opts[1] = "电压补偿"; opts[2] = "电流补偿";
        opts[3] = "恢复默认"; count = 4;
        break;
    case SUB_SCREEN_OFF:
        strlcpy(title, "自动息屏", sizeof(title));
        opts[0] = "常亮"; opts[1] = "15秒"; opts[2] = "30秒";
        opts[3] = "60秒"; opts[4] = "120秒"; opts[5] = "300秒";
        count = 6;
        break;
    case SUB_FLASH:
        strlcpy(title, "手电筒", sizeof(title));
        count = 3;
        break;
    case SUB_RESTORE:
        strlcpy(title, "恢复出厂", sizeof(title));
        opts[0] = "取消"; opts[1] = "确认恢复出厂"; count = 2;
        break;
    case SUB_FAULTS:
        strlcpy(title, "历史故障", sizeof(title));
        count = fault_log_count();
        break;
    case SUB_HELP:
        if (s_help_detail) {
            strlcpy(title, HELP_NAMES[s_help_topic % 4], sizeof(title));
        } else {
            strlcpy(title, "操作说明", sizeof(title));
        }
        count = 4;
        break;
    case SUB_RESET_LOG:
        strlcpy(title, "重启记录", sizeof(title));
        count = reset_log_count() + 1;
        break;
    default:
        static const char *about_titles[] = {"关于","设备信息","系统信息","输出数据","网络信息","固件信息","芯片状态"};
        strlcpy(title, about_titles[s_about_page % 7], sizeof(title));
        count = 0;
        break;
    }

    if (s_saved_until > now_ms() && s_notice_text[0]) draw_notice_title(s_notice_text); else draw_title(title);

    if (s_sub == SUB_ABOUT) {
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        if (s_about_page == 0) {
            char about_name[65];
            strlcpy(about_name, config_get()->screen_title[0] ? config_get()->screen_title : config_get()->device_name, sizeof(about_name));
            u8g2_DrawUTF8(&s_lcd, 4, 30, about_name);
            u8g2_DrawUTF8(&s_lcd, 4, 46, "版本：v" WANGZAI_VERSION);
            {
                const char *url = "Wznsg.DIY.zztxa.Top";
                int left = 8 + u8g2_GetUTF8Width(&s_lcd, "作者：");
                int travel = (int)u8g2_GetUTF8Width(&s_lcd, url) - (128 - left);
                int offset = 0;
                if (travel > 0) {
                    uint32_t phase = (now_ms() - s_author_start) % (2000U + travel * 40U);
                    if (phase > 1000) offset = (int)((phase - 1000) / 40);
                    if (offset > travel) offset = travel;
                }
                u8g2_DrawUTF8(&s_lcd, 4, 62, "作者：");
                u8g2_SetClipWindow(&s_lcd, left, 49, 128, 64);
                u8g2_DrawUTF8(&s_lcd, left - offset, 62, url);
                u8g2_SetMaxClipWindow(&s_lcd);
            }
        } else if (s_about_page == 1) {
            char line[48];
            uint8_t mac[6] = { 0 };
            esp_read_mac(mac, ESP_MAC_WIFI_STA);
            snprintf(line, sizeof(line), "UUID：%s", app_state_get()->uuid);
            u8g2_DrawUTF8(&s_lcd, 4, 30, line);
            snprintf(line, sizeof(line), "芯片：%s", chip_name());
            u8g2_DrawUTF8(&s_lcd, 4, 46, line);
            snprintf(line, sizeof(line), "MAC %02X%02X%02X%02X%02X%02X",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            u8g2_DrawUTF8(&s_lcd, 4, 62, line);
        } else if (s_about_page == 2) {
            char line[48], upbuf[32], stbuf[24];
            uptime_text(upbuf, sizeof(upbuf));
            storage_text(stbuf, sizeof(stbuf));
            snprintf(line, sizeof(line), "运行时间：%s", upbuf);
            u8g2_DrawUTF8(&s_lcd, 4, 30, line);
            snprintf(line, sizeof(line), "空闲内存：%uKB",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024));
            u8g2_DrawUTF8(&s_lcd, 4, 46, line);
            snprintf(line, sizeof(line), "已用存储：%s", stbuf);
            u8g2_DrawUTF8(&s_lcd, 4, 62, line);
        } else if (s_about_page == 3) {
            app_state_t *st = app_state_get();
            char line[56];
            uint32_t one = st->heater_on ? st->session_s : st->last_output_s;
            char tbuf[24];
            if (one == 0 && !st->heater_on) {
                strlcpy(tbuf, "--m--s", sizeof(tbuf));
            } else if (one < 3600) {
                snprintf(tbuf, sizeof(tbuf), "%lum%02lus",
                         (unsigned long)(one / 60), (unsigned long)(one % 60));
            } else {
                snprintf(tbuf, sizeof(tbuf), "%luh%02lum%02lus",
                         (unsigned long)(one / 3600),
                         (unsigned long)((one % 3600) / 60),
                         (unsigned long)(one % 60));
            }
            snprintf(line, sizeof(line), "单次输出：%s", tbuf);
            u8g2_DrawUTF8(&s_lcd, 4, 30, line);
            uint32_t total = st->total_output_s;
            if (total < 3600) {
                snprintf(tbuf, sizeof(tbuf), "%lum%02lus",
                         (unsigned long)(total / 60), (unsigned long)(total % 60));
            } else {
                snprintf(tbuf, sizeof(tbuf), "%luh%02lum%02lus",
                         (unsigned long)(total / 3600),
                         (unsigned long)((total % 3600) / 60),
                         (unsigned long)(total % 60));
            }
            snprintf(line, sizeof(line), "使用输出：%s", tbuf);
            u8g2_DrawUTF8(&s_lcd, 4, 46, line);
            snprintf(line, sizeof(line), "输出功率：%u%%", st->duty);
            u8g2_DrawUTF8(&s_lcd, 4, 62, line);
        } else if (s_about_page == 4) {
            char line[48];
            app_state_t *st = app_state_get();
            if (st->wifi_connected) {
                snprintf(line, sizeof(line), "WiFi：%.10s", st->ssid[0] ? st->ssid : "--");
                u8g2_DrawUTF8(&s_lcd, 4, 30, line);
                snprintf(line, sizeof(line), "IP：%s", st->ip[0] ? st->ip : "--");
                u8g2_DrawUTF8(&s_lcd, 4, 46, line);
                snprintf(line, sizeof(line), "信号：%d dBm", st->rssi);
                u8g2_DrawUTF8(&s_lcd, 4, 62, line);
            } else {
                u8g2_DrawUTF8(&s_lcd, 4, 30, "WiFi：未连接");
                u8g2_DrawUTF8(&s_lcd, 4, 46, "IP：--");
                u8g2_DrawUTF8(&s_lcd, 4, 62, "信号：--");
            }
        } else if (s_about_page == 5) {
            char line[48];
            snprintf(line, sizeof(line), "构建：%s", __DATE__);
            u8g2_DrawUTF8(&s_lcd, 4, 30, line);
            u8g2_DrawUTF8(&s_lcd, 4, 46, "IDF ：v6.1");
            u8g2_DrawUTF8(&s_lcd, 4, 62, "版本：v" WANGZAI_VERSION);
        } else {
            app_state_t *st = app_state_get();
            char line[48];
            if (st->chip_temp_ok) {
                snprintf(line, sizeof(line), "芯片温度：%.1f℃", st->chip_temp_c);
            } else {
                strlcpy(line, "芯片温度：--", sizeof(line));
            }
            u8g2_DrawUTF8(&s_lcd, 4, 30, line);
            snprintf(line, sizeof(line), "芯片频率：%d MHz",
                     CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
            u8g2_DrawUTF8(&s_lcd, 4, 46, line);
            const char *state = !st->chip_temp_ok ? "不可用" :
                                (st->chip_temp_c > 70.0f ? "偏高" :
                                 (st->chip_temp_c > 55.0f ? "温热" : "正常"));
            snprintf(line, sizeof(line), "芯片状态：%s", state);
            u8g2_DrawUTF8(&s_lcd, 4, 62, line);
        }
        return;
    }

    if (s_sub == SUB_FAULTS) {
        if (s_fault_detail) {
            fault_log_entry_t e;
            if (!fault_log_get(s_fault_index, &e)) {
                s_fault_detail = false;
            } else {
                draw_title("故障详情");
                char line[48];
                snprintf(line, sizeof(line), "%s %s", e.code, e.title);
                u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
                int w = (int)u8g2_GetUTF8Width(&s_lcd, line);
                u8g2_DrawUTF8(&s_lcd, (128 - w) / 2, 30, line);

                char tbuf[24];
                if (e.epoch > 1700000000LL) {
                    time_t t = (time_t)e.epoch;
                    struct tm tmv;
                    localtime_r(&t, &tmv);
                    strftime(tbuf, sizeof(tbuf), "%m-%d %H:%M", &tmv);
                } else {
                    strlcpy(tbuf, "--", sizeof(tbuf));
                }
                char tline[40];
                snprintf(tline, sizeof(tline), "时间：%s", tbuf);
                u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
                u8g2_DrawUTF8(&s_lcd, 4, 46, tline);

                int dx = marquee_x(e.detail, 120, now_ms() - s_fault_scroll_start, 4, true);
                u8g2_DrawUTF8(&s_lcd, dx, 62, e.detail);
                return;
            }
        }
        int n = fault_log_count();
        int total = n > 0 ? n + 1 : 1;
        if (s_sub_sel >= total) s_sub_sel = 0;
        int first = s_sub_sel > 2 ? s_sub_sel - 2 : 0;
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        if (n == 0) {
            u8g2_DrawUTF8(&s_lcd, 4, 36, "暂无故障记录");
            return;
        }
        for (int i = 0; i < 3; i++) {
            int idx = first + i;
            if (idx >= total) break;
            int y = 28 + i * 16;
            char row[64];
            if (idx < n) {
                fault_log_entry_t e;
                if (!fault_log_get(idx, &e)) continue;
                snprintf(row, sizeof(row), "%s %s", e.code, e.title);
                draw_history_row(idx + 1, row, y, idx == s_sub_sel, true);
            } else {
                draw_history_row(0, "清除全部记录", y, idx == s_sub_sel, false);
            }
        }
        return;
    }

    if (s_sub == SUB_RESET_LOG) {
        int n = reset_log_count();
        int total = n > 0 ? n + 1 : 1;
        if (s_sub_sel >= total) s_sub_sel = 0;
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        if (n == 0) {
            u8g2_DrawUTF8(&s_lcd, 4, 36, "暂无异常重启");
            return;
        }
        int first = s_sub_sel > 2 ? s_sub_sel - 2 : 0;
        for (int i = 0; i < 3; i++) {
            int idx = first + i;
            if (idx >= total) break;
            int y = 28 + i * 16;
            if (idx < n) {
                uint8_t code = 0;
                if (!reset_log_get(idx, &code)) continue;
                char row[64];
                snprintf(row, sizeof(row), "R%02X %s", code, reset_log_reason_name(code));
                draw_history_row(idx + 1, row, y, idx == s_sub_sel, true);
            } else {
                draw_history_row(0, "清除全部记录", y, idx == s_sub_sel, false);
            }
        }
        return;
    }

    if (s_sub == SUB_HELP) {
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        if (!s_help_detail) {
            int first = s_sub_sel > 2 ? s_sub_sel - 2 : 0;
            for (int i = 0; i < 3; i++) {
                int idx = first + i;
                if (idx >= 4) break;
                int y = 28 + i * 16;
                if (idx == s_sub_sel) {
                    u8g2_DrawBox(&s_lcd, 0, y - 11, 128, 13);
                    u8g2_SetDrawColor(&s_lcd, 0);
                    u8g2_DrawUTF8(&s_lcd, 4, y, HELP_NAMES[idx]);
                    int w = (int)u8g2_GetUTF8Width(&s_lcd, HELP_SUMMARY[idx]);
                    u8g2_DrawUTF8(&s_lcd, 124 - w, y, HELP_SUMMARY[idx]);
                    u8g2_SetDrawColor(&s_lcd, 1);
                } else {
                    u8g2_DrawUTF8(&s_lcd, 4, y, HELP_NAMES[idx]);
                    int w = (int)u8g2_GetUTF8Width(&s_lcd, HELP_SUMMARY[idx]);
                    u8g2_DrawUTF8(&s_lcd, 124 - w, y, HELP_SUMMARY[idx]);
                }
            }
            return;
        }

        u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
        uint32_t el = now_ms() - s_help_scroll_start;
        for (int i = 0; i < 3; i++) {
            const char *text = HELP_DETAIL[s_help_topic % 4][i];
            int x = marquee_x(text, 124, el, 4, false);
            u8g2_DrawUTF8(&s_lcd, x, 30 + i * 16, text);
        }
        return;
    }

    if (s_sub == SUB_CAL) {
        config_t *cfg = config_get();
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        char rows[4][32];
        snprintf(rows[0], sizeof(rows[0]), "温度补偿 %+.1f℃", cfg->temp_offset_c);
        snprintf(rows[1], sizeof(rows[1]), "电压补偿 %+dmV", cfg->voltage_offset_mv);
        snprintf(rows[2], sizeof(rows[2]), "电流补偿 %+dmA", cfg->current_offset_ma);
        strlcpy(rows[3], "恢复默认", sizeof(rows[3]));
        int start = (s_sub_sel / 3) * 3;
        for (int i = 0; i < 3; i++) {
            int idx = start + i;
            if (idx >= 4) break;
            int y = 28 + i * 16;
            if (idx == s_sub_sel) {
                u8g2_DrawBox(&s_lcd, 0, y - 11, 128, 13);
                u8g2_SetDrawColor(&s_lcd, 0);
                u8g2_DrawUTF8(&s_lcd, 4, y, rows[idx]);
                u8g2_SetDrawColor(&s_lcd, 1);
            } else {
                u8g2_DrawUTF8(&s_lcd, 4, y, rows[idx]);
            }
        }
        /* 不再在第三行位置画“返回/+”，避免和电流补偿叠在一起；页码放在标题里 */
        return;
    }

    if (s_sub == SUB_FLASH) {
        config_t *cfg = config_get();
        u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
        char rows[3][24];
        snprintf(rows[0], sizeof(rows[0]), "开关：%s", cfg->flash_on ? "开" : "关");
        snprintf(rows[1], sizeof(rows[1]), "亮度：%u%%", cfg->flash_bright);
        snprintf(rows[2], sizeof(rows[2]), "SOS：%s", cfg->flash_sos ? "开" : "关");
        for (int i = 0; i < 3; i++) {
            int y = 28 + i * 16;
            if (i == s_sub_sel) {
                u8g2_DrawBox(&s_lcd, 0, y - 11, 128, 13);
                u8g2_SetDrawColor(&s_lcd, 0);
                u8g2_DrawUTF8(&s_lcd, 4, y, rows[i]);
                u8g2_SetDrawColor(&s_lcd, 1);
            } else {
                u8g2_DrawUTF8(&s_lcd, 4, y, rows[i]);
            }
        }
        return;
    }

    u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
    int first = 0;
    if (s_sub == SUB_SCREEN_OFF && s_sub_sel > 2) first = s_sub_sel - 2;
    for (int i = 0; i < 3; i++) {
        int idx = first + i;
        if (idx >= count) break;
        int y = 28 + i * 16;
        if (idx == s_sub_sel) {
            u8g2_DrawBox(&s_lcd, 0, y - 11, 128, 13);
            u8g2_SetDrawColor(&s_lcd, 0);
            u8g2_DrawUTF8(&s_lcd, 5, y, opts[idx]);
            u8g2_SetDrawColor(&s_lcd, 1);
        } else {
            u8g2_DrawUTF8(&s_lcd, 5, y, opts[idx]);
        }
    }
}

static void draw_provision(void)
{
    draw_title("网页后台");
    u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
    char ap_name[80];
    snprintf(ap_name, sizeof(ap_name), "AP：%s", config_get()->device_name);
    u8g2_DrawUTF8(&s_lcd, 4, 32, ap_name);

    const char *line2 = "连接设备WiFi后，手机浏览器访问：192.168.4.1，即可进入后台！";
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int x = marquee_x(line2, 124, now_ms() - s_prov_scroll_start, 4, false);
    u8g2_DrawUTF8(&s_lcd, x, 56, line2);
}

static const char *fault_code(const char *fault)
{
    return fault_code_name(fault);
}

static const char *fault_detail(const char *fault)
{
    return fault_cause_text(fault, app_state_get()->heater_interrupted);
}

static void draw_alert(void)
{
    app_state_t *st = app_state_get();
    bool show_stop = (now_ms() / 3000U) % 2U;
    draw_notice_title(show_stop ? "已停止加热" : "设备异常");

    const char *msgs[4];
    int n = 0;
    if (st->fault[0] &&
        strcmp(st->fault, "温度传感器异常") != 0 &&
        strcmp(st->fault, "功率传感器异常") != 0) {
        msgs[n++] = st->fault;
    }
    if (!st->temp_ok) msgs[n++] = "温度传感器异常";
    if (!st->ina_ok && !st->ina_ignored) msgs[n++] = "功率传感器异常";
    if (n == 0) {
        msgs[n++] = st->fault[0] ? st->fault : "设备异常";
    }

    const char *msg = msgs[(now_ms() / 6000U) % (uint32_t)n];
    char line[48];
    bool show_temp = strcmp(msg, "温度偏高") == 0 && ((now_ms() / 3000U) % 2U);
    if (show_temp) {
        if (st->temp_ok) snprintf(line, sizeof(line), "温度：%.1f℃", st->temp_c);
        else strlcpy(line, "温度：--", sizeof(line));
    } else {
        snprintf(line, sizeof(line), "%s %s", fault_code(msg), msg);
    }
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);

    static char s_alert_line_last[64];
    static uint32_t s_alert_line_start;
    if (strcmp(line, s_alert_line_last) != 0) {
        strlcpy(s_alert_line_last, line, sizeof(s_alert_line_last));
        s_alert_line_start = now_ms();
    }
    int x = marquee_x(line, 124, now_ms() - s_alert_line_start, 4, true);
    u8g2_DrawUTF8(&s_lcd, x, 34, line);
    u8g2_DrawUTF8(&s_lcd, x + 1, 34, line);   /* 1px 重影，模拟加粗 */

    static char s_alert_last[64];
    static uint32_t s_alert_start;
    const char *detail = fault_detail(msg);
    if (strcmp(detail, s_alert_last) != 0) {
        strlcpy(s_alert_last, detail, sizeof(s_alert_last));
        s_alert_start = now_ms();
    }
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int dx = marquee_x(detail, 124, now_ms() - s_alert_start, 4, true);
    u8g2_DrawUTF8(&s_lcd, dx, 58, detail);
}

static void draw_toast(void)
{
    if (s_toast[0] == '\0') return;
    u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
    int w = (int)u8g2_GetUTF8Width(&s_lcd, s_toast);
    u8g2_DrawBox(&s_lcd, 0, 50, 128, 14);
    u8g2_SetDrawColor(&s_lcd, 0);
    u8g2_DrawUTF8(&s_lcd, (128 - w) / 2, 61, s_toast);
    u8g2_SetDrawColor(&s_lcd, 1);
}

static void draw_center_text(const char *text, int y, const uint8_t *font)
{
    u8g2_SetFont(&s_lcd, font);
    int w = (int)u8g2_GetUTF8Width(&s_lcd, text);
    int x = (128 - w) / 2;
    if (x < 0) x = 0;
    u8g2_DrawUTF8(&s_lcd, x, y, text);
}

static void draw_shutdown(void)
{
    u8g2_ClearBuffer(&s_lcd);
    if (s_shutdown_overtemp) {
        draw_center_text("X 温度过高", 15, u8g2_font_wqy15_t_gb2312b);
        draw_center_text("温度超过53℃", 38, u8g2_font_wqy15_t_gb2312b);
        draw_center_text("即将自动断电！", 58, u8g2_font_wqy15_t_gb2312b);
    } else {
        draw_center_text("X 严重亏电", 15, u8g2_font_wqy15_t_gb2312b);
        draw_center_text("请充电后再使用！", 38, u8g2_font_wqy15_t_gb2312b);
        draw_center_text("即将自动断电！", 58, u8g2_font_wqy15_t_gb2312b);
    }
}

static void draw_critical(void)
{
    app_state_t *st = app_state_get();
    u8g2_ClearBuffer(&s_lcd);

    const char *msgs[] = {
        "双击K2开关照明，长按K2开启SOS，请火速充电！",
        st->battery_pct <= -15 ? "电量不足，请火速充电！" : "电量不足，请立即充电！",
    };
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int w0 = (int)u8g2_GetUTF8Width(&s_lcd, msgs[0]);
    int w1 = (int)u8g2_GetUTF8Width(&s_lcd, msgs[1]);
    uint32_t d0 = (w0 <= 124) ? 2500U : 1000U + (uint32_t)(w0 + 4) * 40U + 300U;
    uint32_t d1 = (w1 <= 124) ? 2500U : 1000U + (uint32_t)(w1 + 4) * 40U + 300U;
    uint32_t total = d0 + d1;
    uint32_t now = now_ms() - s_critical_start;
    uint32_t phase = now % total;
    int idx = (phase < d0) ? 0 : 1;
    uint32_t msg_elapsed = (idx == 0) ? phase : phase - d0;
    int x = marquee_once_x(msgs[idx], 124, msg_elapsed, 4, true);
    u8g2_DrawUTF8(&s_lcd, x, 15, msgs[idx]);

    char line[40];
    uint32_t page = now / 4000U;
    if ((page % 2U) == 0) {
        snprintf(line, sizeof(line), "剩余电量：%d%%", st->battery_pct);
        draw_center_text(line, 38, u8g2_font_wqy15_t_gb2312b);
        snprintf(line, sizeof(line), "当前电压：%.2fV", st->bus_v);
        draw_center_text(line, 58, u8g2_font_wqy15_t_gb2312b);
    } else {
        if (st->temp_ok) snprintf(line, sizeof(line), "当前：%.1f℃", st->temp_c);
        else strlcpy(line, "当前：--", sizeof(line));
        draw_center_text(line, 38, u8g2_font_wqy15_t_gb2312b);

        time_t t = time(NULL);
        if (t <= 1700000000) {
            draw_center_text("时间：未同步", 58, u8g2_font_wqy15_t_gb2312b);
        } else {
            struct tm tmv;
            localtime_r(&t, &tmv);
            bool show_time = ((page / 2U) % 2U) == 1U;
            if (show_time) {
                char hm[16];
                strftime(hm, sizeof(hm), "%H:%M:%S", &tmv);
                snprintf(line, sizeof(line), "时间：%s", hm);
            } else {
                char ymd[16];
                strftime(ymd, sizeof(ymd), "%y/%m/%d", &tmv);
                snprintf(line, sizeof(line), "日期：%s", ymd);
            }
            draw_center_text(line, 58, u8g2_font_wqy15_t_gb2312b);
        }
    }
}

static void render(void)
{
    if (!s_screen_on || !s_ready) return;

    uint32_t now = now_ms();
    if (s_state != s_last_state) {
        s_last_state = s_state;
        s_scroll_title[0] = '\0';
        s_scroll_start = now;
    }
    if (s_shutdown_page || app_state_get()->battery_shutdown) {
        draw_shutdown();
        u8g2_SendBuffer(&s_lcd);
        return;
    }
    if (app_state_get()->battery_critical) {
        if (!s_critical_active) {
            s_critical_active = true;
            s_critical_start = now;
            s_critical_k2_ms = 0;
            s_state = UI_HOME;
            s_cal_mode = 0;
            s_cal_pending = false;
            s_edit_timer = false;
            s_edit_flash = false;
            s_fault_detail = false;
            s_help_detail = false;
        }
        draw_critical();
        u8g2_SendBuffer(&s_lcd);
        return;
    }
    s_critical_active = false;
    if (s_msg_until > now) {
        u8g2_ClearBuffer(&s_lcd);
        draw_title(s_msg_title);
        u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
        int w = (int)u8g2_GetUTF8Width(&s_lcd, s_msg_line);
        if (w > 120) {
            uint32_t need = 1000U + (uint32_t)(w + 128) * 40U + 1000U;
            if (need > 12000U) need = 12000U;
            if (s_msg_until < s_msg_start + need) {
                s_msg_until = s_msg_start + need;
            }
        }
        int x = marquee_x(s_msg_line, 120, now - s_msg_start, 4, true);
        u8g2_DrawUTF8(&s_lcd, x, 47, s_msg_line);
        u8g2_SendBuffer(&s_lcd);
        return;
    }

    if (s_provision) {
        if (now_ms() < s_provision_until) {
            u8g2_ClearBuffer(&s_lcd);
            draw_provision();
            u8g2_SendBuffer(&s_lcd);
            return;
        }
        s_provision = false;
        wifi_mgr_exit_provisioning();
    }

    u8g2_ClearBuffer(&s_lcd);
    bool flashlight_ui =
        (s_state == UI_SUBPAGE && s_sub == SUB_FLASH) ||
        (s_state == UI_EDIT && s_edit_flash);
    if (app_state_get()->fault[0] && !flashlight_ui) {
        draw_alert();
    } else {
        switch (s_state) {
        case UI_HOME: draw_home(); break;
        case UI_SETTINGS: draw_settings(); break;
        case UI_EDIT: draw_edit(); break;
        case UI_SUBPAGE: draw_subpage(); break;
        case UI_POWEROFF: draw_poweroff(); break;
        default: draw_home(); break;
        }
    }
    draw_toast();
    u8g2_SendBuffer(&s_lcd);
}

static void toast(const char *text)
{
    show_notice(text);
}

static void screen_off(void)
{
    if (s_ready) {
        u8g2_ClearBuffer(&s_lcd);
        u8g2_SendBuffer(&s_lcd);
        u8g2_SetPowerSave(&s_lcd, 1);
    }
    s_screen_on = false;
}

static void screen_wake(void)
{
    if (!s_ready) {
        s_screen_on = true;
        return;
    }
    u8g2_SetPowerSave(&s_lcd, 0);
    u8g2_SetContrast(&s_lcd, config_get()->contrast);
    s_screen_on = true;
    s_activity_ms = now_ms();
}

static void cal_apply(int dir, int units)
{
    int step = (s_cal_mode == 1) ? 1 : 10;
    int lo = (s_cal_mode == 1) ? -100 : ((s_cal_mode == 3) ? -2000 : -1000);
    int hi = (s_cal_mode == 1) ? 100 : ((s_cal_mode == 3) ? 2000 : 1000);
    s_edit_value += dir * units * step;
    if (s_edit_value < lo) s_edit_value = lo;
    if (s_edit_value > hi) s_edit_value = hi;
    s_blink_on = true;
    s_blink_ms = now_ms();
}

static void start_cal(int mode)
{
    config_t *cfg = config_get();
    app_state_t *st = app_state_get();

    /* 校准期间必须停加热，避免边加热边校准 */
    st->heater_on = false;
    st->timer_active = false;
    st->duty = 0;
    heater_off();

    s_cal_mode = mode;
    s_cal_pending = false;
    s_cal_pending_dir = 0;
    s_cal_pending_ms = 0;
    s_edit_timer = false;
    s_edit_flash = false;
    s_edit_value = (mode == 1) ? (int)(cfg->temp_offset_c * 10.0f) :
                   (mode == 2 ? cfg->voltage_offset_mv : cfg->current_offset_ma);
    s_state = UI_EDIT;
    s_blink_ms = now_ms();
    s_blink_on = true;
}

static void save_cal(void)
{
    config_t *cfg = config_get();
    if (s_cal_mode == 1) cfg->temp_offset_c = s_edit_value / 10.0f;
    else if (s_cal_mode == 2) cfg->voltage_offset_mv = s_edit_value;
    else if (s_cal_mode == 3) cfg->current_offset_ma = s_edit_value;
    config_save();
    s_cal_mode = 0;
    s_cal_pending = false;
    show_saved();
    s_state = UI_SETTINGS;
}

static void start_edit(int value, bool timer, bool flash)
{
    s_edit_value = value;
    s_edit_timer = timer;
    s_edit_reserve = false;
    s_edit_flash = flash;
    s_edit_power = false;
    s_flash_click_ms = 0;
    s_flash_click_dir = 0;
    s_flash_pending = false;
    if (flash) s_flash_orig = config_get()->flash_bright;
    if (!timer && !flash) {
        s_temp_click_ms = 0;
        s_temp_click_dir = 0;
    }
    s_state = UI_EDIT;
    s_blink_ms = now_ms();
    s_blink_on = true;
}

/* 定时预约：复用定时关机的编辑界面（10 分钟一档，0 = 取消） */
static void start_reserve_edit(void)
{
    app_state_t *st = app_state_get();
    int minutes = 30;
    if (st->reserve_active) {
        uint32_t now = now_ms();
        if ((int32_t)(st->reserve_end_ms - now) > 0) {
            minutes = (int)((st->reserve_end_ms - now) / 60000U);
            if (minutes < 1) minutes = 1;
        }
    } else if (config_get()->reserve_min > 0) {
        minutes = config_get()->reserve_min;
    }
    start_edit(minutes, true, false);
    s_edit_reserve = true;
}

static void save_edit(void)
{
    config_t *cfg = config_get();
    app_state_t *st = app_state_get();
    if (s_edit_reserve) {
        if (s_edit_value <= 0) {
            st->reserve_active = false;
            show_notice("预约已取消");
        } else if (st->heater_on) {
            show_notice("加热中不能预约");
        } else if (st->charging && !cfg->allow_charge_heat) {
            show_notice("充电中无法加热");
        } else {
            cfg->reserve_min = (uint16_t)s_edit_value;
            st->reserve_min = (uint16_t)s_edit_value;
            st->reserve_active = true;
            st->reserve_end_ms = now_ms() + (uint32_t)s_edit_value * 60000U;
            config_save();
            show_notice("预约已启动");
        }
        s_state = UI_SETTINGS;
        return;
    }
    if (s_edit_flash) {
        cfg->flash_bright = (uint8_t)s_edit_value;
        flashlight_set(cfg->flash_on, cfg->flash_bright, cfg->flash_sos);
        config_save();
        s_state = UI_SETTINGS;
        return;
    }
    if (s_edit_power) {
        cfg->power_limit_w = (uint8_t)s_edit_value;
        config_save();
        show_saved();
        s_state = UI_SETTINGS;
        return;
    }
    if (s_edit_timer) {
        cfg->timer_min = (uint16_t)s_edit_value;
        app_state_get()->timer_min = (uint16_t)s_edit_value;
    } else {
        cfg->setpoint_c = (float)s_edit_value;
        app_state_get()->setpoint_c = (float)s_edit_value;
    }
    config_save();
    show_saved();
    s_state = UI_SETTINGS;
}

static void open_sub(sub_kind_t kind)
{
    s_sub = kind;
    s_sub_sel = 0;
    s_about_page = 0;
    s_author_start = now_ms();
    s_fault_detail = false;
    s_fault_index = 0;
    s_help_detail = false;
    s_help_topic = 0;
    s_hist_scroll_start = now_ms();
    s_state = UI_SUBPAGE;
}

static void handle_settings_enter(void)
{
    config_t *cfg = config_get();
    app_state_t *st = app_state_get();
    switch (s_sel) {
    case 0: start_edit((int)cfg->setpoint_c, false, false); break;
    case 1: open_sub(SUB_MODE); break;
    case 2: open_sub(SUB_FLASH); break;
    case 3:
        if (st->network_paused) { show_notice("低电暂停联网"); break; }
        cfg->web_enabled = !cfg->web_enabled;
        config_save();
        web_server_set_enabled(cfg->web_enabled);
        if (cfg->web_enabled && !app_state_get()->wifi_connected && wifi_mgr_ready()) {
            wifi_mgr_enter_provisioning();
        }
        show_notice(cfg->web_enabled ? "网页后台已开启" : "网页后台已关闭");
        break;
    case 4: open_sub(SUB_NETWORK); break;
    case 5: open_sub(SUB_SCREEN); break;
    case 6: start_edit(cfg->timer_min, true, false); break;
    case 7: start_reserve_edit(); break;
    case 8:
        start_edit(cfg->power_limit_w, false, false);
        s_edit_power = true;
        s_power_click_ms = 0;
        s_power_click_dir = 0;
        break;
    case 9: open_sub(SUB_CAL); break;
    case 10: open_sub(SUB_FAULTS); break;
    case 11: open_sub(SUB_RESET_LOG); break;
    case 12: open_sub(SUB_HELP); break;
    case 13: open_sub(SUB_RESTORE); break;
    case 14:
        /* 系统断电：先显示 3 秒倒计时，不提供取消 */
        st->heater_on = false;
        st->timer_active = false;
        st->duty = 0;
        heater_off();
        s_poweroff_until = now_ms() + 3000U;
        s_activity_ms = now_ms();
        s_state = UI_POWEROFF;
        return;
    case 15: open_sub(SUB_ABOUT); break;
    default: break;
    }
}

static void handle_edit(btn_event_t ev)
{
    config_t *cfg = config_get();
    if (s_cal_mode) {
        int dir = (ev == BTN_K1_SHORT) ? -1 : ((ev == BTN_K2_SHORT) ? 1 : 0);
        if (dir) {
            uint32_t now = now_ms();
            if (s_cal_pending && s_cal_pending_dir == dir &&
                now - s_cal_pending_ms <= 350) {
                /* 双击：直接按 10 倍步进落值，不先加单步 */
                cal_apply(dir, 10);
                s_cal_pending = false;
            } else {
                if (s_cal_pending) cal_apply(s_cal_pending_dir, 1);
                s_cal_pending = true;
                s_cal_pending_dir = dir;
                s_cal_pending_ms = now;
            }
        }
        if (ev == BTN_K2_LONG) save_cal();
        if (ev == BTN_K1_LONG) {
            uint8_t back = (s_cal_mode == 3) ? 2 : ((s_cal_mode == 2) ? 1 : 0);
            s_cal_mode = 0;
            s_cal_pending = false;
            s_sub = SUB_CAL;
            s_sub_sel = back;
            s_state = UI_SUBPAGE;
        }
        return;
    }
    /* 手电筒亮度：单击 1%，同一按键 450ms 内双击累计 +10% */
    if (s_edit_power) {
        if (ev == BTN_K1_SHORT || ev == BTN_K2_SHORT) {
            int dir = (ev == BTN_K2_SHORT) ? 1 : -1;
            uint32_t now = now_ms();
            bool dbl = (s_power_click_dir == dir && s_power_click_ms != 0 &&
                        now - s_power_click_ms <= 450U);
            int next = s_edit_value + dir * (dbl ? 4 : 1);
            if (next < 0) { next = 0; show_notice("输出限制已关闭"); }
            if (next > 30) { next = 30; show_notice("最大 30W"); }
            s_edit_value = next;
            if (dbl) { s_power_click_dir = 0; s_power_click_ms = 0; }
            else { s_power_click_dir = dir; s_power_click_ms = now; }
            s_blink_on = true;
            s_blink_ms = now;
            return;
        }
        if (ev == BTN_K2_LONG) save_edit();
        else if (ev == BTN_K1_LONG) s_state = UI_SETTINGS;
        return;
    }

    if (s_edit_flash) {
        if (ev == BTN_K1_SHORT || ev == BTN_K2_SHORT) {
            int dir = (ev == BTN_K2_SHORT) ? 1 : -1;
            uint32_t now = now_ms();
            bool dbl = (s_flash_pending && s_flash_pending_dir == dir &&
                        now - s_flash_pending_ms <= 450U);
            if (dbl) {
                /* 第一次先不落值，双击直接 +10，避免先闪一下 +1 */
                s_flash_pending = false;
                s_flash_click_dir = 0;
                s_flash_click_ms = 0;
                int next = s_edit_value + dir * 10;
                if (next < 0) { next = 0; show_notice("亮度已最小"); }
                if (next > 150) { next = 150; show_notice("亮度已最大"); }
                s_edit_value = next;
                cfg->flash_bright = (uint8_t)s_edit_value;
                flashlight_set(cfg->flash_on, cfg->flash_bright, cfg->flash_sos);
            } else {
                if (s_flash_pending) {
                    /* 上一个单击已经过了等待窗口，先落 1% */
                    s_edit_value += s_flash_pending_dir;
                    if (s_edit_value < 0) s_edit_value = 0;
                    if (s_edit_value > 150) s_edit_value = 150;
                    cfg->flash_bright = (uint8_t)s_edit_value;
                    flashlight_set(cfg->flash_on, cfg->flash_bright, cfg->flash_sos);
                }
                s_flash_pending = true;
                s_flash_pending_dir = dir;
                s_flash_pending_ms = now;
            }
            s_blink_on = true;
            s_blink_ms = now;
            return;
        }
        if (ev == BTN_K2_LONG) {
            if (s_flash_pending) {
                s_edit_value += s_flash_pending_dir;
                if (s_edit_value < 0) s_edit_value = 0;
                if (s_edit_value > 150) s_edit_value = 150;
                s_flash_pending = false;
            }
            save_edit();
        } else if (ev == BTN_K1_LONG) {
            /* 取消：恢复进入编辑前的亮度，且不写 NVS */
            s_flash_pending = false;
            cfg->flash_bright = s_flash_orig;
            s_edit_value = s_flash_orig;
            flashlight_set(cfg->flash_on, cfg->flash_bright, cfg->flash_sos);
            s_state = UI_SUBPAGE;
        }
        return;
    }

    /* 设定温度：单击 1℃，同一按键 450ms 内双击累计 5℃ */
    if (!s_edit_timer) {
        if (ev == BTN_K1_SHORT || ev == BTN_K2_SHORT) {
            int dir = (ev == BTN_K2_SHORT) ? 1 : -1;
            uint32_t now = now_ms();
            bool dbl = (s_temp_click_dir == dir && s_temp_click_ms != 0 &&
                        now - s_temp_click_ms <= 450U);
            int delta = dbl ? 4 : 1;   /* 第一次已经 1℃，双击补 4，总共 5℃ */
            int next = s_edit_value + dir * delta;
            if (next < cfg->min_temp) {
                next = cfg->min_temp;
                show_notice("温度已下限");
            }
            if (next > cfg->max_temp) {
                next = cfg->max_temp;
                show_notice("温度已上限");
            }
            s_edit_value = next;
            if (dbl) {
                s_temp_click_dir = 0;
                s_temp_click_ms = 0;
            } else {
                s_temp_click_dir = dir;
                s_temp_click_ms = now;
            }
            s_blink_on = true;
            s_blink_ms = now;
            return;
        }
        if (ev == BTN_K2_LONG) {
            save_edit();
        } else if (ev == BTN_K1_LONG) {
            s_state = UI_SETTINGS;
        }
        return;
    }

    int min = 0;
    int max = 600;
    int step = 10;

    if (ev == BTN_K1_SHORT) {
        if (s_edit_value - step < min) {
            s_edit_value = min;
            s_limit_ms = now_ms() + 1500;
            show_notice(s_edit_flash ? "亮度已最小" : (s_edit_timer ? "已到最小" : "温度已下限"));
        } else {
            s_edit_value -= step;
        }
        s_blink_on = true;
        s_blink_ms = now_ms();
    } else if (ev == BTN_K2_SHORT) {
        if (s_edit_value + step > max) {
            s_edit_value = max;
            s_limit_ms = now_ms() + 1500;
            show_notice(s_edit_flash ? "亮度已最大" : (s_edit_timer ? "已到最大" : "温度已上限"));
        } else {
            s_edit_value += step;
        }
        s_blink_on = true;
        s_blink_ms = now_ms();
    } else if (ev == BTN_K2_LONG) {
        save_edit();
    } else if (ev == BTN_K1_LONG) {
        s_state = s_edit_flash ? UI_SUBPAGE : UI_SETTINGS;
    }

    /* 手电筒亮度：每次短按立即改变 PWM，并自动保存，不需要再按保存 */
    if (s_edit_flash && (ev == BTN_K1_SHORT || ev == BTN_K2_SHORT)) {
        cfg->flash_bright = (uint8_t)s_edit_value;
        flashlight_set(cfg->flash_on, cfg->flash_bright, cfg->flash_sos);
        config_save();
    }
}

static void handle_subpage(btn_event_t ev)
{
    config_t *cfg = config_get();
    app_state_t *st = app_state_get();

    if (s_sub == SUB_ABOUT) {
        if (ev == BTN_K1_SHORT) s_about_page = (s_about_page + 6) % 7;
        if (ev == BTN_K2_SHORT) s_about_page = (s_about_page + 1) % 7;
        if (s_about_page == 0) s_author_start = now_ms();
        if (ev == BTN_K1_LONG) s_state = UI_SETTINGS;
        return;
    }

    if (s_sub == SUB_FAULTS && s_fault_detail) {
        if (ev == BTN_K1_LONG) s_fault_detail = false;
        return;
    }
    if (s_sub == SUB_HELP && s_help_detail) {
        if (ev == BTN_K1_LONG) s_help_detail = false;
        return;
    }

    int fcount = fault_log_count();
    int rcount = reset_log_count();
    int count = 2;
    if (s_sub == SUB_SCREEN_OFF) count = 6;
    else if (s_sub == SUB_FAULTS) count = (fcount > 0) ? fcount + 1 : 1;
    else if (s_sub == SUB_RESET_LOG) count = (rcount > 0) ? rcount + 1 : 1;
    else if (s_sub == SUB_HELP) count = 4;
    else if (s_sub == SUB_MODE || s_sub == SUB_FLASH) count = 3;
    else if (s_sub == SUB_CAL) count = 4;
    else if (s_sub == SUB_RESTORE) count = 2;
    else if (s_sub == SUB_NETWORK) count = 3;
    if (ev == BTN_K1_SHORT) {
        s_sub_sel = (s_sub_sel + count - 1) % count;
    }
    if (ev == BTN_K2_SHORT) {
        s_sub_sel = (s_sub_sel + 1) % count;
    }

    if (ev == BTN_K1_LONG) {
        if (s_sub == SUB_SCREEN_OFF) {
            s_sub = SUB_SCREEN;
            s_sub_sel = 0;
            s_state = UI_SUBPAGE;
        } else {
            s_state = UI_SETTINGS;
        }
        return;
    }
    if (ev != BTN_K2_LONG) return;

    switch (s_sub) {
    case SUB_FLASH:
        if (s_sub_sel == 0) {
            cfg->flash_on = !cfg->flash_on;
            flashlight_set(cfg->flash_on, cfg->flash_bright, cfg->flash_sos);
            config_save();
            show_notice(cfg->flash_on ? "手电筒已开" : "手电筒已关");
        } else if (s_sub_sel == 1) {
            start_edit(cfg->flash_bright, false, true);
        } else {
            cfg->flash_sos = !cfg->flash_sos;
            flashlight_set(cfg->flash_on, cfg->flash_bright, cfg->flash_sos);
            config_save();
            show_notice(cfg->flash_sos ? "SOS 已开" : "SOS 已关");
        }
        break;
    case SUB_MODE:
        cfg->mode = s_sub_sel;
        st->mode = (ctrl_mode_t)s_sub_sel;
        config_save();
        show_saved();
        s_state = UI_SETTINGS;
        break;
    case SUB_NETWORK:
        if (st->network_paused) { show_notice("低电暂停联网"); break; }
        if (!wifi_mgr_ready()) {
            show_notice("网络正在启动");
            s_state = UI_SETTINGS;
            break;
        }
        if (s_sub_sel == 0) {
            cfg->wifi_enabled = !cfg->wifi_enabled;
            config_save();
            if (cfg->wifi_enabled) wifi_mgr_enable_sta();
            else wifi_mgr_disable_sta();
            show_notice(cfg->wifi_enabled ? "WiFi 已开启" : "WiFi 已关闭");
        } else if (s_sub_sel == 1) {
            wifi_mgr_enter_provisioning();
            s_state = UI_HOME;
        } else if (s_sub_sel == 2) {
            show_notice(st->ip[0] ? st->ip : "尚未联网");
        }
        break;
    case SUB_SCREEN:
        if (s_sub_sel == 0) {
            static const uint16_t opts[] = { 0, 15, 30, 60, 120, 300 };
            int cur = 0;
            for (int i = 0; i < 6; i++) if (opts[i] == cfg->screen_off_s) cur = i;
            open_sub(SUB_SCREEN_OFF);
            s_sub_sel = (uint8_t)cur;
        } else if (s_sub_sel == 1) {
            cfg->rotate180 = !cfg->rotate180;
            u8g2_SetDisplayRotation(&s_lcd, cfg->rotate180 ? U8G2_R2 : U8G2_R0);
            config_save();
            show_saved();
        }
        break;
    case SUB_CAL:
        if (s_sub_sel == 0) start_cal(1);
        else if (s_sub_sel == 1) start_cal(2);
        else if (s_sub_sel == 2) start_cal(3);
        else {
            cfg->temp_offset_c = 0;
            cfg->voltage_offset_mv = 0;
            cfg->current_offset_ma = 0;
            config_save();
            show_saved();
            s_state = UI_SETTINGS;
        }
        break;
    case SUB_SCREEN_OFF:
        {
            static const uint16_t opts[] = { 0, 15, 30, 60, 120, 300 };
            cfg->screen_off_s = opts[s_sub_sel];
            config_save();
            s_activity_ms = now_ms();
            show_saved();
            s_state = UI_SETTINGS;
        }
        break;
    case SUB_RESET_LOG:
        if (rcount == 0) {
            show_notice("暂无异常重启");
        } else if (s_sub_sel >= rcount) {
            reset_log_clear();
            s_sub_sel = 0;
            show_notice("已清除重启记录");
        }
        break;
    case SUB_FAULTS:
        if (fcount == 0) {
            show_notice("暂无故障记录");
        } else if (s_sub_sel < fcount) {
            s_fault_index = s_sub_sel;
            s_fault_detail = true;
            s_fault_scroll_start = now_ms();
        } else {
            fault_log_clear();
            s_sub_sel = 0;
            show_notice("已清除历史");
        }
        break;
    case SUB_HELP:
        s_help_topic = s_sub_sel;
        s_help_detail = true;
        s_help_scroll_start = now_ms();
        break;
    case SUB_RESTORE:
        if (s_sub_sel == 1) {
            st->heater_on = false;
            st->timer_active = false;
            st->duty = 0;
            heater_off();
            cloud_clear_credentials();
            config_reset_defaults(false);
            fault_log_clear();
            reset_log_clear();
            show_notice("已恢复出厂");
            vTaskDelay(pdMS_TO_TICKS(800));
            esp_restart();
        } else {
            s_state = UI_SETTINGS;
        }
        break;
    default:
        break;
    }
}

static const char *ev_name(btn_event_t ev)
{
    switch (ev) {
    case BTN_K1_SHORT: return "K1_SHORT";
    case BTN_K2_SHORT: return "K2_SHORT";
    case BTN_K1_LONG: return "K1_LONG";
    case BTN_K2_LONG: return "K2_LONG";
    case BTN_K1_LONG2: return "K1_LONG2";
    case BTN_K2_LONG2: return "K2_LONG2";
    case BTN_COMBO: return "COMBO";
    default: return "NONE";
    }
}

static uint32_t s_flash_toggle_ms;
static void critical_flashlight_toggle(void)
{
    config_t *cfg = config_get();
    bool on = !cfg->flash_on;
    uint8_t bright = on ? 60 : cfg->flash_bright;
    /* 双击只切常亮照明，不继承 SOS，避免关灯后再开直接进 SOS */
    flashlight_set(on, bright, false);
    config_save();
}

static void flashlight_toggle(bool critical)
{
    uint32_t now = now_ms();
    if (now - s_flash_toggle_ms < 1500) {
        return;                 /* 1.5 秒冷却，防止长按连发 */
    }
    s_flash_toggle_ms = now;

    config_t *cfg = config_get();
    bool on = !cfg->flash_on;
    uint8_t bright = on ? (critical ? 60 : 100) : cfg->flash_bright;
    flashlight_set(on, bright, cfg->flash_sos);
    config_save();
    toast(on ? (critical ? "微光已开 60%" : "微光已开 100%") : "微光已关");
}

static void handle_event(btn_event_t ev)
{
    app_state_t *st = app_state_get();
    config_t *cfg = config_get();

    if (ev == BTN_NONE) return;
    if (s_state == UI_POWEROFF) return;

    ESP_LOGI("按键", "%s 状态=%d 选中=%d", ev_name(ev), s_state, s_sel);

    s_settings_ms = now_ms();
    if (!s_screen_on) {
        screen_wake();
        return;
    }
    s_activity_ms = now_ms();

    if (st->battery_shutdown || s_shutdown_page) {
        return;
    }
    if (st->battery_critical) {
        if (ev == BTN_K2_SHORT) {
            uint32_t now = now_ms();
            if (s_critical_k2_ms && now - s_critical_k2_ms <= CRITICAL_K2_DOUBLE_MS) {
                critical_flashlight_toggle();
                s_critical_k2_ms = 0;
            } else {
                s_critical_k2_ms = now;
            }
        } else if (ev == BTN_K2_LONG) {
            bool on = !cfg->flash_sos;
            uint8_t bright = cfg->flash_bright ? cfg->flash_bright : 60;
            if (on) {
                cfg->flash_on = true;
                flashlight_set(true, bright, true);
            } else {
                flashlight_set(cfg->flash_on, bright, false);
            }
            config_save();
            s_critical_k2_ms = 0;
        }
        return;
    }

    bool flashlight_mode =
        (s_state == UI_SUBPAGE && s_sub == SUB_FLASH) ||
        (s_state == UI_EDIT && s_edit_flash);
    if (st->fault[0] && !flashlight_mode) {
        if (ev == BTN_K1_LONG) {
            bool power_only = (!st->ina_ok && st->temp_ok &&
                               (strcmp(st->fault, "功率传感器异常") == 0 ||
                                strcmp(st->fault, "设备异常") == 0));
            if (strcmp(st->fault, "加热异常") == 0) {
                st->heater_ignored = true;
                st->heater_interrupted = false;
                app_state_clear_fault();
                show_notice("已忽略加热异常");
                s_state = UI_HOME;
            } else if (power_only) {
                st->ina_ignored = true;
                app_state_clear_fault();
                show_notice("已忽略功率传感器警告");
                s_state = UI_HOME;
            } else if (!st->temp_ok) {
                show_notice("温度传感器异常，不能跳过");
            } else {
                app_state_clear_fault();
                s_state = UI_HOME;
            }
        } else if (ev == BTN_K2_LONG && strcmp(st->fault, "加热异常") == 0) {
            st->heater_ignored = true;
            st->heater_interrupted = false;
            app_state_clear_fault();
            show_notice("已忽略加热异常");
            s_state = UI_HOME;
        } else if (ev == BTN_K2_LONG) {
            s_sub = SUB_FLASH;
            s_sub_sel = 0;
            s_state = UI_SUBPAGE;
        }
        return;
    }

    if (s_provision) {
        if (ev == BTN_K1_LONG) {
            wifi_mgr_exit_provisioning();
            s_state = UI_HOME;
        }
        return;
    }

    if (ev == BTN_COMBO) {
        if (st->battery_low && !st->heater_on) {
            toast("电量低，仅手电可用");
            return;
        }
        if (!st->heater_on && st->charging && !cfg->allow_charge_heat) {
            toast("充电中无法加热");
            return;
        }
        st->heater_on = !st->heater_on;
        st->timer_active = st->heater_on && cfg->timer_min > 0;
        if (st->timer_active) {
            st->timer_end_ms = now_ms() + (uint32_t)cfg->timer_min * 60000U;
        }
        toast(st->heater_on ? "开始加热" : "停止加热");
        return;
    }

    switch (s_state) {
    case UI_HOME:
        if (cfg->simple_temp && (ev == BTN_K1_SHORT || ev == BTN_K2_SHORT)) {
            float target = cfg->setpoint_c + (ev == BTN_K1_SHORT ? -1.0f : 1.0f);
            if (target < cfg->min_temp) target = cfg->min_temp;
            if (target > cfg->max_temp) target = cfg->max_temp;
            if (target != cfg->setpoint_c) {
                cfg->setpoint_c = st->setpoint_c = target;
                s_temp_save_at = now_ms() + 750U; /* 连按合并写入 */
            }
            s_content_idx = 0;
            s_title_idx = 0;
            s_title_ms = s_manual_ms = s_content_ms = now_ms();
            char msg[32];
            snprintf(msg, sizeof(msg), "目标 %.1f℃", target);
            toast(msg);
            return;
        }
        if (ev == BTN_K1_SHORT) { s_content_idx = (s_content_idx + 6) % 7; s_manual_ms = now_ms(); s_content_ms = now_ms(); }
        if (ev == BTN_K2_SHORT) { s_content_idx = (s_content_idx + 1) % 7; s_manual_ms = now_ms(); s_content_ms = now_ms(); }
        if (ev == BTN_K1_LONG) { s_state = UI_SETTINGS; s_sel = 0; s_scroll = 0; }
        if (ev == BTN_K2_LONG2) {
            if (st->battery_pct <= 0) {
                flashlight_toggle(false);
            } else if (st->network_paused) {
                toast("低电暂停联网");
            } else if (!wifi_mgr_ready()) {
                toast("网络正在启动");
            } else {
                wifi_mgr_connect_or_ap();
            }
        }
        break;
    case UI_SETTINGS:
        if (ev == BTN_K1_SHORT) s_sel = (s_sel + (int)SETTINGS_COUNT - 1) % (int)SETTINGS_COUNT;
        if (ev == BTN_K2_SHORT) s_sel = (s_sel + 1) % (int)SETTINGS_COUNT;
        if (s_sel < s_scroll) s_scroll = s_sel;
        if (s_sel >= s_scroll + 3) s_scroll = s_sel - 2;
        if (s_scroll > (int)SETTINGS_COUNT - 3) s_scroll = (int)SETTINGS_COUNT - 3;
        if (ev == BTN_K1_LONG) s_state = UI_HOME;
        if (ev == BTN_K2_LONG) handle_settings_enter();
        break;
    case UI_EDIT:
        handle_edit(ev);
        break;
    case UI_SUBPAGE:
        handle_subpage(ev);
        break;
    default:
        break;
    }
}

static uint32_t content_dwell_ms(void)
{
    if (s_content_idx != 6) return 4000U;
    app_state_t *st = app_state_get();
    time_t now = time(NULL);
    /* 没联网或时间没同步，本页只停 2 秒 */
    if (!st->wifi_connected || now < 1700000000) return 2000U;
    char wt[160];
    if (!weather_get_text(wt, sizeof(wt))) return 6000U;
    char line[180];
    snprintf(line, sizeof(line), "天气：%s", wt);
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int w = (int)u8g2_GetUTF8Width(&s_lcd, line);
    if (w <= 124) return 6000U;
    /* 停 1 秒 + 完整滚出 + 尾部停留 1 秒，滚动完成前不切页 */
    return 1000U + (uint32_t)(w + 4) * 40U + 300U + 1000U;
}

static bool s_ind_active;
static uint32_t s_fault_since;
static uint32_t s_warn_since;

static void fault_indicator_update(void)
{
    app_state_t *st = app_state_get();
    bool fault = st->fault[0] != '\0';
    bool warning = !st->temp_ok || !st->ina_ok;
#if WANGZAI_HAS_BATT_TEMP
    warning = warning || !st->batt_temp_ok;
#endif
    uint32_t now = now_ms();

    /* 低电时保留屏幕和手动照明，退出自动指示并清空旧闪烁计时。 */
    if (st->network_paused || st->battery_low || st->battery_critical || st->battery_shutdown ||
        strcmp(st->fault, "电量过低") == 0) {
        fault = warning = false;
    }
    if (!config_get()->fault_flash_enabled) {
        fault = warning = false;
    }
    /* 故障要持续 300ms、警告要持续 3 秒才闪，
       避免一次采样抖动就“亮一下又灭”，让人以为设备自己乱开灯。 */
    if (fault) {
        if (s_fault_since == 0) s_fault_since = now;
    } else {
        s_fault_since = 0;
    }
    if (warning) {
        if (s_warn_since == 0) s_warn_since = now;
    } else {
        s_warn_since = 0;
    }
    bool fault_active = fault && (now - s_fault_since >= 300U);
    bool warn_active = warning && (now - s_warn_since >= 3000U);
    bool active = fault_active || warn_active;

    if (active) {
        if (!s_ind_active) {
            s_ind_active = true;
            flashlight_indicator(true);
        }
    } else if (s_ind_active) {
        s_ind_active = false;
        flashlight_indicator(false);
    }
}

static void draw_poweroff(void)
{
    uint32_t now = now_ms();
    int sec = 0;
    if (s_poweroff_until > now) sec = (int)((s_poweroff_until - now + 999U) / 1000U);
    if (sec < 0) sec = 0;
    if (sec > 3) sec = 3;

    draw_title("系统断电");
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    int tw = (int)u8g2_GetUTF8Width(&s_lcd, "即将切断电源");
    u8g2_DrawUTF8(&s_lcd, (128 - tw) / 2, 36, "即将切断电源");
    u8g2_SetFont(&s_lcd, u8g2_font_helvB24_tf);
    char buf[8];
    snprintf(buf, sizeof(buf), "%d", sec);
    int w = (int)u8g2_GetUTF8Width(&s_lcd, buf);
    u8g2_DrawUTF8(&s_lcd, (128 - w) / 2, 62, buf);
}

static void ui_loop(void *arg)
{
    (void)arg;
    uint32_t last_render = 0;
    while (1) {
        btn_event_t ev;
        while (buttons_get_event(&ev, 0)) {
            handle_event(ev);
        }

        fault_indicator_update();
        uint32_t now = now_ms();
        if (s_temp_save_at && (int32_t)(now - s_temp_save_at) >= 0) {
            s_temp_save_at = 0;
            config_save();
        }
        if (s_state == UI_POWEROFF && (int32_t)(now - s_poweroff_until) >= 0) {
            power_off();
        }

        if (s_cal_pending) {
            if (s_state != UI_EDIT || !s_cal_mode) {
                s_cal_pending = false;
            } else if (now - s_cal_pending_ms >= 350) {
                cal_apply(s_cal_pending_dir, 1);
                s_cal_pending = false;
            }
        }

        if (s_flash_pending) {
            if (s_state != UI_EDIT || !s_edit_flash) {
                s_flash_pending = false;
            } else if (now - s_flash_pending_ms >= 480U) {
                s_edit_value += s_flash_pending_dir;
                if (s_edit_value < 0) s_edit_value = 0;
                if (s_edit_value > 150) s_edit_value = 150;
                s_flash_pending = false;
                config_t *fcfg = config_get();
                fcfg->flash_bright = (uint8_t)s_edit_value;
                flashlight_set(fcfg->flash_on, fcfg->flash_bright, fcfg->flash_sos);
                s_blink_on = true;
                s_blink_ms = now;
            }
        }

        if ((s_state == UI_SETTINGS || s_state == UI_SUBPAGE || s_state == UI_EDIT) &&
            now - s_settings_ms > SETTINGS_IDLE_MS) {
            s_state = UI_HOME;
            s_cal_mode = 0;
            s_cal_pending = false;
            s_edit_timer = false;
            s_edit_flash = false;
            s_fault_detail = false;
            s_help_detail = false;
            s_content_ms = now;
            s_manual_ms = now;
            show_notice("已退出设置");
        }

        if (s_screen_on && config_get()->screen_off_s > 0 &&
            (now - s_activity_ms) > (uint32_t)config_get()->screen_off_s * 1000U &&
            s_state != UI_ALERT && !s_provision && !app_state_get()->fault[0]) {
            screen_off();
        }

        if (buttons_any_down() && !s_screen_on) {
            screen_wake();
        }

        if (now - s_title_ms > s_title_period_ms) {
            s_title_ms = now;
            if (s_state == UI_HOME) s_title_idx = (s_title_idx + 1) % 4;
        }
        if (now - s_content_ms > content_dwell_ms() && now - s_manual_ms > 10000) {
            s_content_ms = now;
            if (s_state == UI_HOME) s_content_idx = (s_content_idx + 1) % 7;
        }
        if (now - s_blink_ms > 250) {
            s_blink_ms = now;
            s_blink_on = !s_blink_on;
        }
        if (s_toast[0] && now > s_toast_ms) {
            s_toast[0] = '\0';
        }

        if (s_ready && now - last_render >= 100) {
            last_render = now;
            render();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void __attribute__((unused)) oled_official_test(i2c_master_bus_handle_t bus, uint8_t addr)
{
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_handle_t panel = NULL;

    esp_lcd_panel_io_i2c_config_t io_cfg = {
        .dev_addr = addr,
        .scl_speed_hz = BOARD_I2C_HZ,
        .control_phase_bytes = 1,
        .dc_bit_offset = 6,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .flags = {
            .dc_low_on_data = 0,
            .disable_control_phase = 0,
        },
    };
    if (esp_lcd_new_panel_io_i2c(bus, &io_cfg, &io) != ESP_OK) {
        ESP_LOGE("屏幕", "官方驱动：panel_io 创建失败");
        return;
    }

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1,
        .bits_per_pixel = 1,
    };
    esp_lcd_panel_ssd1306_config_t ssd_cfg = { .height = 64 };
    panel_cfg.vendor_config = &ssd_cfg;

    if (esp_lcd_new_panel_ssd1306(io, &panel_cfg, &panel) != ESP_OK) {
        ESP_LOGE("屏幕", "官方驱动：SSD1306 创建失败");
        esp_lcd_panel_io_del(io);
        return;
    }

    if (esp_lcd_panel_reset(panel) != ESP_OK ||
        esp_lcd_panel_init(panel) != ESP_OK) {
        ESP_LOGE("屏幕", "官方驱动：初始化失败");
        goto out;
    }
    esp_lcd_panel_invert_color(panel, false);
    esp_lcd_panel_disp_on_off(panel, true);

    uint8_t *fb = heap_caps_malloc(128 * 64 / 8, MALLOC_CAP_DMA);
    if (fb) {
        memset(fb, 0xFF, 128 * 64 / 8);
        if (esp_lcd_panel_draw_bitmap(panel, 0, 0, 128, 64, fb) != ESP_OK) {
            ESP_LOGE("屏幕", "官方驱动：整屏写入失败");
        } else {
            ESP_LOGI("屏幕", "官方驱动测试：屏幕应整屏亮 1 秒");
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        free(fb);
    }

out:
    esp_lcd_panel_del(panel);
    esp_lcd_panel_io_del(io);
}

static void __attribute__((unused)) oled_raw_probe(i2c_master_bus_handle_t bus, uint8_t addr)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = BOARD_I2C_HZ,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) {
        ESP_LOGE("屏幕", "裸测试：添加 I2C 设备失败");
        return;
    }

    /* SSD1306 最小点亮序列：关显示 → 开电荷泵 → 开显示 → 整屏强制点亮 */
    static const uint8_t c_off[]  = { 0x00, 0xAE };
    static const uint8_t c_pump[] = { 0x00, 0x8D, 0x14 };
    static const uint8_t c_dcdc[] = { 0x00, 0xAD, 0x8B };
    static const uint8_t c_cont[] = { 0x00, 0x81, 0xFF };
    static const uint8_t c_on[]   = { 0x00, 0xAF };
    static const uint8_t c_all[]  = { 0x00, 0xA5 };
    const struct { const uint8_t *p; size_t n; } seq[] = {
        { c_off, sizeof(c_off) },
        { c_pump, sizeof(c_pump) },
        { c_dcdc, sizeof(c_dcdc) },
        { c_cont, sizeof(c_cont) },
        { c_on, sizeof(c_on) },
        { c_all, sizeof(c_all) },
    };

    ESP_LOGI("屏幕", "裸命令测试：接下来屏幕应整屏亮 1 秒");
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        esp_err_t err = i2c_master_transmit(dev, seq[i].p, seq[i].n, 200);
        if (err != ESP_OK) {
            ESP_LOGE("屏幕", "裸命令 %u 失败：%s", (unsigned)i, esp_err_to_name(err));
        }
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
    i2c_master_bus_rm_device(dev);
}

void ui_init(i2c_master_bus_handle_t bus)
{
    if (!bus) {
        ESP_LOGE("屏幕", "I2C 总线不可用，跳过 OLED");
        return;
    }
    i2c_master_bus_handle_t use_bus = bus;
    uint8_t addr = OLED_ADDR;
    bool found = (i2c_master_probe(bus, addr, 50) == ESP_OK);
    if (!found && i2c_master_probe(bus, 0x3D, 50) == ESP_OK) {
        addr = 0x3D;
        found = true;
    }
    if (!found) {
#if CONFIG_IDF_TARGET_ESP32S3
        i2c_master_bus_handle_t alt =
            try_oled_bus(I2C_NUM_1, PIN_OLED_ALT_SDA, PIN_OLED_ALT_SCL, &addr);
        if (alt) {
            use_bus = alt;
            found = true;
        }
#endif
    }
    if (!found) {
        ESP_LOGE("屏幕", "未发现 OLED（0x3C/0x3D），检查 SDA/SCL/VCC/GND");
        return;
    }


    esp_err_t err = u8g2_esp_idf_i2c_init(&s_lcd, use_bus, addr, U8G2_R0, BOARD_I2C_HZ);
    if (err != ESP_OK) {
        ESP_LOGE("屏幕", "OLED 初始化失败：%s", esp_err_to_name(err));
        return;
    }
    s_ready = true;
    ESP_LOGI("屏幕", "OLED 0x%02X 初始化完成，I2C %lu Hz", addr, (unsigned long)BOARD_I2C_HZ);

    u8g2_SetContrast(&s_lcd, config_get()->contrast);

    ui_set_rotation(config_get()->rotate180);
}

/* 短句居中，长句在分配的时段内从首字平移到末字，两端略停。 */
static void boot_text(const char *text, int baseline, uint32_t elapsed, uint32_t duration)
{
    int width = (int)u8g2_GetUTF8Width(&s_lcd, text);
    int x = (128 - width) / 2;
    if (width > 128) {
        uint32_t hold = duration / 7;
        uint32_t span = duration - 2 * hold;
        uint32_t travel = elapsed > hold ? elapsed - hold : 0;
        if (travel > span) travel = span;
        x = -(int)((width - 128) * travel / span);
    }
    u8g2_DrawUTF8(&s_lcd, x, baseline, text);
}

bool ui_boot_frame(uint32_t elapsed)
{
    if (!s_ready) return false;
    const config_t *cfg = config_get();
    const app_state_t *st = app_state_get();
    const char *status = elapsed < 550 ? "正在初始化传感器" :
                         elapsed < 1100 ? "正在检查电池" :
                         elapsed < 1550 ? "正在检查温度" :
                         st->sensors_ready_ms && heater_is_ready() ? "准备就绪" : "请检查传感器";
    u8g2_ClearBuffer(&s_lcd);
    u8g2_SetFont(&s_lcd, u8g2_font_wqy15_t_gb2312b);
    boot_text(cfg->screen_title[0] ? cfg->screen_title : "旺仔暖手罐 Pro", 15, elapsed, UI_BOOT_MS);
    u8g2_SetFont(&s_lcd, u8g2_font_wqy12_t_gb2312b);
    boot_text(status, 31, elapsed, UI_BOOT_MS);
    u8g2_DrawFrame(&s_lcd, 6, 37, 116, 7);
    uint32_t fill = elapsed >= 1750 ? 112 : 112 * elapsed / 1750;
    if (fill) u8g2_DrawBox(&s_lcd, 8, 39, fill, 3);
    bool two = cfg->boot_line1[0] && cfg->boot_line2[0];
    uint32_t slot = two ? UI_BOOT_MS / 2 : UI_BOOT_MS;
    const char *text = (!cfg->boot_line1[0] || (two && elapsed >= slot)) ? cfg->boot_line2 : cfg->boot_line1;
    boot_text(text, 61, elapsed % slot, slot);
    u8g2_SendBuffer(&s_lcd);
    return true;
}

void ui_task_start(void)
{
    s_title_ms = s_content_ms = s_scroll_start = s_activity_ms = s_blink_ms = now_ms();
    /* 屏幕坏掉也要保留按键状态机，否则整机无法操作 */
    if (!s_ready) ESP_LOGW("屏幕", "OLED 未就绪，仅运行按键逻辑");
    xTaskCreate(ui_loop, "ui", 5120, NULL, 4, NULL);
}

void ui_set_rotation(bool rotate)
{
    if (s_ready) {
        u8g2_SetDisplayRotation(&s_lcd, rotate ? U8G2_R2 : U8G2_R0);
    }
}

void ui_set_contrast(uint8_t contrast)
{
    if (s_ready) u8g2_SetContrast(&s_lcd, contrast);
}

void ui_notice(const char *text)
{
    show_notice(text);
}

void ui_toast(const char *text)
{
    toast(text);
}

void ui_show_message(const char *title, const char *line)
{
    strlcpy(s_msg_title, title, sizeof(s_msg_title));
    strlcpy(s_msg_line, line ? line : "", sizeof(s_msg_line));
    s_msg_until = now_ms() + 3000;
    s_msg_start = now_ms();
    s_activity_ms = now_ms();
    if (!s_screen_on) screen_wake();
}

void ui_show_shutdown(void)
{
    s_shutdown_overtemp = false;
    s_shutdown_page = true;
    s_activity_ms = now_ms();
    if (!s_screen_on) screen_wake();
}

void ui_show_overtemp_shutdown(void)
{
    s_shutdown_overtemp = true;
    s_shutdown_page = true;
    s_activity_ms = now_ms();
    if (!s_screen_on) screen_wake();
}

void ui_show_provision(bool on)
{
    s_provision = on;
    if (on) {
        s_provision_until = now_ms() + 30000;
        s_prov_scroll_start = now_ms();
        s_state = UI_HOME;
    }
}

void ui_wake(void)
{
    if (!s_screen_on) screen_wake();
    s_activity_ms = now_ms();
}











































































