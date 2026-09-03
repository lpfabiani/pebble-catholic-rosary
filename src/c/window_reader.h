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
 * Prepare reader to display the first-run Traditional/Complete mode explainer.
 * Static text, no bead ring, no network — shown once, the first time the Rosary
 * sub-menu is opened (see PERSIST_KEY_SEEN_MODE_EXPLAINER in window_menu.c).
 */
void reader_window_prepare_explainer(void);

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

/**
 * Called by main.c when the watch's own AppMessage send of a ReadingsRequest (or, in
 * TESTING builds, a PingRequest) fails (app_message_outbox_failed) — distinct from
 * reader_window_prayer_failed(), which handles a PrayerError *response* from the phone.
 * This is the watch's own outbound send failing before it ever reaches the phone, so there
 * is nothing to retry; shows the error immediately instead of waiting for the timeout to
 * elapse. No-ops unless the reader is visible, LOADING, and in Daily Readings (or Ping)
 * mode.
 */
void reader_window_request_send_failed(void);

#if TESTING
/**
 * Prepare reader to run a diagnostic "ping" round-trip to the phone — a minimal AppMessage
 * exchange with no network call on the phone side, used to isolate whether the
 * watch<->phone<->pkjs pipeline itself is alive, independent of any XHR/fetch behavior.
 */
void reader_window_prepare_ping(void);

/**
 * Called by main.c when MESSAGE_KEY_PingResponse arrives.
 * If the reader is visible and in the LOADING state in Ping mode, cancels the timeout
 * timer, shows the reply text, and transitions to READY state.
 * @param text The reply text sent by pkjs.
 */
void reader_window_ping_received(const char *text);
#endif /* TESTING */
