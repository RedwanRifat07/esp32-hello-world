/*
 * led_blink.h — public API for the led_blink reusable component.
 *
 * Thread-safety:
 *   led_blink_start()      — call from one task only (typically app_main).
 *   led_blink_toggle()     — safe to call from any normal task context.
 *   led_blink_set_enabled()— safe to call from any normal task context.
 *   Neither toggle nor set_enabled may be called from an ISR.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque handle returned by led_blink_start(). */
typedef struct led_blink_ctx_t *led_blink_handle_t;

/** Configuration for a single blinking LED. Copied on led_blink_start(). */
typedef struct {
    int      gpio;    /**< Output GPIO the LED is wired to (via resistor). */
    uint32_t on_ms;   /**< Time the LED stays ON, in milliseconds.         */
    uint32_t off_ms;  /**< Time the LED stays OFF, in milliseconds.        */
} led_blink_config_t;

/**
 * Configure the GPIO, allocate an internal context, and spawn the blink task.
 * The LED starts enabled (blinking immediately).
 *
 * @return  Valid handle on success, NULL on any failure.
 */
led_blink_handle_t led_blink_start(const led_blink_config_t *cfg);

/**
 * Atomically toggle the LED between enabled (blinking) and disabled (off).
 * Safe to call from any task context.
 */
void led_blink_toggle(led_blink_handle_t handle);

/**
 * Explicitly set the LED enabled state.
 * @param enabled  true = blink normally; false = force LED off.
 */
void led_blink_set_enabled(led_blink_handle_t handle, bool enabled);

#ifdef __cplusplus
}
#endif
