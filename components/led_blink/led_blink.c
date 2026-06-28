/*
 * led_blink.c — implementation of the led_blink reusable component.
 *
 * Each LED gets its own FreeRTOS task that loops through ON-delay / OFF-delay
 * phases using vTaskDelay (no busy-waiting). An _Atomic bool flag lets any
 * task disable or re-enable blinking without a mutex: the writer (button task)
 * and reader (blink task) are both normal task contexts, so C11 stdatomic is
 * sufficient — no need for ISR-safe primitives.
 *
 * When disabled, the task forces the GPIO low and polls every 50 ms so it can
 * react to re-enable within one poll tick, without the overhead of a semaphore.
 */

#include "led_blink.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "led_blink";

/* Internal context — hidden from callers behind the opaque handle typedef. */
struct led_blink_ctx_t {
    led_blink_config_t cfg;
    _Atomic int        enabled; /* 1 = blink, 0 = off; int avoids atomic_fetch_xor _Bool limitation */
};

/* -----------------------------------------------------------------------
 * Blink task — runs forever inside FreeRTOS.
 *
 * Stack 2048 B: GPIO set + vTaskDelay only; no deep call chains.
 * Priority 5 (set by led_blink_start): lower than the button task (6) so
 * a button press preempts a sleeping blink task promptly.
 * --------------------------------------------------------------------- */
static void blink_task(void *arg)
{
    struct led_blink_ctx_t *ctx = (struct led_blink_ctx_t *)arg;
    const int gpio = ctx->cfg.gpio;

    ESP_LOGI(TAG, "GPIO%d: task started (on=%" PRIu32 " ms, off=%" PRIu32 " ms)",
             gpio, ctx->cfg.on_ms, ctx->cfg.off_ms);

    for (;;) {
        if (atomic_load(&ctx->enabled)) {
            /* ON phase */
            ESP_ERROR_CHECK(gpio_set_level(gpio, 1));
            vTaskDelay(pdMS_TO_TICKS(ctx->cfg.on_ms));

            /* Re-read flag: a toggle mid-ON-phase takes effect here rather
               than waiting a full additional off_ms before responding. */
            if (atomic_load(&ctx->enabled)) {
                /* OFF phase */
                ESP_ERROR_CHECK(gpio_set_level(gpio, 0));
                vTaskDelay(pdMS_TO_TICKS(ctx->cfg.off_ms));
            }
        } else {
            /* Disabled: LED stays off; poll every 50 ms for re-enable. */
            ESP_ERROR_CHECK(gpio_set_level(gpio, 0));
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
}

/* -----------------------------------------------------------------------
 * Public API
 * --------------------------------------------------------------------- */

led_blink_handle_t led_blink_start(const led_blink_config_t *cfg)
{
    if (cfg == NULL) {
        ESP_LOGE(TAG, "led_blink_start: cfg is NULL");
        return NULL;
    }

    struct led_blink_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        ESP_LOGE(TAG, "led_blink_start: out of heap (GPIO%d)", cfg->gpio);
        return NULL;
    }

    ctx->cfg = *cfg;                  /* deep copy — no pointers inside */
    atomic_init(&ctx->enabled, 1); /* starts enabled */

    /* Configure GPIO as push-pull output using the struct API (not ad-hoc
       gpio_pad_select / gpio_set_direction calls). */
    const gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << cfg->gpio),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io_conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config failed for GPIO%d: %s",
                 cfg->gpio, esp_err_to_name(err));
        free(ctx);
        return NULL;
    }
    ESP_LOGI(TAG, "GPIO%d configured as output", cfg->gpio);

    /* Use the GPIO number in the task name to make it identifiable in
       runtime task-list dumps (e.g. vTaskList()). */
    char name[16];
    snprintf(name, sizeof(name), "blink_%d", cfg->gpio);

    BaseType_t rc = xTaskCreate(
        blink_task,
        name,
        2048,   /* stack bytes: simple GPIO + delay, no deep call stack */
        ctx,
        5,      /* priority: below button task (6), above idle */
        NULL    /* no handle stored; task runs for the lifetime of the firmware */
    );
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "xTaskCreate failed for GPIO%d", cfg->gpio);
        free(ctx);
        return NULL;
    }

    return (led_blink_handle_t)ctx;
}

void led_blink_toggle(led_blink_handle_t handle)
{
    struct led_blink_ctx_t *ctx = (struct led_blink_ctx_t *)handle;
    /* XOR with true inverts the bool atomically:
         false ^ true = true  (disabled → enabled)
         true  ^ true = false (enabled → disabled)          */
    int was = atomic_fetch_xor(&ctx->enabled, 1);
    ESP_LOGI(TAG, "GPIO%d: %s", ctx->cfg.gpio, was ? "disabled" : "enabled");
}

void led_blink_set_enabled(led_blink_handle_t handle, bool enabled)
{
    struct led_blink_ctx_t *ctx = (struct led_blink_ctx_t *)handle;
    atomic_store(&ctx->enabled, enabled ? 1 : 0);
}
