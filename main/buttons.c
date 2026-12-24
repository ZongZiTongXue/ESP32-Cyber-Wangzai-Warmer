#include "buttons.h"

#include "board.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LONG1_MS 1000
#define LONG2_MS 2000
#define COMBO_MS 1000
#define DEBOUNCE_MS 20

typedef struct {
    bool stable;
    bool raw;
    uint32_t raw_since;
    uint32_t press_ms;
    bool wait_release;
    bool long1_sent;
    bool long2_sent;
    bool combo_consumed;
} key_state_t;

static key_state_t s_k1, s_k2;
static QueueHandle_t s_queue;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void send(btn_event_t ev)
{
    if (s_queue) {
        xQueueSend(s_queue, &ev, 0);
    }
}

static void buttons_task(void *arg)
{
    (void)arg;
    while (1) {
        uint32_t now = now_ms();
        bool r1 = gpio_get_level(PIN_KEY1) == 0;
        bool r2 = gpio_get_level(PIN_KEY2) == 0;

        key_state_t *keys[2] = { &s_k1, &s_k2 };
        bool raws[2] = { r1, r2 };
        const btn_event_t short_ev[2] = { BTN_K1_SHORT, BTN_K2_SHORT };

        for (int i = 0; i < 2; i++) {
            key_state_t *k = keys[i];
            if (k->wait_release) {
                if (raws[i]) k->raw_since = now;
                else if (now - k->raw_since >= DEBOUNCE_MS) k->wait_release = false;
                continue;
            }
            if (raws[i] != k->raw) {
                k->raw = raws[i];
                k->raw_since = now;
            } else if (k->raw != k->stable && (now - k->raw_since) >= DEBOUNCE_MS) {
                k->stable = k->raw;
                if (k->stable) {
                    k->press_ms = now;
                    k->long1_sent = false;
                    k->long2_sent = false;
                    k->combo_consumed = false;
                } else {
                    uint32_t held = now - k->press_ms;
                    if (!k->combo_consumed && !k->long1_sent && held < LONG1_MS) {
                        send(short_ev[i]);
                    }
                }
            }
        }

        bool both = s_k1.stable && s_k2.stable;
        if (both) {
            uint32_t held1 = now - s_k1.press_ms;
            uint32_t held2 = now - s_k2.press_ms;
            if (!s_k1.combo_consumed && !s_k2.combo_consumed &&
                held1 >= COMBO_MS && held2 >= COMBO_MS) {
                s_k1.combo_consumed = true;
                s_k2.combo_consumed = true;
                send(BTN_COMBO);
            }
        } else {
            if (s_k1.stable && !s_k1.combo_consumed) {
                uint32_t held = now - s_k1.press_ms;
                if (!s_k1.long1_sent && held >= LONG1_MS) {
                    s_k1.long1_sent = true;
                    send(BTN_K1_LONG);
                }
                if (!s_k1.long2_sent && held >= LONG2_MS) {
                    s_k1.long2_sent = true;
                    send(BTN_K1_LONG2);
                }
            }
            if (s_k2.stable && !s_k2.combo_consumed) {
                uint32_t held = now - s_k2.press_ms;
                if (!s_k2.long1_sent && held >= LONG1_MS) {
                    s_k2.long1_sent = true;
                    send(BTN_K2_LONG);
                }
                if (!s_k2.long2_sent && held >= LONG2_MS) {
                    s_k2.long2_sent = true;
                    send(BTN_K2_LONG2);
                }
            }

        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void buttons_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << PIN_KEY1) | (1ULL << PIN_KEY2) | (1ULL << PIN_BOOT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);

    /* 开机按住以取消自启或进入配网，释放时不触发调温/组合键。 */
    s_k1.wait_release = gpio_get_level(PIN_KEY1) == 0;
    s_k2.wait_release = gpio_get_level(PIN_KEY2) == 0;
    s_queue = xQueueCreate(16, sizeof(btn_event_t));
    xTaskCreate(buttons_task, "buttons", 3072, NULL, 8, NULL);
}

bool buttons_get_event(btn_event_t *ev, uint32_t timeout_ms)
{
    return xQueueReceive(s_queue, ev, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

bool buttons_any_down(void)
{
    return s_k1.stable || s_k2.stable;
}



