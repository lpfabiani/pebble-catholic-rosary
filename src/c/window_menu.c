#include "window_menu.h"
#include "window_tracker.h"
#include "window_reader.h"
#include "rosary_data.h"
#include "lang_pack.h"
#include <pebble.h>

// ── Externs ───────────────────────────────────────────────────────────────────
extern RosaryState g_state;
void save_rosary_state(void);
void clear_rosary_state(void);

// ── Forward declarations ──────────────────────────────────────────────────────
static void prv_rebuild_menu(Window *window);

// ── Main menu state ───────────────────────────────────────────────────────────
static Window          *s_window;
static SimpleMenuLayer *s_menu_layer;
static int              s_menu_saved_section = 0;  // remember position across navigations

// ── Prayer Drawer (not on B&W platforms) ──────────────────────────────────────
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
static Window          *s_drawer_window;
static SimpleMenuLayer *s_drawer_layer;
#endif

// ── Settings window ───────────────────────────────────────────────────────────
static Window          *s_settings_window;
static SimpleMenuLayer *s_settings_layer;

// ── Rosary sub-menu window ────────────────────────────────────────────────────
static Window          *s_rosary_window;
static SimpleMenuLayer *s_rosary_menu_layer;

// ── Daily Readings window ─────────────────────────────────────────────────────
// Shows a 7-day date picker. Selecting a date triggers a pkjs fetch.
// Readings are displayed in a scroll-based reader window (reuses window_reader
// with a special "daily reading" mode set up via a static buffer).
static Window          *s_readings_window;
static SimpleMenuLayer *s_readings_menu_layer;

// ── Settings items ────────────────────────────────────────────────────────────
#ifdef PBL_ROUND
#define NUM_SETTINGS_ITEMS 6
#else
#define NUM_SETTINGS_ITEMS 5
#endif
static SimpleMenuItem    s_settings_items[NUM_SETTINGS_ITEMS];
static SimpleMenuSection s_settings_section[1];

static char s_sub_language[32];
static char s_sub_fatima[8];
static char s_sub_vibration[8];
static char s_sub_theme[12];
static char s_sub_bead_dir[8];

// ── Main menu sections ────────────────────────────────────────────────────────
// Flat top-level: Rosary | Daily Readings | Prayer Drawer (color) | Settings
// On B&W: Rosary | Daily Readings | Settings  (no Prayer Drawer)

#if defined(PBL_PLATFORM_APLITE) || defined(PBL_PLATFORM_DIORITE)
#define NUM_SECTIONS 3   // Rosary + Daily Readings + Settings
#else
#define NUM_SECTIONS 4   // Rosary + Daily Readings + Prayer Drawer + Settings
#endif
static SimpleMenuSection s_sections[4]; /* always allocate 4; use NUM_SECTIONS at runtime */

// Rosary section: single "Rosary" item (opens sub-menu or long-press = fast start)
#define NUM_ROSARY_MAIN_ITEMS 1
static SimpleMenuItem s_rosary_main_items[NUM_ROSARY_MAIN_ITEMS];
static char           s_rosary_main_subtitle[40];

// Daily Readings section: single "Daily Readings" item
#define NUM_READINGS_MAIN_ITEMS 1
static SimpleMenuItem s_readings_main_items[NUM_READINGS_MAIN_ITEMS];

// Prayer Drawer section (color only)
#define NUM_REF_ITEMS 1
static SimpleMenuItem s_ref_items[NUM_REF_ITEMS];

// Settings section
#define NUM_SETTINGS_MENU_ITEMS 1
static SimpleMenuItem s_settings_menu_items[NUM_SETTINGS_MENU_ITEMS];

// ── Rosary sub-menu items ─────────────────────────────────────────────────────
#define MAX_ROSARY_SUB_ITEMS 6
static SimpleMenuItem    s_rosary_sub_items[MAX_ROSARY_SUB_ITEMS];
static int               s_rosary_sub_count;
static SimpleMenuSection s_rosary_sub_section[1];
static char              s_smart_subtitle[32];
static char              s_resume_subtitle[40];

// ── Daily Readings items ──────────────────────────────────────────────────────
// 7-day date picker shown as sub-menu items
#define READINGS_DATE_ITEMS 7
static SimpleMenuItem    s_date_items[READINGS_DATE_ITEMS];
static SimpleMenuSection s_date_section[1];
static char              s_date_labels[READINGS_DATE_ITEMS][20];
// Store unix timestamps for each date entry
static time_t            s_date_times[READINGS_DATE_ITEMS];

// ── Prayer Drawer items ───────────────────────────────────────────────────────
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
#define DRAWER_MAX_ITEMS 17
static PrayerDrawerEntry s_drawer_entries[DRAWER_MAX_ITEMS];
static int               s_drawer_item_count;
static SimpleMenuItem    s_drawer_items[DRAWER_MAX_ITEMS];
static SimpleMenuSection s_drawer_section[1];
#endif

// ── Settings persist helper ───────────────────────────────────────────────────
static void prv_save_settings_local(void) {
  persist_write_data(PERSIST_KEY_SETTINGS, &g_settings, sizeof(g_settings));
}

// ── Settings items builder ────────────────────────────────────────────────────
static void prv_build_settings_items(void) {
  int lang_idx = lang_list_find_current();
  const LangListEntry *lang_entry = lang_list_get(lang_idx);
  snprintf(s_sub_language, sizeof(s_sub_language), "%s",
           lang_entry ? lang_entry->name : "English (US)");
  s_settings_items[0] = (SimpleMenuItem){
    .title    = "Language",
    .subtitle = s_sub_language,
  };

  snprintf(s_sub_fatima, sizeof(s_sub_fatima), "%s",
           g_settings.fatima_included ? "On" : "Off");
  s_settings_items[1] = (SimpleMenuItem){
    .title    = "Fatima Prayer",
    .subtitle = s_sub_fatima,
  };

  snprintf(s_sub_vibration, sizeof(s_sub_vibration), "%s",
           g_settings.vibration_enabled ? "On" : "Off");
  s_settings_items[2] = (SimpleMenuItem){
    .title    = "Vibration",
    .subtitle = s_sub_vibration,
  };

#ifdef PBL_COLOR
  const char *theme_names[] = { "Dark", "Light", "Color" };
#else
  const char *theme_names[] = { "Dark", "Light" };
#endif
  snprintf(s_sub_theme, sizeof(s_sub_theme), "%s",
           (g_settings.theme < THEME_COUNT) ? theme_names[g_settings.theme] : "?");
  s_settings_items[3] = (SimpleMenuItem){
    .title    = "Theme",
    .subtitle = s_sub_theme,
  };

  s_settings_items[4] = (SimpleMenuItem){
    .title    = "Auto-advance",
    .subtitle = (g_settings.auto_advance == AUTO_ADVANCE_OFF) ? "Off" :
                (g_settings.auto_advance == AUTO_ADVANCE_NEXT) ? "Next" : "Next+Open",
  };

#ifdef PBL_ROUND
  snprintf(s_sub_bead_dir, sizeof(s_sub_bead_dir), "%s",
           g_settings.bead_direction == BEAD_DIR_CW ? "CW" : "CCW");
  s_settings_items[5] = (SimpleMenuItem){
    .title    = "Beads",
    .subtitle = s_sub_bead_dir,
  };
#endif
}

// ── Settings callbacks ────────────────────────────────────────────────────────
static void settings_item_selected(int index, void *ctx) {
  switch (index) {
    case 0: { // Language: cycle
      int n = lang_list_count();
      if (n < 1) n = 1;
      (void)n;
    } break;
    case 1: g_settings.fatima_included   = !g_settings.fatima_included; break;
    case 2: g_settings.vibration_enabled = !g_settings.vibration_enabled; break;
    case 3: g_settings.theme = (ColorTheme)((g_settings.theme + 1) % THEME_COUNT); break;
    case 4:
      g_settings.auto_advance =
        (AutoAdvanceMode)((g_settings.auto_advance + 1) % AUTO_ADVANCE_COUNT);
      break;
#ifdef PBL_ROUND
    case 5:
      g_settings.bead_direction =
        (g_settings.bead_direction == BEAD_DIR_CCW) ? BEAD_DIR_CW : BEAD_DIR_CCW;
      break;
#endif
    default: break;
  }
  prv_save_settings_local();

  if (s_settings_layer) {
    Layer *root = window_get_root_layer(s_settings_window);
    GRect bounds = layer_get_bounds(root);
    layer_remove_from_parent(simple_menu_layer_get_layer(s_settings_layer));
    simple_menu_layer_destroy(s_settings_layer);

    prv_build_settings_items();
    for (int i = 0; i < NUM_SETTINGS_ITEMS; i++) {
      s_settings_items[i].callback = settings_item_selected;
    }
    s_settings_section[0] = (SimpleMenuSection){
      .title     = "Settings",
      .items     = s_settings_items,
      .num_items = NUM_SETTINGS_ITEMS,
    };
    s_settings_layer = simple_menu_layer_create(bounds, s_settings_window,
      s_settings_section, 1, NULL);
    simple_menu_layer_set_selected_index(s_settings_layer, index, false);
    layer_add_child(root, simple_menu_layer_get_layer(s_settings_layer));
  }
}

static void settings_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  prv_build_settings_items();
  for (int i = 0; i < NUM_SETTINGS_ITEMS; i++) {
    s_settings_items[i].callback = settings_item_selected;
  }
  s_settings_section[0] = (SimpleMenuSection){
    .title     = "Settings",
    .items     = s_settings_items,
    .num_items = NUM_SETTINGS_ITEMS,
  };
  s_settings_layer = simple_menu_layer_create(bounds, window,
    s_settings_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_settings_layer));
}

static void settings_window_unload(Window *window) {
  simple_menu_layer_destroy(s_settings_layer);
  s_settings_layer = NULL;
}

static void prv_save_menu_position(void) {
  if (s_menu_layer) {
    // SimpleMenuLayer uses a flat int32_t index (not MenuIndex struct)
    s_menu_saved_section = (int)simple_menu_layer_get_selected_index(s_menu_layer);
  }
}

static void open_settings(int index, void *ctx) {
  prv_save_menu_position();
  if (!s_settings_window) {
    s_settings_window = window_create();
    window_set_window_handlers(s_settings_window, (WindowHandlers){
      .load   = settings_window_load,
      .unload = settings_window_unload,
    });
  }
  window_stack_push(s_settings_window, true);
}

// ── Rosary sub-menu ───────────────────────────────────────────────────────────
static void prv_start_rosary(MysteryType mystery, uint16_t seq_index) {
  g_state.mystery   = mystery;
  g_state.seq_index = seq_index;
  save_rosary_state();
  tracker_window_refresh();
  window_stack_push(tracker_window_get(), true);
}

static void resume_selected(int index, void *ctx) {
  MysteryType m = (MysteryType)persist_read_int(PERSIST_KEY_MYSTERY);
  uint16_t    s = (uint16_t)persist_read_int(PERSIST_KEY_SEQ_INDEX);
  prv_start_rosary(m, s);
}

static void rosary_sub_item_selected(int index, void *ctx) {
  // index into s_rosary_sub_items; skip "Resume" if present
  bool can_resume = persist_exists(PERSIST_KEY_HAS_STATE);
  int rosary_index = can_resume ? index - 1 : index;

  const MysteryType mysteries[5] = {
    MYSTERY_JOYFUL,   // Today's (index 0 after optional Resume)
    MYSTERY_JOYFUL,
    MYSTERY_SORROWFUL,
    MYSTERY_GLORIOUS,
    MYSTERY_LUMINOUS,
  };

  if (rosary_index == 0) {
    prv_start_rosary(get_smart_mystery(), 0);
  } else {
    prv_start_rosary(mysteries[rosary_index], 0);
  }
}

static void prv_build_rosary_sub_items(void) {
  bool can_resume = persist_exists(PERSIST_KEY_HAS_STATE);
  int i = 0;

  if (can_resume) {
    MysteryType m  = (MysteryType)persist_read_int(PERSIST_KEY_MYSTERY);
    int seq        = persist_read_int(PERSIST_KEY_SEQ_INDEX);
    const RosaryStep *step = &g_sequence[seq];
    const char *mystery_short[] = { "Joyful", "Sorrowful", "Glorious", "Luminous" };
    if (step->global_step == 1) {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "Introduction");
    } else if (step->global_step == 7) {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "Conclusion");
    } else {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "%s %d.%d",
               (m < MYSTERY_COUNT) ? mystery_short[m] : "?",
               (int)step->global_step - 1,
               (int)step->local_step + 1);
    }
    s_rosary_sub_items[i++] = (SimpleMenuItem){
      .title    = "Resume",
      .subtitle = s_resume_subtitle,
      .callback = resume_selected,
    };
  }

  snprintf(s_smart_subtitle, sizeof(s_smart_subtitle), "%s", get_day_mystery_label());
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = "Today's Mystery",
    .subtitle = s_smart_subtitle,
    .callback = rosary_sub_item_selected,
  };
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = "Joyful",
    .subtitle = "Mon / Sat",
    .callback = rosary_sub_item_selected,
  };
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = "Sorrowful",
    .subtitle = "Tue / Fri",
    .callback = rosary_sub_item_selected,
  };
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = "Glorious",
    .subtitle = "Wed / Sun",
    .callback = rosary_sub_item_selected,
  };
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = "Luminous",
    .subtitle = "Thursday",
    .callback = rosary_sub_item_selected,
  };

  s_rosary_sub_count = i;
}

static void rosary_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  prv_build_rosary_sub_items();
  s_rosary_sub_section[0] = (SimpleMenuSection){
    .title     = "Rosary",
    .items     = s_rosary_sub_items,
    .num_items = s_rosary_sub_count,
  };
  s_rosary_menu_layer = simple_menu_layer_create(bounds, window,
    s_rosary_sub_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_rosary_menu_layer));
}

static void rosary_window_unload(Window *window) {
  simple_menu_layer_destroy(s_rosary_menu_layer);
  s_rosary_menu_layer = NULL;
}

static void open_rosary_menu(int index, void *ctx) {
  prv_save_menu_position();
  if (!s_rosary_window) {
    s_rosary_window = window_create();
    window_set_window_handlers(s_rosary_window, (WindowHandlers){
      .load   = rosary_window_load,
      .unload = rosary_window_unload,
    });
  }
  window_stack_push(s_rosary_window, true);
}

// ── Daily Readings ────────────────────────────────────────────────────────────
// The watch sends MESSAGE_KEY_ReadingsRequest with a YYYYMMDD string.
// The phone (pkjs) fetches from Universalis and sends back
// MESSAGE_KEY_ReadingsTitle and MESSAGE_KEY_ReadingsText.
// We display the result in a simple card window.

// Reading result state — populated by AppMessage callback in main.c
#define READINGS_BUF_SIZE 2048
static char s_readings_title_buf[64];
static char s_readings_text_buf[READINGS_BUF_SIZE];
static bool s_readings_pending = false;  // waiting for phone response

// Readings card window state
static Window     *s_readings_card_window;
static TextLayer  *s_readings_card_title_layer;
static TextLayer  *s_readings_card_text_layer;
static ScrollLayer *s_readings_card_scroll;

// Public: called from main.c when AppMessage arrives with readings data
void menu_window_readings_received(const char *title, const char *text) {
  s_readings_pending = false;
  snprintf(s_readings_title_buf, sizeof(s_readings_title_buf), "%s", title ? title : "");
  snprintf(s_readings_text_buf,  sizeof(s_readings_text_buf),  "%s", text  ? text  : "");

  if (s_readings_card_title_layer)
    text_layer_set_text(s_readings_card_title_layer, s_readings_title_buf);
  if (s_readings_card_text_layer)
    text_layer_set_text(s_readings_card_text_layer, s_readings_text_buf);
}

static void readings_card_back_click(ClickRecognizerRef recognizer, void *ctx) {
  window_stack_pop(true);
}
static void readings_card_click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_BACK,   readings_card_back_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, readings_card_back_click);
}

#define READINGS_CARD_TITLE_H 24
#define READINGS_CARD_TITLE_Y 4

static void readings_card_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  int bw = bounds.size.w;
  int bh = bounds.size.h;

  window_set_background_color(window, GColorBlack);

  // Title
  s_readings_card_title_layer = text_layer_create(
    GRect(2, READINGS_CARD_TITLE_Y, bw - 4, READINGS_CARD_TITLE_H));
  text_layer_set_background_color(s_readings_card_title_layer, GColorClear);
  text_layer_set_text_color(s_readings_card_title_layer, GColorWhite);
  text_layer_set_font(s_readings_card_title_layer,
    fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_text_alignment(s_readings_card_title_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_readings_card_title_layer, GTextOverflowModeTrailingEllipsis);
  text_layer_set_text(s_readings_card_title_layer, s_readings_title_buf);
  layer_add_child(root, text_layer_get_layer(s_readings_card_title_layer));

  int scroll_y = READINGS_CARD_TITLE_Y + READINGS_CARD_TITLE_H + 2;
  int scroll_h = bh - scroll_y - 2;
  int text_w   = bw - 4;

  // Scrollable text
  s_readings_card_scroll = scroll_layer_create(GRect(2, scroll_y, text_w, scroll_h));
  layer_add_child(root, scroll_layer_get_layer(s_readings_card_scroll));

  s_readings_card_text_layer = text_layer_create(GRect(0, 0, text_w, 4000));
  text_layer_set_background_color(s_readings_card_text_layer, GColorClear);
  text_layer_set_text_color(s_readings_card_text_layer, GColorWhite);
  text_layer_set_font(s_readings_card_text_layer,
    fonts_get_system_font(FONT_KEY_GOTHIC_18));
  text_layer_set_overflow_mode(s_readings_card_text_layer, GTextOverflowModeWordWrap);
  text_layer_set_text_alignment(s_readings_card_text_layer, GTextAlignmentLeft);
  text_layer_set_text(s_readings_card_text_layer,
    s_readings_pending ? "Loading..." : s_readings_text_buf);
  scroll_layer_add_child(s_readings_card_scroll,
    text_layer_get_layer(s_readings_card_text_layer));

  // Measure and set content size
  GSize content_size = graphics_text_layout_get_content_size(
    text_layer_get_text(s_readings_card_text_layer),
    fonts_get_system_font(FONT_KEY_GOTHIC_18),
    GRect(0, 0, text_w, 4000),
    GTextOverflowModeWordWrap, GTextAlignmentLeft);
  scroll_layer_set_content_size(s_readings_card_scroll,
    GSize(text_w, content_size.h + 4));

  window_set_click_config_provider(window, readings_card_click_config);
}

static void readings_card_window_unload(Window *window) {
  text_layer_destroy(s_readings_card_title_layer);
  s_readings_card_title_layer = NULL;
  text_layer_destroy(s_readings_card_text_layer);
  s_readings_card_text_layer = NULL;
  scroll_layer_destroy(s_readings_card_scroll);
  s_readings_card_scroll = NULL;
}

// ── Send readings request to phone ────────────────────────────────────────────
// MESSAGE_KEY_ReadingsRequest is defined in package.json messageKeys
#ifndef MESSAGE_KEY_ReadingsRequest
#define MESSAGE_KEY_ReadingsRequest 10011
#endif

static void prv_request_readings(time_t date_ts) {
  // Format YYYYMMDD
  struct tm *t = localtime(&date_ts);
  char date_str[9];
  strftime(date_str, sizeof(date_str), "%Y%m%d", t);

  s_readings_pending = true;
  snprintf(s_readings_title_buf, sizeof(s_readings_title_buf), "Loading...");
  s_readings_text_buf[0] = '\0';

  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
    dict_write_cstring(iter, MESSAGE_KEY_ReadingsRequest, date_str);
    app_message_outbox_send();
  }
}

static void date_item_selected(int index, void *ctx) {
  if (index < 0 || index >= READINGS_DATE_ITEMS) return;
  prv_request_readings(s_date_times[index]);

  // Open reading card window
  if (!s_readings_card_window) {
    s_readings_card_window = window_create();
    window_set_window_handlers(s_readings_card_window, (WindowHandlers){
      .load   = readings_card_window_load,
      .unload = readings_card_window_unload,
    });
  }
  window_stack_push(s_readings_card_window, true);
}

static void readings_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  // Build 7-day date picker
  time_t now = time(NULL);
  struct tm *tm_now = localtime(&now);
  // Normalise to midnight local time
  tm_now->tm_hour = 0; tm_now->tm_min = 0; tm_now->tm_sec = 0;
  time_t today = mktime(tm_now);

  const char *day_abbr[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

  for (int i = 0; i < READINGS_DATE_ITEMS; i++) {
    time_t day_ts = today + (time_t)(i * 24 * 3600);
    s_date_times[i] = day_ts;
    struct tm *t = localtime(&day_ts);
    snprintf(s_date_labels[i], sizeof(s_date_labels[i]), "%s %d/%d/%02d",
             day_abbr[t->tm_wday],
             t->tm_mon + 1, t->tm_mday, (1900 + t->tm_year) % 100);
    s_date_items[i] = (SimpleMenuItem){
      .title    = s_date_labels[i],
      .callback = date_item_selected,
    };
  }

  s_date_section[0] = (SimpleMenuSection){
    .title     = "Daily Readings",
    .items     = s_date_items,
    .num_items = READINGS_DATE_ITEMS,
  };
  s_readings_menu_layer = simple_menu_layer_create(bounds, window,
    s_date_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_readings_menu_layer));
}

static void readings_window_unload(Window *window) {
  simple_menu_layer_destroy(s_readings_menu_layer);
  s_readings_menu_layer = NULL;
}

static void open_daily_readings(int index, void *ctx) {
  prv_save_menu_position();
  if (!s_readings_window) {
    s_readings_window = window_create();
    window_set_window_handlers(s_readings_window, (WindowHandlers){
      .load   = readings_window_load,
      .unload = readings_window_unload,
    });
  }
  window_stack_push(s_readings_window, true);
}

// ── Prayer Drawer (not on B&W platforms) ─────────────────────────────────────
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
static void drawer_item_selected(int index, void *ctx) {
  if (index < 0 || index >= s_drawer_item_count) return;
  PrayerDrawerEntry *entry = &s_drawer_entries[index];
  if (entry->is_extra) {
    reader_window_prepare_extra(entry->index);
  } else {
    reader_window_prepare(false, (PrayerType)entry->index);
  }
  window_stack_push(reader_window_get(), true);
}

static void drawer_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  s_drawer_item_count = lang_build_prayer_drawer(s_drawer_entries, DRAWER_MAX_ITEMS);
  for (int i = 0; i < s_drawer_item_count; i++) {
    s_drawer_items[i] = (SimpleMenuItem){
      .title    = s_drawer_entries[i].title,
      .callback = drawer_item_selected,
    };
  }
  s_drawer_section[0] = (SimpleMenuSection){
    .title     = lang_ui_all_rosary_prayers(),
    .items     = s_drawer_items,
    .num_items = s_drawer_item_count,
  };
  s_drawer_layer = simple_menu_layer_create(bounds, window,
    s_drawer_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_drawer_layer));
}

static void drawer_window_unload(Window *window) {
  simple_menu_layer_destroy(s_drawer_layer);
}

static void open_prayer_drawer(int index, void *ctx) {
  prv_save_menu_position();
  if (!s_drawer_window) {
    s_drawer_window = window_create();
    window_set_window_handlers(s_drawer_window, (WindowHandlers){
      .load   = drawer_window_load,
      .unload = drawer_window_unload,
    });
  }
  window_stack_push(s_drawer_window, true);
}
#endif /* !PBL_PLATFORM_APLITE && !PBL_PLATFORM_DIORITE */

// ── Main menu builder ─────────────────────────────────────────────────────────
static void prv_rebuild_menu(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  if (s_menu_layer) {
    layer_remove_from_parent(simple_menu_layer_get_layer(s_menu_layer));
    simple_menu_layer_destroy(s_menu_layer);
    s_menu_layer = NULL;
  }

  // Section 0: Rosary — single item, opens sub-menu on select
  // Subtitle shows resume state or today's mystery
  bool can_resume = persist_exists(PERSIST_KEY_HAS_STATE);
  if (can_resume) {
    MysteryType m  = (MysteryType)persist_read_int(PERSIST_KEY_MYSTERY);
    int seq        = persist_read_int(PERSIST_KEY_SEQ_INDEX);
    const RosaryStep *step = &g_sequence[seq];
    const char *mystery_short[] = { "Joyful", "Sorrowful", "Glorious", "Luminous" };
    if (step->global_step == 1) {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: Introduction");
    } else if (step->global_step == 7) {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: Conclusion");
    } else {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: %s %d.%d",
               (m < MYSTERY_COUNT) ? mystery_short[m] : "?",
               (int)step->global_step - 1,
               (int)step->local_step + 1);
    }
  } else {
    snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "%s",
             get_day_mystery_label());
  }
  s_rosary_main_items[0] = (SimpleMenuItem){
    .title    = "Rosary",
    .subtitle = s_rosary_main_subtitle,
    .callback = open_rosary_menu,
  };
  s_sections[0] = (SimpleMenuSection){
    .title     = NULL,
    .items     = s_rosary_main_items,
    .num_items = NUM_ROSARY_MAIN_ITEMS,
  };

  // Section 1: Daily Readings
  s_readings_main_items[0] = (SimpleMenuItem){
    .title    = "Daily Readings",
    .subtitle = "Universalis",
    .callback = open_daily_readings,
  };
  s_sections[1] = (SimpleMenuSection){
    .title     = NULL,
    .items     = s_readings_main_items,
    .num_items = NUM_READINGS_MAIN_ITEMS,
  };

  int next_section = 2;

#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
  // Section 2: Prayer Drawer (color only)
  s_ref_items[0] = (SimpleMenuItem){
    .title    = "Prayer Drawer",
    .subtitle = "All Rosary prayers",
    .callback = open_prayer_drawer,
  };
  s_sections[next_section++] = (SimpleMenuSection){
    .title     = NULL,
    .items     = s_ref_items,
    .num_items = NUM_REF_ITEMS,
  };
#endif

  // Last section: Settings
  s_settings_menu_items[0] = (SimpleMenuItem){
    .title    = "Settings",
    .subtitle = "Language, theme...",
    .callback = open_settings,
  };
  s_sections[next_section] = (SimpleMenuSection){
    .title     = NULL,
    .items     = s_settings_menu_items,
    .num_items = NUM_SETTINGS_MENU_ITEMS,
  };

  s_menu_layer = simple_menu_layer_create(bounds, window,
    s_sections, NUM_SECTIONS, NULL);
  // Restore position: SimpleMenuLayer uses a flat int32_t index across all sections
  if (s_menu_saved_section > 0 && s_menu_saved_section < NUM_SECTIONS) {
    simple_menu_layer_set_selected_index(s_menu_layer, s_menu_saved_section, false);
  }
  layer_add_child(root, simple_menu_layer_get_layer(s_menu_layer));
}

// ── Main Menu window ──────────────────────────────────────────────────────────
static void window_load(Window *window) {
  prv_rebuild_menu(window);
}

static void window_appear(Window *window) {
  prv_rebuild_menu(window);
}

static void window_unload(Window *window) {
  if (s_menu_layer) {
    simple_menu_layer_destroy(s_menu_layer);
    s_menu_layer = NULL;
  }
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
  if (s_drawer_window) {
    window_destroy(s_drawer_window);
    s_drawer_window = NULL;
  }
#endif
  if (s_settings_window) {
    window_destroy(s_settings_window);
    s_settings_window = NULL;
  }
  if (s_rosary_window) {
    window_destroy(s_rosary_window);
    s_rosary_window = NULL;
  }
  if (s_readings_window) {
    window_destroy(s_readings_window);
    s_readings_window = NULL;
  }
  if (s_readings_card_window) {
    window_destroy(s_readings_card_window);
    s_readings_card_window = NULL;
  }
}

// ── Public API ────────────────────────────────────────────────────────────────
void menu_window_create(void) {
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){
    .load   = window_load,
    .appear = window_appear,
    .unload = window_unload,
  });
}

void menu_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

Window *menu_window_get(void) {
  return s_window;
}
