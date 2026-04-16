#include <pebble.h>
#include "rosary_data.h"
#include "lang_pack.h"
#include "window_menu.h"
#include "window_tracker.h"
#include "window_reader.h"

// MESSAGE_KEY_* constants: Pebble SDK assigns keys as (index + 10000) where
// index is the 0-based position in the messageKeys array in package.json.
// These fallbacks match that scheme exactly.
#ifndef MESSAGE_KEY_SettingAutoAdvance
#define MESSAGE_KEY_SettingAutoAdvance    10001
#endif
#ifndef MESSAGE_KEY_SettingTheme
#define MESSAGE_KEY_SettingTheme          10002
#endif
#ifndef MESSAGE_KEY_SettingFatimaIncluded
#define MESSAGE_KEY_SettingFatimaIncluded 10003
#endif
#ifndef MESSAGE_KEY_SettingVibration
#define MESSAGE_KEY_SettingVibration      10004
#endif
#ifndef MESSAGE_KEY_LangList
#define MESSAGE_KEY_LangList              10005
#endif
#ifndef MESSAGE_KEY_PackRequest
#define MESSAGE_KEY_PackRequest           10006
#endif
#ifndef MESSAGE_KEY_PackHeader
#define MESSAGE_KEY_PackHeader            10007
#endif
#ifndef MESSAGE_KEY_PackChunk
#define MESSAGE_KEY_PackChunk             10008
#endif
#ifndef MESSAGE_KEY_PackAck
#define MESSAGE_KEY_PackAck               10009
#endif
#ifndef MESSAGE_KEY_PackNack
#define MESSAGE_KEY_PackNack              10010
#endif
#ifndef MESSAGE_KEY_ReadingsRequest
#define MESSAGE_KEY_ReadingsRequest       10011
#endif
#ifndef MESSAGE_KEY_ReadingsTitle
#define MESSAGE_KEY_ReadingsTitle         10012
#endif
#ifndef MESSAGE_KEY_ReadingsText
#define MESSAGE_KEY_ReadingsText          10013
#endif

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
  .fatima_included   = true,
  .vibration_enabled = true,
};

// ── Loading window ────────────────────────────────────────────────────────────

static Window    *s_loading_window = NULL;
static TextLayer *s_loading_label  = NULL;
static AppTimer  *s_loading_retry_timer = NULL;

#define LOADING_RETRY_MS  10000  /* retry PackRequest after 10 s of silence */
#define LOADING_INITIAL_MS 2000  /* initial delay: let JS settings msg arrive first */

static void prv_request_pack(void *unused);  /* forward */

static void loading_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  window_set_background_color(window, GColorBlack);

  s_loading_label = text_layer_create(bounds);
  text_layer_set_background_color(s_loading_label, GColorClear);
  text_layer_set_text_color(s_loading_label, GColorWhite);
  text_layer_set_font(s_loading_label,
    fonts_get_system_font(FONT_KEY_GOTHIC_18));
  text_layer_set_text_alignment(s_loading_label, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_loading_label, GTextOverflowModeWordWrap);
  text_layer_set_text(s_loading_label,
    "\n\n\nCatholic Rosary\n\nLoading language pack...\n\nMake sure your phone is nearby.");
  layer_add_child(root, text_layer_get_layer(s_loading_label));
}

static void loading_window_unload(Window *window) {
  text_layer_destroy(s_loading_label);
  s_loading_label = NULL;
  if (s_loading_retry_timer) {
    app_timer_cancel(s_loading_retry_timer);
    s_loading_retry_timer = NULL;
  }
}

static void prv_show_loading_window(void) {
  if (!s_loading_window) {
    s_loading_window = window_create();
    window_set_window_handlers(s_loading_window, (WindowHandlers){
      .load   = loading_window_load,
      .unload = loading_window_unload,
    });
  }
  // Push under the menu so Back still exits gracefully
  window_stack_push(s_loading_window, false);
}

static void prv_dismiss_loading_window(void) {
  if (!s_loading_window) return;

  if (s_loading_retry_timer) {
    app_timer_cancel(s_loading_retry_timer);
    s_loading_retry_timer = NULL;
  }

  // Create the main windows before removing the loading screen so the
  // stack is never empty (which would exit the app prematurely).
  if (!menu_window_get()) {
    menu_window_create();
    tracker_window_create();
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
    reader_window_create();
#endif
    window_stack_push(menu_window_get(), false);
  }

  if (window_stack_contains_window(s_loading_window)) {
    window_stack_remove(s_loading_window, false);
  }
  window_destroy(s_loading_window);
  s_loading_window = NULL;
}

// ── Settings persist ──────────────────────────────────────────────────────────

static void prv_save_settings(void) {
  persist_write_data(PERSIST_KEY_SETTINGS, &g_settings, sizeof(g_settings));
}

static void prv_load_settings(void) {
  if (persist_exists(PERSIST_KEY_SETTINGS)) {
    persist_read_data(PERSIST_KEY_SETTINGS, &g_settings, sizeof(g_settings));
    if (g_settings.auto_advance >= AUTO_ADVANCE_COUNT) g_settings.auto_advance = AUTO_ADVANCE_OFF;
    if (g_settings.theme >= THEME_COUNT) g_settings.theme = THEME_DARK;
  }
}

// ── Rosary state persist ──────────────────────────────────────────────────────

void save_rosary_state(void) {
  persist_write_int(PERSIST_KEY_HAS_STATE,  1);
  persist_write_int(PERSIST_KEY_MYSTERY,    (int32_t)g_state.mystery);
  persist_write_int(PERSIST_KEY_SEQ_INDEX,  (int32_t)g_state.seq_index);
}

void clear_rosary_state(void) {
  persist_delete(PERSIST_KEY_HAS_STATE);
  persist_delete(PERSIST_KEY_MYSTERY);
  persist_delete(PERSIST_KEY_SEQ_INDEX);
}

// ── Pack transfer state ───────────────────────────────────────────────────────

typedef enum {
  PACK_STATE_IDLE = 0,
  PACK_STATE_RECEIVING_CHUNKS,
} PackTransferState;

static PackTransferState s_pack_state        = PACK_STATE_IDLE;
static uint8_t           s_pack_expected_chunks = 0;
static uint8_t           s_pack_next_chunk   = 0;
static uint16_t          s_pack_total_bytes  = 0;
static uint32_t          s_pack_crc32        = 0;
static uint8_t           s_pack_version      = 0;
static uint8_t           s_pack_num_strings  = 0;
static uint8_t           s_pack_retry_count  = 0;
#define PACK_MAX_RETRIES 3

// Pending ack/nack state for retry from outbox_sent callback
static bool    s_pending_ack  = false;
static bool    s_pending_nack = false;
static int32_t s_pending_idx  = 0;

static void prv_send_ack(int32_t chunk_index) {
  DictionaryIterator *iter;
  AppMessageResult r = app_message_outbox_begin(&iter);
  if (r == APP_MSG_OK) {
    s_pending_ack  = false;
    dict_write_int32(iter, MESSAGE_KEY_PackAck, chunk_index);
    app_message_outbox_send();
  } else {
    // Outbox busy — queue for retry in outbox_sent callback
    APP_LOG(APP_LOG_LEVEL_DEBUG, "Ack busy, queuing idx=%ld", (long)chunk_index);
    s_pending_ack = true;
    s_pending_idx = chunk_index;
  }
}

static void prv_send_nack(int32_t chunk_index) {
  DictionaryIterator *iter;
  AppMessageResult r = app_message_outbox_begin(&iter);
  if (r == APP_MSG_OK) {
    s_pending_nack = false;
    dict_write_int32(iter, MESSAGE_KEY_PackNack, chunk_index);
    app_message_outbox_send();
  } else {
    APP_LOG(APP_LOG_LEVEL_DEBUG, "Nack busy, queuing idx=%ld", (long)chunk_index);
    s_pending_nack = true;
    s_pending_idx  = chunk_index;
  }
}

// Send a PackRequest for the current language to the phone.
// lang_code is "en-us", "en-trad", "la" etc.
// Called at startup (no pack cached) and when the user changes language.
static void prv_request_pack(void *unused) {
  s_loading_retry_timer = NULL;

  // Determine language code to request.
  // Use the current lang_list entry if available, otherwise default.
  const char *code = "en-us";
  int idx = lang_list_find_current();
  const LangListEntry *entry = lang_list_get(idx);
  if (entry && entry->code[0]) code = entry->code;

  APP_LOG(APP_LOG_LEVEL_INFO, "Sending PackRequest for '%s'", code);

  DictionaryIterator *iter;
  AppMessageResult result = app_message_outbox_begin(&iter);
  if (result == APP_MSG_OK) {
    dict_write_cstring(iter, MESSAGE_KEY_PackRequest, code);
    AppMessageResult send_result = app_message_outbox_send();
    APP_LOG(APP_LOG_LEVEL_DEBUG, "PackRequest send result=%d", (int)send_result);
  } else {
    APP_LOG(APP_LOG_LEVEL_WARNING, "PackRequest outbox busy (%d), retrying", result);
  }

  // Arm retry timer in case the phone doesn't respond
  s_loading_retry_timer = app_timer_register(
    LOADING_RETRY_MS, prv_request_pack, NULL);
}

// ── AppMessage receive ────────────────────────────────────────────────────────

static void prv_inbox_received(DictionaryIterator *iter, void *context) {
  // Log all keys in this message for debugging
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
    g_settings.vibration_enabled = (bool)t->value->int32;
    settings_changed = true;
  }

  if (settings_changed) {
    prv_save_settings();
    tracker_window_refresh();
  }

  // ── Language list ────────────────────────────────────────────────────────────
  // Only process when this is NOT a PackHeader message (PackHeader reuses LangList
  // key for the crc32 high 16 bits).

  t = dict_find(iter, MESSAGE_KEY_LangList);
  if (t && t->type == TUPLE_CSTRING && !dict_find(iter, MESSAGE_KEY_PackHeader)) {
    lang_list_update(t->value->cstring);
  }

  // ── Pack transfer: Header ────────────────────────────────────────────────────
  // PackHeader present = this is a header message.
  // Fields (reusing keys to save message overhead):
  //   PackHeader  = version
  //   PackRequest = total_chunks
  //   PackAck     = total_data_bytes
  //   PackNack    = crc32 low 16 bits
  //   LangList    = crc32 high 16 bits  (reassemble: (hi<<16)|lo)
  //   PackChunk   = num_strings

  Tuple *t_hdr = dict_find(iter, MESSAGE_KEY_PackHeader);
  if (t_hdr) {
    // Cancel the retry timer — communication is alive
    if (s_loading_retry_timer) {
      app_timer_cancel(s_loading_retry_timer);
      s_loading_retry_timer = NULL;
    }

    s_pack_version         = (uint8_t)t_hdr->value->int32;
    Tuple *tc = dict_find(iter, MESSAGE_KEY_PackRequest);
    s_pack_expected_chunks = tc ? (uint8_t)tc->value->int32 : 0;
    Tuple *ta = dict_find(iter, MESSAGE_KEY_PackAck);
    s_pack_total_bytes     = ta ? (uint16_t)ta->value->int32 : 0;
    Tuple *tn = dict_find(iter, MESSAGE_KEY_PackNack);
    uint32_t crc_lo        = tn ? (uint32_t)tn->value->int32 : 0;
    Tuple *tl = dict_find(iter, MESSAGE_KEY_LangList);
    uint32_t crc_hi        = (tl && tl->type == TUPLE_INT)
                               ? (uint32_t)tl->value->int32 : 0;
    s_pack_crc32           = (crc_hi << 16) | (crc_lo & 0xFFFF);
    Tuple *tk = dict_find(iter, MESSAGE_KEY_PackChunk);
    s_pack_num_strings     = tk ? (uint8_t)tk->value->int32 : 83;

    APP_LOG(APP_LOG_LEVEL_INFO,
            "PackHeader: v=%u chunks=%u bytes=%u crc=%08lx strings=%u",
            s_pack_version, s_pack_expected_chunks, s_pack_total_bytes,
            (unsigned long)s_pack_crc32, s_pack_num_strings);

    // Check if we already have this version or newer
    if (persist_exists(LANG_PACK_KEY_HEADER)) {
      LangPackHeader existing;
      if (persist_read_data(LANG_PACK_KEY_HEADER, &existing, sizeof(existing))
          == sizeof(existing) && existing.version >= s_pack_version) {
        APP_LOG(APP_LOG_LEVEL_INFO, "Pack already up to date (v%u)", existing.version);
        prv_send_ack(-1);
        s_pack_state = PACK_STATE_IDLE;
        // If loading window is still up, the pack was already good — dismiss it
        prv_dismiss_loading_window();
        return;
      }
    }

    // Erase any leftover data from previous (possibly partial) transfer
    lang_pack_erase_data();
    s_pack_next_chunk  = 0;
    s_pack_retry_count = 0;
    s_pack_state       = PACK_STATE_RECEIVING_CHUNKS;
    prv_send_ack(-2);  // -2 = "header OK, send chunk 0" (-1 is reserved for "up to date")
    return;
  }

  // ── Daily Readings response ──────────────────────────────────────────────────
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

  // ── Pack transfer: Chunk ─────────────────────────────────────────────────────

  Tuple *t_chunk = dict_find(iter, MESSAGE_KEY_PackChunk);
  if (t_chunk && s_pack_state == PACK_STATE_RECEIVING_CHUNKS) {
    uint8_t idx = (uint8_t)t_chunk->value->int32;

    Tuple *t_data = dict_find(iter, MESSAGE_KEY_PackRequest);
    if (!t_data || t_data->type != TUPLE_BYTE_ARRAY) {
      APP_LOG(APP_LOG_LEVEL_ERROR, "Chunk %u missing data", idx);
      prv_send_nack(idx);
      return;
    }

    if (idx != s_pack_next_chunk) {
      APP_LOG(APP_LOG_LEVEL_WARNING, "Out-of-order chunk %u (expected %u)", idx, s_pack_next_chunk);
      prv_send_nack(s_pack_next_chunk);
      return;
    }

    if (!lang_pack_write_chunk(idx, t_data->value->data, t_data->length)) {
      APP_LOG(APP_LOG_LEVEL_ERROR, "lang_pack_write_chunk(%u) failed", idx);
      prv_send_nack(idx);
      return;
    }

    s_pack_next_chunk++;

    if (s_pack_next_chunk >= s_pack_expected_chunks) {
      // All chunks received — commit header and validate
      LangPackHeader hdr = {
        .version          = s_pack_version,
        .num_strings      = s_pack_num_strings,
        .total_data_bytes = s_pack_total_bytes,
        .crc32            = s_pack_crc32,
      };
      lang_pack_write_header(&hdr);

      APP_LOG(APP_LOG_LEVEL_INFO, "Validating CRC, expected=%08lx", (unsigned long)s_pack_crc32);
      if (lang_pack_validate_crc()) {
        APP_LOG(APP_LOG_LEVEL_INFO, "Pack CRC OK, committing");
        lang_pack_commit();
        s_pack_state       = PACK_STATE_IDLE;
        s_pack_retry_count = 0;
        prv_send_ack((int32_t)idx);
        // Pack is ready — dismiss loading window and refresh UI
        prv_dismiss_loading_window();
        tracker_window_refresh();
      } else {
        s_pack_retry_count++;
        if (s_pack_retry_count >= PACK_MAX_RETRIES) {
          APP_LOG(APP_LOG_LEVEL_ERROR, "CRC failed %d times, giving up", PACK_MAX_RETRIES);
          s_pack_state = PACK_STATE_IDLE;
          // Leave loading window up — user must exit and retry
        } else {
          APP_LOG(APP_LOG_LEVEL_WARNING, "CRC mismatch, retry %d/%d",
                  s_pack_retry_count, PACK_MAX_RETRIES);
          s_pack_next_chunk = 0;
          prv_send_nack(0);
        }
      }
    } else {
      prv_send_ack((int32_t)idx);
    }
  }
}

static void prv_inbox_dropped(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "AppMessage DROPPED reason=%d", (int)reason);
  // If we're receiving chunks, request the missing chunk again
  if (s_pack_state == PACK_STATE_RECEIVING_CHUNKS) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "Requesting resend of chunk %u", s_pack_next_chunk);
    prv_send_nack((int32_t)s_pack_next_chunk);
  }
}

static void prv_outbox_sent(DictionaryIterator *iter, void *context) {
  APP_LOG(APP_LOG_LEVEL_DEBUG, "Outbox sent OK");
  // Drain any queued ack/nack that couldn't send while outbox was busy
  if (s_pending_ack) {
    s_pending_ack = false;
    prv_send_ack(s_pending_idx);
  } else if (s_pending_nack) {
    s_pending_nack = false;
    prv_send_nack(s_pending_idx);
  }
}

static void prv_outbox_failed(DictionaryIterator *iter, AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "Outbox FAILED reason=%d", (int)reason);
}

// ── App lifecycle ─────────────────────────────────────────────────────────────

static void init(void) {
  prv_load_settings();

  // Load language pack from persist (if cached)
  lang_pack_init();

  // Register AppMessage before opening — must be done before app_message_open
  app_message_register_inbox_received(prv_inbox_received);
  app_message_register_inbox_dropped(prv_inbox_dropped);
  app_message_register_outbox_sent(prv_outbox_sent);
  app_message_register_outbox_failed(prv_outbox_failed);
  // Use maximum available inbox/outbox sizes
  app_message_open(app_message_inbox_size_maximum(), app_message_outbox_size_maximum());

  if (!lang_pack_is_available()) {
    // First launch or pack was cleared — show loading screen as the only window.
    // Back button on this screen exits the app (empty stack after pop).
    // Wait 2s so the JS ready event fires and sends the settings message first;
    // sending PackRequest while the settings message is still in flight causes
    // the phone's PackHeader reply to race with the settings ack and get dropped.
    prv_show_loading_window();
    s_loading_retry_timer = app_timer_register(LOADING_INITIAL_MS, prv_request_pack, NULL);
  } else {
    menu_window_create();
    tracker_window_create();
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
    reader_window_create();
#endif
    window_stack_push(menu_window_get(), false);
  }
}

static void deinit(void) {
  if (s_loading_retry_timer) {
    app_timer_cancel(s_loading_retry_timer);
    s_loading_retry_timer = NULL;
  }
  prv_dismiss_loading_window();
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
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
