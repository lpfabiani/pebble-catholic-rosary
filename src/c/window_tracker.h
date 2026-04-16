#pragma once
#include <pebble.h>

void tracker_window_create(void);
void tracker_window_destroy(void);
Window *tracker_window_get(void);

// Refresh display after state changes from outside (e.g. after resume)
void tracker_window_refresh(void);

// Advance seq_index by one (respects fatima_included setting)
void tracker_advance(void);
