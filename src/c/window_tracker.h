#pragma once
#include <pebble.h>

void tracker_window_create(void);
void tracker_window_destroy(void);
Window *tracker_window_get(void);

// Refresh display after state changes from outside (e.g. after resume)
void tracker_window_refresh(void);

/**
 * Play the normal small-bead vibration at the current g_settings.vibration_level.
 * Used by the Settings menu as a preview when the user cycles the Vibration setting
 * (silent at VIB_OFF, matching what praying will feel like).
 */
void tracker_vibrate_bead_preview(void);

// Advance seq_index by exactly one prayer (respects fatima_included; independent of
// rosary_mode, so every prayer gets its own Reader screen in both modes)
void tracker_advance(void);
