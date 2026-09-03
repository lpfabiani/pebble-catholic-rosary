#pragma once
#include <pebble.h>

void menu_window_create(void);
void menu_window_destroy(void);
Window *menu_window_get(void);

/**
 * Rebuild the rows of every currently-loaded menu window that shows chrome-sourced text
 * (main menu, plus the Settings top-level and category windows) in place. No-ops per
 * window when that window isn't loaded.
 *
 * Required because SimpleMenuItem stores .title/.subtitle as `const char *` — the
 * pointers returned by lang_ui()/lang_chrome_*() are captured when a menu is built, so a
 * menu built before the chrome-strings blob arrived keeps rendering the compiled-in
 * English literals no matter how often it's marked dirty. main.c calls this when a
 * ChromeResponse lands.
 */
void menu_window_refresh(void);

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
