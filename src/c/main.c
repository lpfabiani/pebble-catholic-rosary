#include <pebble.h>
#include <stddef.h>
#include "rosary_data.h"
#include "lang_pack.h"
#include "window_menu.h"
#include "window_tracker.h"
#include "window_reader.h"

// MESSAGE_KEY_* symbols: ALL keys used here are declared in package.json's messageKeys,
// so pebble.h (via message_keys.auto.h) provides them as `extern uint32_t` with their
// real build-assigned values — see build/js/message_keys.json for the current mapping.
// Never add hand-written `#ifndef MESSAGE_KEY_X #define X <n>` fallbacks for such keys:
// #ifndef only sees macros, not externs, so a fallback silently SHADOWS the real value
// with a guess (this exact bug once broke Daily Readings, and later left a vestigial
// SettingRosaryMode=10015 colliding with PingRequest).

/** Error codes sent in MESSAGE_KEY_PrayerError. */
#define PRAYER_ERR_NO_CONNECTION  0
#define PRAYER_ERR_UNKNOWN        1
#define PRAYER_ERR_TIMEOUT        2

// ── Global State ──────────────────────────────────────────────────────────────

RosaryState g_state = {
  .mystery   = MYSTERY_JOYFUL,
  .seq_index = 0,
};

AppSettings g_settings = {
  .auto_advance      = AUTO_ADVANCE_NEXT_AND_OPEN,
#ifdef PBL_COLOR
  .theme             = THEME_COLOR,
#else
  .theme             = THEME_LIGHT,
#endif
  .rosary_mode       = ROSARY_MODE_TRADITIONAL,
  .fatima_included   = true,
  .vibration_enabled = true,
  .font_size         = FONT_SIZE_MEDIUM,
  .vibration_level   = VIB_HIGH,
#if FEATURE_DARK_PRAYING
  .dark_praying      = false,
#endif
};

// ── Prayer request helper ─────────────────────────────────────────────────────

/**
 * @brief Send a PrayerRequest for the given prayer_id to the phone.
 * @details Uses the persisted current language code, calls lang_prayer_set_pending() to
 *          mark the ID as in-flight, then sends MESSAGE_KEY_PrayerRequest and
 *          MESSAGE_KEY_PrayerLang together via the AppMessage outbox.  Called by
 *          window_reader.c when text is not cached (only ever happens for non-English
 *          languages — English is compiled in).
 * @param prayer_id Encoded prayer ID (see lang_prayer_id_* functions).
 * @return void
 */
void app_request_prayer(int32_t prayer_id) {
  const char *code = lang_current_code();

  APP_LOG(APP_LOG_LEVEL_INFO, "Sending PrayerRequest id=%ld lang='%s'",
          (long)prayer_id, code);

  lang_prayer_set_pending(prayer_id);

  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result == APP_MSG_OK) {
    dict_write_int32(iter, MESSAGE_KEY_PrayerRequest, prayer_id);
    dict_write_cstring(iter, MESSAGE_KEY_PrayerLang, code);
    app_message_outbox_send();
  } else {
    APP_LOG(APP_LOG_LEVEL_WARNING, "PrayerRequest outbox busy (%d)", result);
  }
}

#if TESTING
/**
 * @brief Send a PingRequest to the phone — a diagnostic AppMessage round-trip that touches
 *        no network on the phone side, only pkjs's own AppMessage handling.
 * @details Used by the Settings menu's "Test Phone Connection" row to isolate "is the
 *          watch<->phone<->pkjs pipeline alive at all" from "is pkjs's XHR to a real server
 *          (e.g. Universalis) specifically broken" — if this also times out, the problem is
 *          upstream of any network call; if it succeeds, the pipeline itself is fine and the
 *          problem is specific to XHR/fetch behavior inside pkjs.
 * @return void
 */
void app_request_ping(void) {
  APP_LOG(APP_LOG_LEVEL_INFO, "Sending PingRequest");

  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result == APP_MSG_OK) {
    dict_write_int32(iter, MESSAGE_KEY_PingRequest, 1);
    app_message_outbox_send();
  } else {
    APP_LOG(APP_LOG_LEVEL_WARNING, "PingRequest outbox busy (%d)", result);
  }
}
#endif /* TESTING */

// ── Settings persist ──────────────────────────────────────────────────────────

/**
 * @brief Persist current g_settings to flash storage.
 * @details Writes the full AppSettings struct to PERSIST_KEY_SETTINGS.  Called whenever
 *          a setting changes via AppMessage so the value survives app restarts.
 * @return void
 */
static void prv_save_settings(void) {
  persist_write_data(PERSIST_KEY_SETTINGS, &g_settings, sizeof(g_settings));
}

/**
 * @brief Load g_settings from flash storage, applying range-validation guards.
 * @details Reads AppSettings from PERSIST_KEY_SETTINGS if it exists, then validates
 *          enum fields against their respective _COUNT values, clamping any out-of-range
 *          value to its safe default.  Blobs persisted before v1.2.0 are shorter than the
 *          current struct (fields are only ever appended): persist_read_data reads what's
 *          there and leaves the tail at initializer defaults, and vibration_level is then
 *          migrated from the legacy vibration_enabled bool.
 * @return void
 */
static void prv_load_settings(void) {
  if (persist_exists(PERSIST_KEY_SETTINGS)) {
    int32_t bytes = persist_read_data(PERSIST_KEY_SETTINGS, &g_settings, sizeof(g_settings));
    if (g_settings.auto_advance >= AUTO_ADVANCE_COUNT) g_settings.auto_advance = AUTO_ADVANCE_OFF;
    if (g_settings.theme >= THEME_COUNT) g_settings.theme = THEME_DARK;
    if (g_settings.rosary_mode >= ROSARY_MODE_COUNT) g_settings.rosary_mode = ROSARY_MODE_TRADITIONAL;
    if (g_settings.font_size >= FONT_SIZE_COUNT) g_settings.font_size = FONT_SIZE_MEDIUM;

    /* Pre-v1.2.0 blob (no vibration_level yet): derive from the legacy bool. */
    if (bytes >= 0 && (size_t)bytes <= offsetof(AppSettings, vibration_level)) {
      g_settings.vibration_level = g_settings.vibration_enabled ? VIB_HIGH : VIB_OFF;
    }
    if (g_settings.vibration_level >= VIB_LEVEL_COUNT) g_settings.vibration_level = VIB_HIGH;
    /* Keep the legacy bool in sync for downgrade safety. */
    g_settings.vibration_enabled = (g_settings.vibration_level != VIB_OFF);
  }
}

// ── Rosary state persist ──────────────────────────────────────────────────────

/**
 * @brief Persist the current rosary position (mystery + seq_index) to flash.
 * @details Writes PERSIST_KEY_HAS_STATE, PERSIST_KEY_MYSTERY, and PERSIST_KEY_SEQ_INDEX.
 *          Called after every navigation action in the tracker so the user can resume
 *          from exactly where they left off.
 * @return void
 */
void save_rosary_state(void) {
  persist_write_int(PERSIST_KEY_HAS_STATE,  1);
  persist_write_int(PERSIST_KEY_MYSTERY,    (int32_t)g_state.mystery);
  persist_write_int(PERSIST_KEY_SEQ_INDEX,  (int32_t)g_state.seq_index);
}

/**
 * @brief Delete all persisted rosary state keys from flash.
 * @details Removes PERSIST_KEY_HAS_STATE, PERSIST_KEY_MYSTERY, and PERSIST_KEY_SEQ_INDEX.
 *          Called on rosary completion and on rosary_mode change so the next session starts
 *          fresh.
 * @return void
 */
void clear_rosary_state(void) {
  persist_delete(PERSIST_KEY_HAS_STATE);
  persist_delete(PERSIST_KEY_MYSTERY);
  persist_delete(PERSIST_KEY_SEQ_INDEX);
}


// ── AppMessage receive ────────────────────────────────────────────────────────

/**
 * @brief Handle all incoming AppMessage dictionaries.
 * @details Dispatches on message keys: SettingAutoAdvance, SettingTheme,
 *          SettingFatimaIncluded, SettingVibration, SettingRosaryMode (clears rosary
 *          state on mode change), SettingDarkPraying, SettingLanguage, LangList, PrayerResponse,
 *          PrayerError, ReadingsTitle/Text.  Persists and refreshes as appropriate.
 * @param iter    Dictionary iterator for the received message.
 * @param context Unused context pointer.
 * @return void
 */
static void prv_inbox_received(DictionaryIterator *iter, void *context) {
  /* Debug-log all keys */
  Tuple *dbg = dict_read_first(iter);
  while (dbg) {
    APP_LOG(APP_LOG_LEVEL_DEBUG, "  key=%lu type=%d len=%d",
            (unsigned long)dbg->key, (int)dbg->type, (int)dbg->length);
    dbg = dict_read_next(iter);
  }

  bool settings_changed = false;
  Tuple *t;

  // ── Settings ────────────────────────────────────────────────────────────────

  t = dict_find(iter, MESSAGE_KEY_SettingAutoAdvance);
  if (t) {
    int val = (int)t->value->int32;
    if (val >= 0 && val < AUTO_ADVANCE_COUNT) {
      g_settings.auto_advance = (AutoAdvanceMode)val;
      settings_changed = true;
    }
  }

  t = dict_find(iter, MESSAGE_KEY_SettingTheme);
  if (t) {
    int val = (int)t->value->int32;
    if (val >= 0 && val < THEME_COUNT) {
      g_settings.theme = (ColorTheme)val;
      settings_changed = true;
    }
  }

  t = dict_find(iter, MESSAGE_KEY_SettingFatimaIncluded);
  if (t) {
    g_settings.fatima_included = (bool)t->value->int32;
    settings_changed = true;
  }

  t = dict_find(iter, MESSAGE_KEY_SettingVibration);
  if (t) {
    // v1.2.0+: 0=Off, 1=Low, 2=High (older phone configs sent bool 0/1, which still
    // maps sensibly: 0→Off, 1→Low).
    int val = (int)t->value->int32;
    if (val >= 0 && val < VIB_LEVEL_COUNT) {
      g_settings.vibration_level   = (VibrationLevel)val;
      g_settings.vibration_enabled = (val != VIB_OFF);
      settings_changed = true;
    }
  }

#if FEATURE_DARK_PRAYING
  t = dict_find(iter, MESSAGE_KEY_SettingDarkPraying);
  if (t) {
    g_settings.dark_praying = (bool)t->value->int32;
    settings_changed = true;
  }
#endif

  t = dict_find(iter, MESSAGE_KEY_SettingLanguage);
  if (t) {
    // Clay sends the select's value index; order matches the bundled packs.
    static const char *const codes[] = { "en-us", "en-trad", "la" };
    int val = (int)t->value->int32;
    if (val >= 0 && val < (int)(sizeof(codes) / sizeof(codes[0]))) {
      if (lang_set_current(codes[val])) {
        tracker_window_refresh();
      }
    }
  }

  t = dict_find(iter, MESSAGE_KEY_SettingRosaryMode);
  if (t) {
    int val = (int)t->value->int32;
    if (val >= 0 && val < ROSARY_MODE_COUNT &&
        (RosaryMode)val != g_settings.rosary_mode) {
      g_settings.rosary_mode = (RosaryMode)val;
      // Mode change invalidates saved sequence position
      clear_rosary_state();
      g_state.seq_index = 0;
      settings_changed = true;
    }
  }

  // "SettingFontSize" is declared in package.json's messageKeys, so
  // MESSAGE_KEY_SettingFontSize is the real build-assigned value (see
  // message_keys.auto.h) — no local #define fallback needed or wanted here; see the
  // MESSAGE_KEY_Readings* fix above for why a hand-guessed fallback is risky.
  t = dict_find(iter, MESSAGE_KEY_SettingFontSize);
  if (t) {
    int val = (int)t->value->int32;
    if (val >= 0 && val < FONT_SIZE_COUNT) {
      g_settings.font_size = (PrayerFontSize)val;
      settings_changed = true;
    }
  }

  if (settings_changed) {
    prv_save_settings();
    tracker_window_refresh();
  }

  // ── Language list ────────────────────────────────────────────────────────────

  t = dict_find(iter, MESSAGE_KEY_LangList);
  if (t && t->type == TUPLE_CSTRING) {
    lang_list_update(t->value->cstring);
  }

  // ── Prayer response ──────────────────────────────────────────────────────────

  t = dict_find(iter, MESSAGE_KEY_PrayerResponse);
  if (t && t->type == TUPLE_CSTRING) {
    APP_LOG(APP_LOG_LEVEL_INFO, "PrayerResponse received");
    Tuple *t_id    = dict_find(iter, MESSAGE_KEY_PrayerRequest);
    Tuple *t_title = dict_find(iter, MESSAGE_KEY_PrayerTitle);
    int32_t prayer_id = t_id ? t_id->value->int32 : -1;
    lang_prayer_cache_received(prayer_id,
                               t_title ? t_title->value->cstring : NULL,
                               t->value->cstring);
#if !defined(PBL_PLATFORM_APLITE)
    reader_window_prayer_received();
#endif
    return;
  }

  // ── Prayer error ─────────────────────────────────────────────────────────────

  t = dict_find(iter, MESSAGE_KEY_PrayerError);
  if (t) {
    int32_t prayer_id  = t->value->int32;
    Tuple *t_req = dict_find(iter, MESSAGE_KEY_PrayerRequest);
    int32_t pid = t_req ? t_req->value->int32 : -1;
    APP_LOG(APP_LOG_LEVEL_WARNING, "PrayerError code=%ld prayer_id=%ld",
            (long)prayer_id, (long)pid);
    lang_prayer_cache_failed(pid);
#if !defined(PBL_PLATFORM_APLITE)
    reader_window_prayer_failed((int)prayer_id);
#endif
    return;
  }

  // ── Daily Readings index reply (day/saint title + availability bitmask) ─────

#if !defined(PBL_PLATFORM_APLITE)
  {
    Tuple *t_avail = dict_find(iter, MESSAGE_KEY_ReadingsAvail);
    if (t_avail) {
      Tuple *t_day = dict_find(iter, MESSAGE_KEY_ReadingsDay);
      menu_window_readings_index_received(t_day ? t_day->value->cstring : NULL,
                                          t_avail->value->int32);
      return;
    }
  }
#endif

  // ── Daily Readings section response ─────────────────────────────────────────

  {
    Tuple *t_title = dict_find(iter, MESSAGE_KEY_ReadingsTitle);
    Tuple *t_text  = dict_find(iter, MESSAGE_KEY_ReadingsText);
    if (t_title || t_text) {
      const char *title = t_title ? t_title->value->cstring : "";
      const char *text  = t_text  ? t_text->value->cstring  : "";
      menu_window_readings_received(title, text);
      return;
    }
  }

#if TESTING
  // ── Ping response (diagnostic) ───────────────────────────────────────────────

  {
    Tuple *t_ping = dict_find(iter, MESSAGE_KEY_PingResponse);
    if (t_ping) {
#if !defined(PBL_PLATFORM_APLITE)
      reader_window_ping_received(t_ping->value->cstring);
#endif
      return;
    }
  }
#endif /* TESTING */
}

/**
 * @brief Handle a dropped incoming AppMessage.
 * @details Logs the drop reason at ERROR level.  No recovery action is taken; the phone
 *          will retry if needed.
 * @param reason  The AppMessageResult reason code for the drop.
 * @param context Unused context pointer.
 * @return void
 */
static void prv_inbox_dropped(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "AppMessage DROPPED reason=%d", (int)reason);
}

/**
 * @brief Handle a successfully sent outbox message.
 * @details Logs the success at DEBUG level.  No further action needed.
 * @param iter    Unused iterator.
 * @param context Unused context pointer.
 * @return void
 */
static void prv_outbox_sent(DictionaryIterator *iter, void *context) {
  (void)iter; (void)context;
  APP_LOG(APP_LOG_LEVEL_DEBUG, "Outbox sent OK");
}

/**
 * @brief Handle a failed outbox message.
 * @details Logs the failure reason at ERROR level.  For most outbound messages, no further
 *          action is needed here — window_reader.c has its own READER_RETRY_MS retry
 *          mechanism for PRAYER/TRACKER/EXTRA fetches, driven by a PrayerError *response*
 *          from the phone.  ReadingsRequest and PingRequest have no such response-driven
 *          retry (the phone never even saw a failed send, so it has nothing to respond to),
 *          and previously gave no feedback at all until the Reader's own timeout elapsed —
 *          if the failed dictionary was one of those, tell the Reader immediately so it can
 *          show a specific "couldn't send" error instead of a generic timeout.
 * @param iter    The dictionary that failed to send.
 * @param reason  The AppMessageResult failure reason code.
 * @param context Unused context pointer.
 * @return void
 */
static void prv_outbox_failed(DictionaryIterator *iter, AppMessageResult reason, void *context) {
  (void)context;
  APP_LOG(APP_LOG_LEVEL_ERROR, "Outbox FAILED reason=%d", (int)reason);
#if !defined(PBL_PLATFORM_APLITE)
#if TESTING
  if (iter && (dict_find(iter, MESSAGE_KEY_ReadingsRequest) || dict_find(iter, MESSAGE_KEY_PingRequest))) {
    reader_window_request_send_failed();
  }
#else
  if (iter && dict_find(iter, MESSAGE_KEY_ReadingsRequest)) {
    reader_window_request_send_failed();
  }
#endif
#endif
}

// ── App lifecycle ─────────────────────────────────────────────────────────────

/**
 * @brief Initialise the app: load settings, init language pack, register AppMessage,
 *        create windows, and push the main menu.
 *
 * If no metadata is cached, a MetaRequest is sent immediately after the
 * window stack is set up.  The app is fully functional with hardcoded
 * fallback titles while waiting for the response — no loading screen needed.
 *
 * @return void
 */
static void init(void) {
  prv_load_settings();

  /* Load language metadata from persist (if cached) */
  lang_pack_init();

  /* Register AppMessage callbacks */
  app_message_register_inbox_received(prv_inbox_received);
  app_message_register_inbox_dropped(prv_inbox_dropped);
  app_message_register_outbox_sent(prv_outbox_sent);
  app_message_register_outbox_failed(prv_outbox_failed);
  app_message_open(app_message_inbox_size_maximum(), app_message_outbox_size_maximum());

  /* Create and push the main windows */
  menu_window_create();
  tracker_window_create();
#if !defined(PBL_PLATFORM_APLITE)
  reader_window_create();
#endif
  window_stack_push(menu_window_get(), false);
}

/**
 * @brief Clean up all windows and language pack resources at app exit.
 * @details Destroys reader (non-aplite), tracker, and menu windows in reverse creation
 *          order, then calls lang_pack_deinit() to free all language pack memory.
 * @return void
 */
static void deinit(void) {
#if !defined(PBL_PLATFORM_APLITE)
  reader_window_destroy();
#endif
  tracker_window_destroy();
  menu_window_destroy();
  lang_pack_deinit();
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
