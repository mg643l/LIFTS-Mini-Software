#include "board/board.h"

#include "hardware/gpio.h"
#include "pico/stdlib.h"

/* Format button and LED configuration. */
#define FORMAT_BUTTON_PIN 24
#define FORMAT_LED_PIN 6
#define BUTTON_DEBOUNCE_MS 25
#define ERROR_LED_HALF_PERIOD_MS 500
#define SUCCESS_LED_BLINK_HALF_PERIOD_MS 100
#define FORMAT_SUCCESS_BLINK_COUNT 5

/* Debounced format button and LED state. */
static bool button_raw_high;
static bool button_stable_high;
static uint32_t button_raw_changed_ms;
static bool error_led_on;
static uint32_t error_led_changed_ms;

void board_initialise(void) {
    /* Configure and settle the format button before reading its state. */
    gpio_init(FORMAT_BUTTON_PIN);
    gpio_set_dir(FORMAT_BUTTON_PIN, GPIO_IN);
    gpio_pull_up(FORMAT_BUTTON_PIN);
    sleep_ms(BUTTON_DEBOUNCE_MS);
    button_raw_high = gpio_get(FORMAT_BUTTON_PIN);
    button_stable_high = button_raw_high;
    button_raw_changed_ms = board_now_ms();

    gpio_init(FORMAT_LED_PIN);
    gpio_put(FORMAT_LED_PIN, 0);
    gpio_set_dir(FORMAT_LED_PIN, GPIO_OUT);
}

bool board_format_mode_active(void) {
    return !gpio_get(FORMAT_BUTTON_PIN);
}

bool board_format_button_pressed(uint32_t now_ms) {
    /* Restart the debounce timer whenever the raw input changes. */
    bool raw_high = gpio_get(FORMAT_BUTTON_PIN);
    if (raw_high != button_raw_high) {
        button_raw_high = raw_high;
        button_raw_changed_ms = now_ms;
    }

    if (raw_high != button_stable_high &&
        (uint32_t)(now_ms - button_raw_changed_ms) >= BUTTON_DEBOUNCE_MS) {
        button_stable_high = raw_high;
        return !button_stable_high;
    }
    return false;
}

uint32_t board_now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

void board_led_set(bool on) {
    gpio_put(FORMAT_LED_PIN, on);
}

void board_success_blink(void) {
    /* Alternate the LED a fixed number of times after a successful format. */
    for (int i = 0; i < FORMAT_SUCCESS_BLINK_COUNT; ++i) {
        board_led_set(true);
        board_sleep_ms(SUCCESS_LED_BLINK_HALF_PERIOD_MS);
        board_led_set(false);
        board_sleep_ms(SUCCESS_LED_BLINK_HALF_PERIOD_MS);
    }
}

void board_error_led_update(bool error_active, uint32_t now_ms) {
    if (!error_active) {
        return;
    }

    if ((uint32_t)(now_ms - error_led_changed_ms) >=
        ERROR_LED_HALF_PERIOD_MS) {
        error_led_on = !error_led_on;
        error_led_changed_ms = now_ms;
        board_led_set(error_led_on);
    }
}

void board_sleep_ms(uint32_t milliseconds) {
    sleep_ms(milliseconds);
}
