#pragma once
#include <pebble.h>

void menu_window_create(void);
void menu_window_destroy(void);
Window *menu_window_get(void);

// Called from main.c when AppMessage delivers readings from the phone.
void menu_window_readings_received(const char *title, const char *text);

#if !defined(PBL_PLATFORM_APLITE)
/**
 * Called by main.c when a Daily Readings index reply (ReadingsDay + ReadingsAvail)
 * arrives from the phone.  Updates the readings menu header and reading rows.
 * @param day_title Day/saint title string.
 * @param avail     Availability bitmask ((1 << section id) per available reading).
 */
void menu_window_readings_index_received(const char *day_title, int32_t avail);
#endif
