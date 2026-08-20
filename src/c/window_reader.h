#pragma once
#include <pebble.h>
#include "rosary_data.h"

void reader_window_create(void);
void reader_window_destroy(void);
Window *reader_window_get(void);

/**
 * Prepare reader from Tracker or Prayer Drawer (fixed sequence prayer).
 * from_tracker: true = show rosary progress bars; reads g_state for current prayer.
 * prayer_type: used only when from_tracker=false.
 */
void reader_window_prepare(bool from_tracker, PrayerType prayer_type);

/**
 * Prepare reader for an extra_prayer (from Prayer Drawer only).
 * extra_index: 0-based index into lang_extra_prayer_* functions.
 */
void reader_window_prepare_extra(int extra_index);

/**
 * Prepare reader to display the daily readings.
 * Shows the readings title as the header with no bead ring.
 * If the text is not yet in lang_pack it is fetched from the phone.
 */
void reader_window_prepare_readings(void);

/**
 * Called by main.c when MESSAGE_KEY_PrayerResponse arrives.
 * If the reader is visible and in the LOADING state, cancels the animation
 * timer, builds the scroll+text layers, and transitions to READY state.
 */
void reader_window_prayer_received(void);

/**
 * Called by main.c when MESSAGE_KEY_PrayerError arrives.
 * If the reader is in LOADING state and retry count < MAX_RETRIES,
 * schedules a retry.  Otherwise shows the error state.
 * @param error_code Error code (PRAYER_ERR_* values from main.c).
 */
void reader_window_prayer_failed(int error_code);
