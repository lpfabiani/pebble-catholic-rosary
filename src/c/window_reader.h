#pragma once
#include <pebble.h>
#include "rosary_data.h"

void reader_window_create(void);
void reader_window_destroy(void);
Window *reader_window_get(void);

// Prepare reader from Tracker or Prayer Drawer (fixed sequence prayer).
// from_tracker: true = show rosary progress bars; reads g_state for current prayer.
// prayer_type: used only when from_tracker=false.
void reader_window_prepare(bool from_tracker, PrayerType prayer_type);

// Prepare reader for an extra_prayer (from Prayer Drawer only).
// extra_index: 0-based index into lang_extra_prayer_* functions.
void reader_window_prepare_extra(int extra_index);
