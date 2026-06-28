# esp32-hello-world

ESP-IDF v5.x firmware for the **ESP32 DevKitC (WROOM-32)** that blinks three LEDs at independent rates and toggles the onboard LED with a debounced push button.

## Features

- Three independently-timed LEDs, each with its own FreeRTOS task
- Debounced push button via GPIO ISR → FreeRTOS queue (no polling)
- All pin numbers and timing intervals configurable through `menuconfig` — no source edits needed
- Reusable `led_blink` component with an atomic enable flag

---

## Default pin / timing assignments

| Signal         | GPIO | ON time  | OFF time |
|----------------|------|----------|----------|
| Onboard LED    | 2    | 500 ms   | 500 ms   |
| External LED 1 | 4    | 200 ms   | 800 ms   |
| External LED 2 | 5    | 1000 ms  | 1000 ms  |
| Push Button    | 0    | —        | —        |

All values can be changed via `idf.py menuconfig` → **Hello-World Blink Configuration**.

---

## Wiring

### Onboard LED
GPIO2 is connected directly to the onboard blue LED on the ESP32 DevKitC WROOM-32.
No external wiring needed.

### External LEDs

Connect each LED through a **330 Ω current-limiting resistor** to GND:

```
ESP32 GPIO4 ──[330Ω]── LED(+) → LED(-) ── GND    (External LED 1)
ESP32 GPIO5 ──[330Ω]── LED(+) → LED(-) ── GND    (External LED 2)
```

A 330 Ω resistor gives ~4 mA at 3.3 V with a standard red/green LED (Vf ≈ 2 V),
well within the 12 mA per-pin drive limit of the ESP32.

### Push button

GPIO0 is the BOOT button on the ESP32 DevKitC. It is already wired to a pull-up
resistor and a button that shorts to GND — no additional wiring required.

> **Warning:** GPIO0 held LOW at reset puts the ESP32 into download (flashing) mode.
> Press the button only *after* the firmware has started running.

To use an **external button** on a different GPIO: wire one terminal to your chosen
GPIO and the other to GND, then change `BUTTON_GPIO` in menuconfig.

---

## Build & flash workflow

### 1. Activate the IDF environment

```bash
. $HOME/esp/esp-idf/export.sh   # adjust path to your IDF installation
```

### 2. Set the target (once per build directory)

```bash
idf.py set-target esp32
```

For other board variants:

| Board             | Target      | Notes                                    |
|-------------------|-------------|------------------------------------------|
| ESP32 DevKitC     | `esp32`     | Plain GPIO LED on GPIO2 (default)        |
| ESP32-S3-DevKitC  | `esp32s3`   | RGB LED on GPIO48 — needs `led_strip`    |
| ESP32-C3-DevKitC  | `esp32c3`   | RGB LED on GPIO8 — needs `led_strip`     |

> If switching to an S3 or C3, the onboard LED requires the `espressif/led_strip`
> managed component instead of plain GPIO. See Espressif's `blink` example for guidance.

### 3. (Optional) Adjust pin and timing settings

```bash
idf.py menuconfig
# Navigate to: Hello-World Blink Configuration
```

### 4. Build

```bash
idf.py build
```

### 5. Flash and monitor

```bash
# Replace /dev/ttyUSB0 with your port (macOS: /dev/cu.usbserial-XXXX, Windows: COM3)
idf.py -p /dev/ttyUSB0 flash monitor
```

Press **Ctrl+]** to exit the monitor.

---

## Project structure

```
esp32-hello-world/
├── CMakeLists.txt               Top-level build entry point
├── sdkconfig.defaults           Pre-seeds target (esp32) and tick rate (1000 Hz)
├── main/
│   ├── CMakeLists.txt           Registers main.c; depends on led_blink component
│   ├── Kconfig.projbuild        All configurable pins and timing intervals
│   └── main.c                   app_main: GPIO ISR, task creation, then returns
└── components/
    └── led_blink/               Reusable single-LED blink component
        ├── CMakeLists.txt
        ├── include/led_blink.h  Public API (opaque handle + 3 functions)
        └── led_blink.c          gpio_config, blink task, _Atomic bool enable flag
```

---

## How the button debounce works

1. GPIO0 is configured with `GPIO_INTR_NEGEDGE` — fires when the pin goes LOW (button pressed).
2. The ISR runs from IRAM, posts the GPIO number to a FreeRTOS queue, and yields via `portYIELD_FROM_ISR` so the button task can preempt immediately.
3. `button_task` blocks on `xQueueReceive(portMAX_DELAY)` — zero CPU usage while idle.
4. On receiving an event the task compares the current tick count against the last accepted press time. Events within `BUTTON_DEBOUNCE_MS` (default 50 ms) are discarded.
5. On a valid press, `led_blink_toggle()` atomically inverts the onboard LED's `_Atomic bool enabled` flag using `atomic_fetch_xor`.
6. The blink task reads the flag with `atomic_load` at the start of each ON/OFF cycle.

## Adding more LEDs

Call `led_blink_start()` with a new `led_blink_config_t` from `app_main` and add the
corresponding Kconfig symbols to `main/Kconfig.projbuild`. No other code needs to change.
