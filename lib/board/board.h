#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stdint.h>

/* Initialise the format button and status LED GPIO pins. */
void board_initialise(void);
/* True when the format button is held during startup. */
bool board_format_mode_active(void);
/* Detect one debounced format button press. */
bool board_format_button_pressed(uint32_t now_ms);
/* Return the monotonic system time in milliseconds. */
uint32_t board_now_ms(void);
/* Set the status LED directly. */
void board_led_set(bool on);
/* Blink the status LED to indicate successful formatting. */
void board_success_blink(void);
/* Drive the LED flash pattern while an error is active. */
void board_error_led_update(bool error_active, uint32_t now_ms);
/* Suspend execution for the requested duration. */
void board_sleep_ms(uint32_t milliseconds);

#endif
