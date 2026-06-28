/*
 * main.c — esp32-hello-world
 *
 * app_main is a thin orchestrator: it initialises peripherals, starts tasks,
 * then returns. All ongoing work happens inside the spawned FreeRTOS tasks.
 */

#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "led_blink.h"

static const char *TAG = "main";

/* Shared between app_main (creator) and the ISR (writer). Declared static so
   the ISR can reference it without a global visible to other translation units. */
static QueueHandle_t s_btn_queue;

/* -----------------------------------------------------------------------
 * Button ISR — executes in interrupt context; must live in IRAM.
 *
 * Posts the GPIO number to the queue so the handler task can run debounce
 * logic in normal task context. portYIELD_FROM_ISR ensures the scheduler
 * switches to the button_task immediately if it has higher priority than
 * whatever task was interrupted.
 * --------------------------------------------------------------------- */
static void IRAM_ATTR button_isr_handler(void *arg)
{
    uint32_t gpio_num = (uint32_t)(uintptr_t)arg;
    BaseType_t higher_prio_woken = pdFALSE;
    xQueueSendFromISR(s_btn_queue, &gpio_num, &higher_prio_woken);
    portYIELD_FROM_ISR(higher_prio_woken);
}

/* -----------------------------------------------------------------------
 * Button task — blocks indefinitely waiting for ISR events, then debounces
 * and toggles the onboard LED's enable state on valid presses.
 *
 * Stack 2048 B: no deep call chains; only queue receive + led_blink_toggle.
 * Priority 6: one notch above blink tasks (5) so debounce runs promptly.
 * --------------------------------------------------------------------- */
static void button_task(void *arg)
{
    led_blink_handle_t onboard = (led_blink_handle_t)arg;
    uint32_t io_num;
    TickType_t last_accepted = 0;
    const TickType_t debounce = pdMS_TO_TICKS(CONFIG_BUTTON_DEBOUNCE_MS);

    for (;;) {
        /* Block until the ISR posts an event — zero CPU usage while idle. */
        if (xQueueReceive(s_btn_queue, &io_num, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        TickType_t now = xTaskGetTickCount();
        if ((now - last_accepted) < debounce) {
            /* Within the debounce window — discard the bounce. */
            continue;
        }
        last_accepted = now;

        ESP_LOGI(TAG, "button GPIO%" PRIu32 ": toggling onboard LED", io_num);
        led_blink_toggle(onboard);
    }
}

/* -----------------------------------------------------------------------
 * app_main — IDF startup task entry point.
 * Returns after spawning all tasks; the FreeRTOS scheduler keeps running.
 * --------------------------------------------------------------------- */
void app_main(void)
{
    ESP_LOGI(TAG, "esp32-hello-world starting (IDF %s)", IDF_VER);

    /* --- Onboard LED (save handle; button task needs it) --- */
    const led_blink_config_t onboard_cfg = {
        .gpio   = CONFIG_BLINK_ONBOARD_GPIO,
        .on_ms  = CONFIG_BLINK_ONBOARD_ON_MS,
        .off_ms = CONFIG_BLINK_ONBOARD_OFF_MS,
    };
    led_blink_handle_t onboard_handle = led_blink_start(&onboard_cfg);
    if (onboard_handle == NULL) {
        ESP_LOGE(TAG, "failed to start onboard LED (GPIO%d)", CONFIG_BLINK_ONBOARD_GPIO);
        return;
    }

    /* --- External LED 1 --- */
    const led_blink_config_t ext1_cfg = {
        .gpio   = CONFIG_BLINK_EXT1_GPIO,
        .on_ms  = CONFIG_BLINK_EXT1_ON_MS,
        .off_ms = CONFIG_BLINK_EXT1_OFF_MS,
    };
    if (led_blink_start(&ext1_cfg) == NULL) {
        ESP_LOGE(TAG, "failed to start ext LED 1 (GPIO%d)", CONFIG_BLINK_EXT1_GPIO);
        return;
    }

    /* --- External LED 2 --- */
    const led_blink_config_t ext2_cfg = {
        .gpio   = CONFIG_BLINK_EXT2_GPIO,
        .on_ms  = CONFIG_BLINK_EXT2_ON_MS,
        .off_ms = CONFIG_BLINK_EXT2_OFF_MS,
    };
    if (led_blink_start(&ext2_cfg) == NULL) {
        ESP_LOGE(TAG, "failed to start ext LED 2 (GPIO%d)", CONFIG_BLINK_EXT2_GPIO);
        return;
    }

    /* --- Button setup --- */

    /* Depth 4: absorbs rapid-fire bounces before the task drains the queue. */
    s_btn_queue = xQueueCreate(4, sizeof(uint32_t));
    if (s_btn_queue == NULL) {
        ESP_LOGE(TAG, "failed to create button queue");
        return;
    }

    /* Install shared ISR service once before registering per-pin handlers. */
    ESP_ERROR_CHECK(gpio_install_isr_service(0 /* ESP_INTR_FLAG_DEFAULT */));

    /* Input, internal pull-up, interrupt on falling edge (button-to-GND). */
    const gpio_config_t btn_cfg = {
        .pin_bit_mask = (1ULL << CONFIG_BUTTON_GPIO),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&btn_cfg));

    /* Register per-pin handler; pass GPIO number as arg for the ISR log. */
    ESP_ERROR_CHECK(gpio_isr_handler_add(
        CONFIG_BUTTON_GPIO,
        button_isr_handler,
        (void *)(uintptr_t)CONFIG_BUTTON_GPIO
    ));
    ESP_LOGI(TAG, "button GPIO%d configured (debounce %d ms)",
             CONFIG_BUTTON_GPIO, CONFIG_BUTTON_DEBOUNCE_MS);

    BaseType_t rc = xTaskCreate(
        button_task,
        "button_task",
        2048,           /* stack: simple queue + toggle, no deep calls */
        onboard_handle,
        6,              /* priority: above blink tasks (5) for prompt debounce */
        NULL
    );
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "failed to create button_task");
        return;
    }

    ESP_LOGI(TAG, "all tasks running — app_main returning");
}
