#include "window_menu.h"
#include "window_tracker.h"
#include "window_reader.h"
#include "rosary_data.h"
#include "lang_pack.h"
#include <pebble.h>
#include <stdlib.h>
#include <string.h>

// App version shown at the end of the Settings menu. The watch firmware has no automatic
// way to read package.json's "version" (unlike src/pkjs, which reads it directly via
// require()) — keep this in sync by hand whenever that field is bumped.
#define APP_VERSION "1.3.0"

// ── Externs ───────────────────────────────────────────────────────────────────
extern RosaryState g_state;
void save_rosary_state(void);
void clear_rosary_state(void);
/**
 * Forward declaration: send the watch's current settings to the phone.
 * Defined in main.c.  Called after every local settings change so the phone's Clay
 * config page — whose initial values come from its own last-saved localStorage, not a
 * live read of the watch — reflects reality the next time it's opened, instead of
 * silently reverting a watch-only change if the user hits Save without touching that
 * field.
 */
extern void app_send_settings_to_phone(void);
#if !defined(PBL_PLATFORM_APLITE)
/**
 * Forward declaration: request the batch chrome-strings blob for the current language.
 * Defined in main.c.  Called after every language change (lang_set_current() already
 * invalidated whatever was cached for the old language).
 */
extern void app_request_chrome(void);
#endif

// ── Forward declarations ──────────────────────────────────────────────────────
static void prv_rebuild_menu(Window *window);
static void category_item_selected(int index, void *ctx);
static void settings_category_selected(int index, void *ctx);
static void rosary_praying_settings_selected(int index, void *ctx);

// ── Main menu state ───────────────────────────────────────────────────────────
/** Main menu window. */
static Window          *s_window;
/** Menu layer for the main menu. */
static SimpleMenuLayer *s_menu_layer;
/** Remembered section index so position is restored when returning. */
static int              s_menu_saved_section = 0;

// ── Prayer Drawer (not on aplite) ─────────────────────────────────────────────
#if !defined(PBL_PLATFORM_APLITE)
/** Prayer Drawer window (all platforms except aplite). */
static Window          *s_drawer_window;
/** Menu layer for the Prayer Drawer. */
static SimpleMenuLayer *s_drawer_layer;
#endif

// ── Settings window ───────────────────────────────────────────────────────────
/** Settings window. */
static Window          *s_settings_window;
/** Menu layer for the Settings window. */
static SimpleMenuLayer *s_settings_layer;

// ── Rosary sub-menu window ────────────────────────────────────────────────────
/** Rosary sub-menu window (mystery/mode selection). */
static Window          *s_rosary_window;
/** Menu layer for the Rosary sub-menu. */
static SimpleMenuLayer *s_rosary_menu_layer;

// ── Daily Readings windows (not on aplite — no Reader window to show content) ─
// v1.2.0 structure: opening Daily Readings shows a menu for the selected day (today by
// default): header = the day/saint title from Universalis, one row per available
// reading, and a bottom "Day" row that opens a 7-day picker.  Selecting a reading
// fetches just that section and shows it in the shared window_reader.
#if !defined(PBL_PLATFORM_APLITE)
/** Daily Readings menu window (day header + reading rows + Day row). */
static Window          *s_readings_window;
/** Menu layer for the Daily Readings menu.  A raw MenuLayer (not SimpleMenuLayer):
 *  the header shows the day/saint title from Universalis, which routinely overflows
 *  SimpleMenuLayer's fixed single-line section header — a custom draw_header wraps it
 *  over multiple lines instead. */
static MenuLayer       *s_readings_menu_layer;
/** 7-day date-picker window (pushed from the readings menu's "Day" row). */
static Window          *s_datepick_window;
/** Menu layer for the date picker. */
static SimpleMenuLayer *s_datepick_layer;
#endif

// ── Settings items ────────────────────────────────────────────────────────────
// v1.2.0: Settings is a two-level menu mirroring the phone config's grouping.  The
// top-level Settings window shows just the three categories — Appearance, Praying,
// About — and each opens its own sub-window with that category's rows:
//   Appearance: Language (opens submenu), Theme, Text Size, Beads (round only)
//   Praying:    Auto-advance, Fatima Prayer, Vibration, Rosary Mode, Dark Praying (flag)
//   About:      Version, Test Phone Connection (TESTING builds, non-aplite only)

/** Category ids — also the row order of the top-level Settings window. */
enum {
  SETTINGS_CAT_APPEARANCE = 0,
  SETTINGS_CAT_PRAYING,
  SETTINGS_CAT_ABOUT,
  SETTINGS_CAT_COUNT,
};

#ifdef PBL_ROUND
#define SETTINGS_APPEARANCE_COUNT 4  /* Language, Theme, Text Size, Beads */
#else
#define SETTINGS_APPEARANCE_COUNT 3  /* Language, Theme, Text Size */
#endif

#if FEATURE_DARK_PRAYING
#define SETTINGS_PRAYING_COUNT 5     /* Auto-advance, Fatima, Vibration, Mode, Dark */
#else
#define SETTINGS_PRAYING_COUNT 4
#endif

// "Test Phone Connection" (a diagnostic ping round-trip through window_reader; TESTING
// builds only) is only available where window_reader's reader_window_prepare_ping()/
// reader_window_get() exist, i.e. everywhere except aplite (see window_reader.c's
// PBL_PLATFORM_APLITE guard).
#if TESTING && !defined(PBL_PLATFORM_APLITE)
#define SETTINGS_ABOUT_COUNT 2       /* Version, Test Phone Connection */
#else
#define SETTINGS_ABOUT_COUNT 1       /* Version */
#endif

/** Per-category item arrays. */
static SimpleMenuItem    s_settings_appearance_items[SETTINGS_APPEARANCE_COUNT];
static SimpleMenuItem    s_settings_praying_items[SETTINGS_PRAYING_COUNT];
static SimpleMenuItem    s_settings_about_items[SETTINGS_ABOUT_COUNT];

/** Top-level Settings rows (one per category). */
static SimpleMenuItem    s_settings_top_items[SETTINGS_CAT_COUNT];
/** Single-section wrapper for the top-level Settings window. */
static SimpleMenuSection s_settings_top_section[1];

/** Category sub-window (shared by all three categories). */
static Window          *s_setcat_window;
/** Menu layer for the category sub-window. */
static SimpleMenuLayer *s_setcat_layer;
/** Which category the sub-window is currently showing (SETTINGS_CAT_*). */
static int              s_setcat_category;
/** Single-section wrapper for the category sub-window. */
static SimpleMenuSection s_setcat_section[1];

// ── Language submenu ──────────────────────────────────────────────────────────
/** Language picker window (pushed from the Settings "Language" row). */
static Window          *s_language_window;
/** Menu layer for the language picker. */
static SimpleMenuLayer *s_language_layer;
#define LANGUAGE_MAX_ITEMS 8
/** Menu items for the language picker. */
static SimpleMenuItem    s_language_items[LANGUAGE_MAX_ITEMS];
/** Single-section wrapper for the language picker. */
static SimpleMenuSection s_language_section[1];

/** Buffer for the language subtitle string. */
static char s_sub_language[32];
/** Buffer for the Fatima prayer on/off subtitle. Sized for the longest translated
 *  On/Off word across all packs (e.g. "Desactivado"), not just the English "Off". */
static char s_sub_fatima[16];
/** Buffer for the vibration level subtitle (Off/Low/High, translated). */
static char s_sub_vibration[16];
#if FEATURE_DARK_PRAYING
/** Buffer for the dark praying on/off subtitle. */
static char s_sub_dark_praying[16];
#endif
/** Buffer for the theme name subtitle (translated). */
static char s_sub_theme[16];
/** Buffer for the rosary mode subtitle (translated). */
static char s_sub_rosary_mode[16];
/** Buffer for the prayer text font size subtitle (translated). */
static char s_sub_font_size[16];
#ifdef PBL_ROUND
/** Buffer for the bead direction subtitle (round platforms only). Not translated —
 *  CW/CCW is a niche, round-only cosmetic setting; left as a universal abbreviation. */
static char s_sub_bead_dir[8];
#endif
/** Buffer for the top-level Settings window's "About" row subtitle ("Version " +
 *  APP_VERSION — the word is translated, the version number itself is not). */
static char s_sub_about_version[24];

// ── Main menu sections ────────────────────────────────────────────────────────
// Flat top-level: Rosary | Daily Readings | Prayer Drawer | Settings
// On aplite only: Rosary | Settings  (no Reader window → no Daily Readings, and no
// Prayer Drawer)

#if defined(PBL_PLATFORM_APLITE)
#define NUM_SECTIONS 2   // Rosary + Settings
#else
#define NUM_SECTIONS 4   // Rosary + Daily Readings + Prayer Drawer + Settings
#endif
/** Top-level menu sections; exactly NUM_SECTIONS allocated. */
static SimpleMenuSection s_sections[NUM_SECTIONS];

// Rosary section: single "Rosary" item (opens sub-menu or long-press = fast start)
#define NUM_ROSARY_MAIN_ITEMS 1
/** Menu item for the top-level Rosary entry. */
static SimpleMenuItem s_rosary_main_items[NUM_ROSARY_MAIN_ITEMS];
/** Buffer for the Rosary subtitle showing today's mystery. */
static char           s_rosary_main_subtitle[40];

#if !defined(PBL_PLATFORM_APLITE)
// Daily Readings section: single "Daily Readings" item
#define NUM_READINGS_MAIN_ITEMS 1
/** Menu item for the top-level Daily Readings entry. */
static SimpleMenuItem s_readings_main_items[NUM_READINGS_MAIN_ITEMS];

// Prayer Drawer section
#define NUM_REF_ITEMS 1
/** Menu item for the top-level Prayer Drawer entry. */
static SimpleMenuItem s_ref_items[NUM_REF_ITEMS];
#endif

// Settings section
#define NUM_SETTINGS_MENU_ITEMS 1
/** Menu item for the top-level Settings entry. */
static SimpleMenuItem s_settings_menu_items[NUM_SETTINGS_MENU_ITEMS];

// ── Rosary sub-menu items ─────────────────────────────────────────────────────
#define MAX_ROSARY_SUB_ITEMS 7
/** Menu items for each Rosary sub-menu option (mysteries + resume + rosary mode). */
static SimpleMenuItem    s_rosary_sub_items[MAX_ROSARY_SUB_ITEMS];
/** Number of items populated in s_rosary_sub_items. */
static int               s_rosary_sub_count;
/** Single-section wrapper for the Rosary sub-menu. */
static SimpleMenuSection s_rosary_sub_section[1];
/** Buffer for the "smart mystery" subtitle. */
static char              s_smart_subtitle[32];
/** Buffer for the "resume" subtitle. */
static char              s_resume_subtitle[40];
/** Buffer for the Rosary Mode quick-access subtitle at the end of the Rosary sub-menu. */
static char              s_rosary_sub_mode_subtitle[16];
/** Buffers for the day-abbreviation subtitles under each mystery family row. */
static char              s_sub_days_joyful[16];
static char              s_sub_days_sorrowful[16];
static char              s_sub_days_glorious[16];
static char              s_sub_days_luminous[16];

#if !defined(PBL_PLATFORM_APLITE)
// ── Daily Readings items ──────────────────────────────────────────────────────
// 7-day date picker shown in a sub-window of the readings menu
#define READINGS_DATE_ITEMS 7
/** Menu items for each date in the 7-day Readings picker. */
static SimpleMenuItem    s_date_items[READINGS_DATE_ITEMS];
/** Single-section wrapper for the Readings date picker. */
static SimpleMenuSection s_date_section[1];
/** Formatted label strings for each date entry. */
static char              s_date_labels[READINGS_DATE_ITEMS][20];
/** Unix timestamps corresponding to each date entry. */
static time_t            s_date_times[READINGS_DATE_ITEMS];

// Readings menu state
/** Number of individual reading sections in the protocol (order matters — must match
 *  READINGS_SECTIONS in src/pkjs/index.js): 1st Reading, Psalm, 2nd Reading,
 *  Gospel Acclamation, Gospel. */
#define READINGS_SECTION_COUNT 5
/** Availability bitmask bit for section i is (1 << i). */
/** Currently selected readings date (midnight local). */
static time_t   s_readings_date_ts;
/** Availability bitmask for the selected date; -1 = unknown/loading. */
static int32_t  s_readings_avail = -1;
/** Day/saint header title received from the phone (or a loading/error message). */
static char     s_readings_day_title[64];
/** Subtitle for the Day row ("Today" or a date label). */
static char     s_readings_date_sub[20];
/** Maps each visible reading row to its protocol section id. */
static int               s_reading_row_section[READINGS_SECTION_COUNT + 1];
/** Number of visible rows (including the Day row). */
static int               s_reading_row_count;
/** One-shot timeout for the index (day+availability) request. */
static AppTimer *s_readings_index_timer;
#define READINGS_INDEX_TIMEOUT_MS 15000
#endif /* !PBL_PLATFORM_APLITE */

// ── Prayer Drawer items ───────────────────────────────────────────────────────
// Allocated on window_load, freed on window_unload — never resident in BSS.
#if !defined(PBL_PLATFORM_APLITE)
#define DRAWER_MAX_ITEMS 17
/** Heap-allocated drawer entry array; valid only while drawer window is open. */
static PrayerDrawerEntry *s_drawer_entries  = NULL;
/** Number of valid entries in s_drawer_entries. */
static int                s_drawer_item_count = 0;
/** Heap-allocated SimpleMenuItem array; valid only while drawer window is open. */
static SimpleMenuItem    *s_drawer_items    = NULL;
/** Heap-allocated section wrapper; valid only while drawer window is open. */
static SimpleMenuSection *s_drawer_section  = NULL;
#endif

// ── Settings persist helper ───────────────────────────────────────────────────
/**
 * @brief Persist current g_settings to flash storage.
 * @details Writes the full AppSettings struct to PERSIST_KEY_SETTINGS.  Called after
 *          every settings item toggle so changes survive app restarts.
 * @return void
 */
static void prv_save_settings_local(void) {
  persist_write_data(PERSIST_KEY_SETTINGS, &g_settings, sizeof(g_settings));
}

// ── Language submenu ──────────────────────────────────────────────────────────
/**
 * @brief SimpleMenuLayer callback: select a prayer language and return to Settings.
 * @details Looks up the tapped entry in the language list, applies it via
 *          lang_set_current() (which persists the choice and invalidates the
 *          downloaded-prayer cache), then pops back to the Settings menu, whose appear
 *          handler refreshes the Language subtitle.
 * @param index Index into the language list.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void language_item_selected(int index, void *ctx) {
  const LangListEntry *entry = lang_list_get(index);
  if (entry && entry->code[0]) {
    if (lang_set_current(entry->code)) {
      app_send_settings_to_phone();
#if !defined(PBL_PLATFORM_APLITE)
      app_request_chrome();
#endif
    }
  }
  window_stack_pop(true);
}

/**
 * @brief Window load handler: build the language picker list.
 * @details One row per known language (lang_list_get()), with a "Current" subtitle on
 *          the active one.
 * @param window The language picker window being loaded.
 * @return void
 */
static void language_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  int count = lang_list_count();
  if (count > LANGUAGE_MAX_ITEMS) count = LANGUAGE_MAX_ITEMS;
  int current = lang_list_find_current();

  for (int i = 0; i < count; i++) {
    const LangListEntry *e = lang_list_get(i);
    s_language_items[i] = (SimpleMenuItem){
      .title    = e ? e->name : "?",
      .subtitle = (i == current) ? "Current" : NULL,
      .callback = language_item_selected,
    };
  }
  s_language_section[0] = (SimpleMenuSection){
    .title     = "Prayer Language",
    .items     = s_language_items,
    .num_items = (uint32_t)count,
  };
  s_language_layer = simple_menu_layer_create(bounds, window, s_language_section, 1, NULL);
  simple_menu_layer_set_selected_index(s_language_layer, current, false);
  layer_add_child(root, simple_menu_layer_get_layer(s_language_layer));
}

/**
 * @brief Window unload handler: destroy the language picker menu layer.
 * @param window The language picker window being unloaded.
 * @return void
 */
static void language_window_unload(Window *window) {
  simple_menu_layer_destroy(s_language_layer);
  s_language_layer = NULL;
}

/**
 * @brief Push the language picker window (created lazily).
 * @return void
 */
static void prv_open_language_menu(void) {
  if (!s_language_window) {
    s_language_window = window_create();
    window_set_window_handlers(s_language_window, (WindowHandlers){
      .load   = language_window_load,
      .unload = language_window_unload,
    });
  }
  window_stack_push(s_language_window, true);
}

// ── Settings items builder ────────────────────────────────────────────────────
/**
 * @brief Populate the per-section settings item arrays with current values as subtitles.
 * @details Fills Appearance (Language, Theme, Text Size, Beads on round), Praying
 *          (Auto-advance, Fatima, Vibration, Rosary Mode, Dark Praying when enabled), and
 *          About (Version, plus Test Phone Connection in TESTING builds).  Must be called
 *          before (re-)creating the settings SimpleMenuLayer.
 * @return void
 */
static void prv_build_settings_items(void) {
  // — Appearance —
  int lang_idx = lang_list_find_current();
  const LangListEntry *lang_entry = lang_list_get(lang_idx);
  snprintf(s_sub_language, sizeof(s_sub_language), "%s",
           lang_entry ? lang_entry->name : "English (US)");
  s_settings_appearance_items[0] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_LANGUAGE_ROW),
    .subtitle = s_sub_language,
  };

  const char *theme_names[] = {
    lang_chrome_settings_str(CS_THEME_DARK),
    lang_chrome_settings_str(CS_THEME_LIGHT),
#ifdef PBL_COLOR
    lang_chrome_settings_str(CS_THEME_COLOR),
#endif
  };
  snprintf(s_sub_theme, sizeof(s_sub_theme), "%s",
           (g_settings.theme < THEME_COUNT) ? theme_names[g_settings.theme] : "?");
  s_settings_appearance_items[1] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_THEME_ROW),
    .subtitle = s_sub_theme,
  };

  const char *font_size_names[] = {
    lang_chrome_settings_str(CS_FONT_SMALL),
    lang_chrome_settings_str(CS_FONT_MEDIUM),
    lang_chrome_settings_str(CS_FONT_LARGE),
  };
  snprintf(s_sub_font_size, sizeof(s_sub_font_size), "%s",
           (g_settings.font_size < FONT_SIZE_COUNT) ? font_size_names[g_settings.font_size] : "?");
  s_settings_appearance_items[2] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_TEXT_SIZE_ROW),
    .subtitle = s_sub_font_size,
  };

#ifdef PBL_ROUND
  // CW/CCW intentionally left untranslated — see s_sub_bead_dir's comment.
  snprintf(s_sub_bead_dir, sizeof(s_sub_bead_dir), "%s",
           g_settings.bead_direction == BEAD_DIR_CW ? "CW" : "CCW");
  s_settings_appearance_items[3] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_BEADS_ROW),
    .subtitle = s_sub_bead_dir,
  };
#endif

  // — Praying —
  s_settings_praying_items[0] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_AUTO_ADVANCE_ROW),
    .subtitle = (g_settings.auto_advance == AUTO_ADVANCE_OFF) ? lang_chrome_settings_str(CS_VALUE_OFF) :
                (g_settings.auto_advance == AUTO_ADVANCE_NEXT) ? lang_chrome_settings_str(CS_AUTO_NEXT) :
                lang_chrome_settings_str(CS_AUTO_NEXT_OPEN),
  };

  snprintf(s_sub_fatima, sizeof(s_sub_fatima), "%s",
           g_settings.fatima_included ? lang_chrome_settings_str(CS_VALUE_ON)
                                       : lang_chrome_settings_str(CS_VALUE_OFF));
  s_settings_praying_items[1] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_FATIMA_ROW),
    .subtitle = s_sub_fatima,
  };

  snprintf(s_sub_vibration, sizeof(s_sub_vibration), "%s",
           g_settings.vibration_level == VIB_OFF ? lang_chrome_settings_str(CS_VALUE_OFF) :
           g_settings.vibration_level == VIB_LOW ? lang_chrome_settings_str(CS_VIB_LOW) :
           lang_chrome_settings_str(CS_VIB_HIGH));
  s_settings_praying_items[2] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_VIBRATION_ROW),
    .subtitle = s_sub_vibration,
  };

  snprintf(s_sub_rosary_mode, sizeof(s_sub_rosary_mode), "%s",
           g_settings.rosary_mode == ROSARY_MODE_COMPLETE ? lang_chrome_settings_str(CS_MODE_COMPLETE)
                                                           : lang_chrome_settings_str(CS_MODE_TRADITIONAL));
  s_settings_praying_items[3] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_ROSARY_MODE_ROW),
    .subtitle = s_sub_rosary_mode,
  };

#if FEATURE_DARK_PRAYING
  snprintf(s_sub_dark_praying, sizeof(s_sub_dark_praying), "%s",
           g_settings.dark_praying ? lang_chrome_settings_str(CS_VALUE_ON)
                                    : lang_chrome_settings_str(CS_VALUE_OFF));
  s_settings_praying_items[4] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_DARK_PRAYING_ROW),
    .subtitle = s_sub_dark_praying,
  };
#endif

  // — About —
  s_settings_about_items[0] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_VERSION_LABEL),
    .subtitle = APP_VERSION,
  };
#if TESTING && !defined(PBL_PLATFORM_APLITE)
  s_settings_about_items[1] = (SimpleMenuItem){
    .title    = "Test Phone Connection",
    .subtitle = "Diagnose Daily Readings",
  };
#endif

  // Assign the shared callback here (not in the layer-recreate helper) so in-place
  // rebuilds — e.g. the appear-handler subtitle refresh — never leave rows callback-less.
  for (int i = 0; i < SETTINGS_APPEARANCE_COUNT; i++) {
    s_settings_appearance_items[i].callback = category_item_selected;
  }
  for (int i = 0; i < SETTINGS_PRAYING_COUNT; i++) {
    s_settings_praying_items[i].callback = category_item_selected;
  }
  for (int i = 0; i < SETTINGS_ABOUT_COUNT; i++) {
    s_settings_about_items[i].callback = category_item_selected;
  }
}

// ── Settings category sub-window ──────────────────────────────────────────────

/**
 * @brief Return the localised title for a settings category.
 * @details A function rather than a static array — lang_chrome_settings_str()/
 *          lang_chrome_praying() aren't constant expressions, so they can't populate a
 *          static initializer.  "Praying" reuses CHROME_PRAYING (same field as the
 *          Rosary sub-menu's shortcut row) rather than a dedicated Settings string.
 * @param category SETTINGS_CAT_* id.
 * @return Title string.
 */
static const char *prv_settings_cat_title(int category) {
  switch (category) {
    case SETTINGS_CAT_PRAYING: return lang_chrome_praying();
    case SETTINGS_CAT_ABOUT:   return lang_chrome_settings_str(CS_ABOUT);
    case SETTINGS_CAT_APPEARANCE:
    default:                   return lang_chrome_settings_str(CS_APPEARANCE);
  }
}

/**
 * @brief Return the item array and count for a category.
 * @param category SETTINGS_CAT_* id.
 * @param out_count Receives the number of items.
 * @return Pointer to the category's item array.
 */
static SimpleMenuItem *prv_setcat_items(int category, uint32_t *out_count) {
  switch (category) {
    case SETTINGS_CAT_PRAYING:
      *out_count = SETTINGS_PRAYING_COUNT;
      return s_settings_praying_items;
    case SETTINGS_CAT_ABOUT:
      *out_count = SETTINGS_ABOUT_COUNT;
      return s_settings_about_items;
    case SETTINGS_CAT_APPEARANCE:
    default:
      *out_count = SETTINGS_APPEARANCE_COUNT;
      return s_settings_appearance_items;
  }
}

/**
 * @brief (Re)create the category sub-window's SimpleMenuLayer.
 * @details Builds the items (which also assigns the selection callback), fills the
 *          single section from the current s_setcat_category, destroys any existing
 *          layer, creates the new one, and restores the given selection index.
 * @param selected Row index to restore (0 = first row).
 * @return void
 */
static void prv_setcat_recreate_layer(int selected) {
  Layer *root = window_get_root_layer(s_setcat_window);
  GRect bounds = layer_get_bounds(root);

  if (s_setcat_layer) {
    layer_remove_from_parent(simple_menu_layer_get_layer(s_setcat_layer));
    simple_menu_layer_destroy(s_setcat_layer);
    s_setcat_layer = NULL;
  }

  prv_build_settings_items();

  uint32_t count = 0;
  SimpleMenuItem *items = prv_setcat_items(s_setcat_category, &count);
  s_setcat_section[0] = (SimpleMenuSection){
    .title     = prv_settings_cat_title(s_setcat_category),
    .items     = items,
    .num_items = count,
  };

  s_setcat_layer = simple_menu_layer_create(bounds, s_setcat_window,
    s_setcat_section, 1, NULL);
  if (selected > 0 && selected < (int)count) {
    simple_menu_layer_set_selected_index(s_setcat_layer, selected, false);
  }
  layer_add_child(root, simple_menu_layer_get_layer(s_setcat_layer));
}

/**
 * @brief SimpleMenuLayer callback: act on the tapped row of the current category.
 * @details Dispatches on (s_setcat_category, index).
 *          Appearance: 0=Language (opens the language submenu), 1=Theme (cycle),
 *          2=Text Size (cycle), 3=Beads (toggle, round only).
 *          Praying: 0=Auto-advance (cycle), 1=Fatima (toggle), 2=Vibration
 *          (cycle Off→Low→High), 3=Rosary Mode (toggle, clears rosary state on change),
 *          4=Dark Praying (toggle, feature-flagged).  About: 0=Version (no-op),
 *          1=Test Phone Connection (TESTING builds; pushes the reader in ping mode).
 *          Persists settings and recreates the SimpleMenuLayer in place so the selection
 *          stays on the same row.
 * @param index Row index within the category.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void category_item_selected(int index, void *ctx) {
  (void)ctx;

  if (s_setcat_category == SETTINGS_CAT_APPEARANCE) {
    switch (index) {
      case 0:
        prv_open_language_menu();
        return;  /* nothing changed yet; subtitle refreshes on window appear */
      case 1: g_settings.theme = (ColorTheme)((g_settings.theme + 1) % THEME_COUNT); break;
      case 2:
        g_settings.font_size = (PrayerFontSize)((g_settings.font_size + 1) % FONT_SIZE_COUNT);
        break;
#ifdef PBL_ROUND
      case 3:
        g_settings.bead_direction =
          (g_settings.bead_direction == BEAD_DIR_CCW) ? BEAD_DIR_CW : BEAD_DIR_CCW;
        break;
#endif
      default: break;
    }
  } else if (s_setcat_category == SETTINGS_CAT_PRAYING) {
    switch (index) {
      case 0:
        g_settings.auto_advance =
          (AutoAdvanceMode)((g_settings.auto_advance + 1) % AUTO_ADVANCE_COUNT);
        break;
      case 1: g_settings.fatima_included = !g_settings.fatima_included; break;
      case 2:
        g_settings.vibration_level =
          (VibrationLevel)((g_settings.vibration_level + 1) % VIB_LEVEL_COUNT);
        g_settings.vibration_enabled = (g_settings.vibration_level != VIB_OFF);
        // Preview: play the small-bead pulse at the newly selected level so the user
        // feels the difference right away (silent when cycling onto Off).
        tracker_vibrate_bead_preview();
        break;
      case 3: {
        RosaryMode new_mode = (g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL)
                                ? ROSARY_MODE_COMPLETE : ROSARY_MODE_TRADITIONAL;
        if (new_mode != g_settings.rosary_mode) {
          g_settings.rosary_mode = new_mode;
          clear_rosary_state();
          g_state.seq_index = 0;
        }
        break;
      }
#if FEATURE_DARK_PRAYING
      case 4: g_settings.dark_praying = !g_settings.dark_praying; break;
#endif
      default: break;
    }
  } else {
    switch (index) {
#if TESTING && !defined(PBL_PLATFORM_APLITE)
      case 1:
        reader_window_prepare_ping();
        window_stack_push(reader_window_get(), true);
        return;
#endif
      default: return;  /* Version row: read-only */
    }
  }

  prv_save_settings_local();
  app_send_settings_to_phone();
  prv_setcat_recreate_layer(index);
}

/** Category currently reflected by s_setcat_layer/s_setcat_section (-1 = none yet). */
static int s_setcat_shown_category = -1;

/**
 * @brief Window load handler: build and display the current category's menu.
 * @param window The category sub-window being loaded.
 * @return void
 */
static void setcat_window_load(Window *window) {
  (void)window;
  prv_setcat_recreate_layer(0);
  s_setcat_shown_category = s_setcat_category;
}

/**
 * @brief Window appear handler: switch category or refresh subtitles as needed.
 * @details This window is shared by all three categories (only s_setcat_category says
 *          which one is active), and is never destroyed between visits — so returning
 *          from the top-level Settings menu after picking a *different* category needs
 *          a full rebuild (the existing layer still shows the previous category's
 *          rows), not just a redraw.  When the category hasn't changed (e.g. returning
 *          from the language submenu), a light subtitle-only refresh is enough and
 *          preserves the current selection.
 * @param window The category sub-window reappearing.
 * @return void
 */
static void setcat_window_appear(Window *window) {
  (void)window;
  if (s_setcat_category != s_setcat_shown_category) {
    prv_setcat_recreate_layer(0);
    s_setcat_shown_category = s_setcat_category;
  } else if (s_setcat_layer) {
    prv_build_settings_items();
    layer_mark_dirty(simple_menu_layer_get_layer(s_setcat_layer));
  }
}

/**
 * @brief Window unload handler: destroy the category menu layer.
 * @param window The category sub-window being unloaded.
 * @return void
 */
static void setcat_window_unload(Window *window) {
  (void)window;
  simple_menu_layer_destroy(s_setcat_layer);
  s_setcat_layer = NULL;
}

// ── Settings top level (category list) ────────────────────────────────────────

/**
 * @brief SimpleMenuLayer callback: open the tapped category's sub-window.
 * @details Stores the category id (row order matches SETTINGS_CAT_*) and pushes the
 *          shared category sub-window, created lazily.
 * @param index Category row index (SETTINGS_CAT_*).
 * @param ctx   Unused context pointer.
 * @return void
 */
static void settings_category_selected(int index, void *ctx) {
  (void)ctx;
  if (index < 0 || index >= SETTINGS_CAT_COUNT) return;
  s_setcat_category = index;

  if (!s_setcat_window) {
    s_setcat_window = window_create();
    window_set_window_handlers(s_setcat_window, (WindowHandlers){
      .load   = setcat_window_load,
      .appear = setcat_window_appear,
      .unload = setcat_window_unload,
    });
  }
  window_stack_push(s_setcat_window, true);
}

/**
 * @brief (Re)write the top-level Settings menu's three category rows in place.
 * @details Extracted from the load handler so an appear-time refresh (see
 *          settings_window_appear()) can reassign fresh .title/.subtitle pointers
 *          without recreating the layer — the same "stale const char* captured at build
 *          time" hazard that affected the main menu applies here too, since this window
 *          is only ever loaded once per app session (created lazily, never destroyed
 *          until app exit) and may well be built before the chrome-strings blob for a
 *          non-English language has arrived.
 * @return void
 */
static void prv_build_settings_top_items(void) {
  s_settings_top_items[SETTINGS_CAT_APPEARANCE] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_APPEARANCE),
    .subtitle = lang_chrome_settings_str(CS_APPEARANCE_SUB),
    .callback = settings_category_selected,
  };
  s_settings_top_items[SETTINGS_CAT_PRAYING] = (SimpleMenuItem){
    .title    = lang_chrome_praying(),
    .subtitle = lang_chrome_settings_str(CS_PRAYING_SUB),
    .callback = settings_category_selected,
  };
  snprintf(s_sub_about_version, sizeof(s_sub_about_version), "%s %s",
           lang_chrome_settings_str(CS_VERSION_LABEL), APP_VERSION);
  s_settings_top_items[SETTINGS_CAT_ABOUT] = (SimpleMenuItem){
    .title    = lang_chrome_settings_str(CS_ABOUT),
    .subtitle = s_sub_about_version,
    .callback = settings_category_selected,
  };
}

/**
 * @brief Window load handler: build the top-level Settings menu (one row per category).
 * @param window The settings window being loaded.
 * @return void
 */
static void settings_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  prv_build_settings_top_items();
  s_settings_top_section[0] = (SimpleMenuSection){
    .title     = lang_chrome_settings(),
    .items     = s_settings_top_items,
    .num_items = SETTINGS_CAT_COUNT,
  };
  s_settings_layer = simple_menu_layer_create(bounds, window,
    s_settings_top_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_settings_layer));
}

/**
 * @brief Window appear handler: refresh the three category rows in place.
 * @details Rewrites .title/.subtitle via prv_build_settings_top_items() and marks the
 *          layer dirty — no need to recreate the layer itself, only the strings the
 *          existing rows point to.  See prv_build_settings_top_items()'s doc comment.
 * @param window The settings window reappearing.
 * @return void
 */
static void settings_window_appear(Window *window) {
  (void)window;
  if (!s_settings_layer) return;
  prv_build_settings_top_items();
  layer_mark_dirty(simple_menu_layer_get_layer(s_settings_layer));
}

/**
 * @brief Window unload handler: destroy the top-level settings menu layer.
 * @details Destroys s_settings_layer and sets it to NULL.  The settings window itself
 *          is destroyed by the parent menu's window_unload handler.
 * @param window The settings window being unloaded.
 * @return void
 */
static void settings_window_unload(Window *window) {
  simple_menu_layer_destroy(s_settings_layer);
  s_settings_layer = NULL;
}

/**
 * @brief Save the currently selected main menu index for restoration on reappear.
 * @details Reads the flat selection index from SimpleMenuLayer and stores it in
 *          s_menu_saved_section so prv_rebuild_menu() can restore the position when
 *          the main menu reappears after a sub-window is popped.
 * @return void
 */
static void prv_save_menu_position(void) {
  if (s_menu_layer) {
    // SimpleMenuLayer uses a flat int32_t index (not MenuIndex struct)
    s_menu_saved_section = (int)simple_menu_layer_get_selected_index(s_menu_layer);
  }
}

/**
 * @brief SimpleMenuLayer callback: push the settings window onto the stack.
 * @details Saves the current menu position, creates the settings window lazily on first
 *          call, then pushes it onto the window stack.
 * @param index Unused item index.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void open_settings(int index, void *ctx) {
  prv_save_menu_position();
  if (!s_settings_window) {
    s_settings_window = window_create();
    window_set_window_handlers(s_settings_window, (WindowHandlers){
      .load   = settings_window_load,
      .appear = settings_window_appear,
      .unload = settings_window_unload,
    });
  }
  window_stack_push(s_settings_window, true);
}

// ── Rosary sub-menu ───────────────────────────────────────────────────────────
/**
 * @brief Start (or resume) a rosary at the given mystery and sequence index.
 * @details Sets g_state, persists the new state, refreshes the tracker layers, and pushes
 *          the tracker window.  seq_index=0 starts a fresh rosary; any other value resumes
 *          from a saved position.
 * @param mystery   MysteryType to use for this rosary session.
 * @param seq_index Starting sequence index (0 = beginning of the rosary).
 * @return void
 */
static void prv_start_rosary(MysteryType mystery, uint16_t seq_index) {
  g_state.mystery   = mystery;
  g_state.seq_index = seq_index;
  save_rosary_state();
  tracker_window_refresh();
  window_stack_push(tracker_window_get(), true);
}

/**
 * @brief SimpleMenuLayer callback: resume a previously saved rosary session.
 * @details Reads the persisted mystery and seq_index from flash and calls prv_start_rosary().
 *          Only appears in the sub-menu when PERSIST_KEY_HAS_STATE exists.  Clamps both
 *          values to their valid ranges: an out-of-range mystery (e.g. leftover/corrupted
 *          flash data from an older build) makes lang_mystery_family_short() return "",
 *          which produced a garbled tracker title (just the decade number, e.g. "1") with
 *          no family name — this is a defensive guard against that, regardless of exactly
 *          how the stored value became invalid.
 * @param index Unused item index.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void resume_selected(int index, void *ctx) {
  MysteryType m = (MysteryType)persist_read_int(PERSIST_KEY_MYSTERY);
  uint16_t    s = (uint16_t)persist_read_int(PERSIST_KEY_SEQ_INDEX);
  if (m >= MYSTERY_COUNT) m = MYSTERY_JOYFUL;
  if (s >= rosary_seq_len()) s = 0;
  prv_start_rosary(m, s);
}

/**
 * @brief SimpleMenuLayer callback: start a rosary for the selected mystery choice.
 * @details Adjusts for the optional "Resume" item at index 0.  Index 0 after adjustment
 *          starts Today's Mystery (via get_smart_mystery()); indices 1–4 start Joyful,
 *          Sorrowful, Glorious, Luminous respectively, always from seq_index 0.
 * @param index Index into s_rosary_sub_items[] (accounting for optional Resume at front).
 * @param ctx   Unused context pointer.
 * @return void
 */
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

/**
 * @brief Build the rosary sub-menu items (Resume if available, then mystery choices).
 * @details Prepends a "Resume" item with a progress subtitle when a saved state exists,
 *          then appends "Today's Mystery", "Joyful", "Sorrowful", "Glorious", "Luminous",
 *          and finally a "Praying" quick-access row (current Rosary Mode as its subtitle)
 *          that opens the full Praying settings category, so the mode — and every other
 *          Praying setting — can be reached without a trip through the main Settings menu.
 *          Writes the item count to s_rosary_sub_count.
 * @return void
 */
static void prv_build_rosary_sub_items(void) {
  bool can_resume = persist_exists(PERSIST_KEY_HAS_STATE);
  int i = 0;

  if (can_resume) {
    MysteryType m  = (MysteryType)persist_read_int(PERSIST_KEY_MYSTERY);
    int seq        = persist_read_int(PERSIST_KEY_SEQ_INDEX);
    RosaryStep step;
    rosary_get_step((uint16_t)seq, &step);
    if (step.chapter_index == 0) {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "Introduction");
    } else if (step.chapter_index == ROSARY_NUM_CHAPTERS - 1) {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "Conclusion");
    } else {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "%s %d.%d",
               (m < MYSTERY_COUNT) ? lang_mystery_family_short(m) : "?",
               (int)step.chapter_index,
               (int)step.local_step + 1);
    }
    s_rosary_sub_items[i++] = (SimpleMenuItem){
      .title    = lang_ui_resume(),
      .subtitle = s_resume_subtitle,
      .callback = resume_selected,
    };
  }

  snprintf(s_smart_subtitle, sizeof(s_smart_subtitle), "%s", get_day_mystery_label());
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = lang_ui_today_mystery(),
    .subtitle = s_smart_subtitle,
    .callback = rosary_sub_item_selected,
  };
  // Day-pair subtitles built from lang_ui_day() rather than literals, so they localize
  // too. Luminous only has one day (Thursday) — previously shown as the full word
  // "Thursday" while the others used abbreviations; now abbreviated like the rest
  // ("Thu") for consistency, since lang_ui_day() only has short forms.
  snprintf(s_sub_days_joyful, sizeof(s_sub_days_joyful), "%s / %s",
           lang_ui_day(1), lang_ui_day(6));
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = lang_mystery_family_short(MYSTERY_JOYFUL),
    .subtitle = s_sub_days_joyful,
    .callback = rosary_sub_item_selected,
  };
  snprintf(s_sub_days_sorrowful, sizeof(s_sub_days_sorrowful), "%s / %s",
           lang_ui_day(2), lang_ui_day(5));
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = lang_mystery_family_short(MYSTERY_SORROWFUL),
    .subtitle = s_sub_days_sorrowful,
    .callback = rosary_sub_item_selected,
  };
  snprintf(s_sub_days_glorious, sizeof(s_sub_days_glorious), "%s / %s",
           lang_ui_day(3), lang_ui_day(0));
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = lang_mystery_family_short(MYSTERY_GLORIOUS),
    .subtitle = s_sub_days_glorious,
    .callback = rosary_sub_item_selected,
  };
  snprintf(s_sub_days_luminous, sizeof(s_sub_days_luminous), "%s", lang_ui_day(4));
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = lang_mystery_family_short(MYSTERY_LUMINOUS),
    .subtitle = s_sub_days_luminous,
    .callback = rosary_sub_item_selected,
  };

  snprintf(s_rosary_sub_mode_subtitle, sizeof(s_rosary_sub_mode_subtitle), "%s",
           g_settings.rosary_mode == ROSARY_MODE_COMPLETE ? lang_chrome_settings_str(CS_MODE_COMPLETE)
                                                           : lang_chrome_settings_str(CS_MODE_TRADITIONAL));
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = lang_chrome_praying(),
    .subtitle = s_rosary_sub_mode_subtitle,
    .callback = rosary_praying_settings_selected,
  };

  s_rosary_sub_count = i;
}

/**
 * @brief SimpleMenuLayer callback: open the Praying settings category from the Rosary
 *        sub-menu's quick-access row.
 * @details Thin wrapper around settings_category_selected() — the row index within the
 *          Rosary sub-menu isn't the category id, so it can't be wired up directly.
 * @param index Index of the tapped item (unused).
 * @param ctx   Unused context pointer.
 * @return void
 */
static void rosary_praying_settings_selected(int index, void *ctx) {
  (void)index;
  settings_category_selected(SETTINGS_CAT_PRAYING, ctx);
}

/**
 * @brief (Re)build the rosary sub-menu items and SimpleMenuLayer.
 * @details Calls prv_build_rosary_sub_items(), destroys any existing layer, creates the
 *          new one, and restores the given selection index.  Used both at load time and
 *          on every reappear, since returning from the Praying settings shortcut (which
 *          can change Rosary Mode, clearing saved state and thus the Resume row) must
 *          reflect current truth rather than the stale rows built at load time.
 * @param selected Row index to restore (clamped to the rebuilt row count).
 * @return void
 */
static void prv_rosary_sub_recreate_layer(int selected) {
  Layer *root = window_get_root_layer(s_rosary_window);
  GRect bounds = layer_get_bounds(root);

  if (s_rosary_menu_layer) {
    layer_remove_from_parent(simple_menu_layer_get_layer(s_rosary_menu_layer));
    simple_menu_layer_destroy(s_rosary_menu_layer);
    s_rosary_menu_layer = NULL;
  }

  prv_build_rosary_sub_items();
  s_rosary_sub_section[0] = (SimpleMenuSection){
    .title     = lang_ui_rosary(),
    .items     = s_rosary_sub_items,
    .num_items = s_rosary_sub_count,
  };
  s_rosary_menu_layer = simple_menu_layer_create(bounds, s_rosary_window,
    s_rosary_sub_section, 1, NULL);
  if (selected > 0 && selected < s_rosary_sub_count) {
    simple_menu_layer_set_selected_index(s_rosary_menu_layer, selected, false);
  }
  layer_add_child(root, simple_menu_layer_get_layer(s_rosary_menu_layer));
}

/**
 * @brief Window appear handler: (re)build the sub-menu so it reflects current state.
 * @details Fires on every push, including the first (there is no separate .load handler
 *          — appear alone is sufficient) and on every return from a sub-window (Praying
 *          settings can change Rosary Mode, clearing saved state and thus the Resume
 *          row). Preserves the previously selected row where possible.
 * @param window The rosary sub-menu window (re)appearing.
 * @return void
 */
static void rosary_window_appear(Window *window) {
  (void)window;
  int selected = s_rosary_menu_layer
    ? (int)simple_menu_layer_get_selected_index(s_rosary_menu_layer)
    : 0;
  prv_rosary_sub_recreate_layer(selected);
}

/**
 * @brief Window unload handler: destroy the rosary sub-menu layer.
 * @details Destroys s_rosary_menu_layer and nulls the pointer.  The window itself is
 *          destroyed by the parent menu's window_unload handler.
 * @param window The rosary sub-menu window being unloaded.
 * @return void
 */
static void rosary_window_unload(Window *window) {
  simple_menu_layer_destroy(s_rosary_menu_layer);
  s_rosary_menu_layer = NULL;
}

/**
 * @brief SimpleMenuLayer callback: push the rosary sub-menu window.
 * @details Saves the current main menu position, then — the very first time ever
 *          (persist_exists(PERSIST_KEY_SEEN_MODE_EXPLAINER) false, non-aplite only,
 *          since aplite has no Reader window) — shows the Traditional/Complete
 *          explainer instead of the sub-menu itself, marking the flag immediately so it
 *          never shows again. Dismissing it (Back/Select, standard Reader behavior)
 *          just pops back to the main menu; the user taps Rosary again to actually
 *          enter, a one-time trade-off for keeping the Reader fully self-contained.
 *          Otherwise creates the rosary sub-menu window lazily and pushes it.
 * @param index Unused item index.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void open_rosary_menu(int index, void *ctx) {
  prv_save_menu_position();
#if !defined(PBL_PLATFORM_APLITE)
  if (!persist_exists(PERSIST_KEY_SEEN_MODE_EXPLAINER)) {
    persist_write_bool(PERSIST_KEY_SEEN_MODE_EXPLAINER, true);
    reader_window_prepare_explainer();
    window_stack_push(reader_window_get(), true);
    return;
  }
#endif
  if (!s_rosary_window) {
    s_rosary_window = window_create();
    window_set_window_handlers(s_rosary_window, (WindowHandlers){
      .appear = rosary_window_appear,
      .unload = rosary_window_unload,
    });
  }
  window_stack_push(s_rosary_window, true);
}

// ── Daily Readings ────────────────────────────────────────────────────────────
// Protocol (v1.2.0):
//   Index request:   ReadingsRequest = "YYYYMMDD"            (no ReadingsSection key)
//   Index reply:     ReadingsDay = day/saint title, ReadingsAvail = bitmask (1<<section)
//   Section request: ReadingsRequest = "YYYYMMDD", ReadingsSection = 0..4
//   Section reply:   ReadingsTitle + ReadingsText (shown in the shared window_reader)
// Section order must match READINGS_SECTIONS in src/pkjs/index.js.

/**
 * @brief Called by main.c when a readings section (title+text) arrives from the phone.
 * @details Passes the title and text to lang_readings_received() for caching, then
 *          on non-aplite platforms signals the reader window that content is available.
 * @param title Null-terminated readings title string.
 * @param text  Null-terminated readings body text (may be NULL on error).
 * @return void
 */
void menu_window_readings_received(const char *title, const char *text) {
  lang_readings_received(title, text);
#if !defined(PBL_PLATFORM_APLITE)
  reader_window_prayer_received();
#endif
}

#if !defined(PBL_PLATFORM_APLITE)

static void prv_readings_rebuild_menu(void);

/**
 * @brief Format a timestamp as the YYYYMMDD string the phone expects.
 * @param ts  Timestamp of the requested day.
 * @param buf Output buffer of at least 9 bytes.
 * @return void
 */
static void prv_format_yyyymmdd(time_t ts, char *buf) {
  struct tm *t = localtime(&ts);
  strftime(buf, 9, "%Y%m%d", t);
}

/**
 * @brief Index-request timeout: show an error header if no index reply arrived.
 * @details One-shot.  No-ops if the availability is already known.  Distinguishes
 *          "Phone not connected" (Bluetooth down) from "No response from phone".
 * @param context Unused context pointer.
 * @return void
 */
static void prv_readings_index_timeout(void *context) {
  (void)context;
  s_readings_index_timer = NULL;
  if (s_readings_avail >= 0) return;

  snprintf(s_readings_day_title, sizeof(s_readings_day_title), "%s",
           bluetooth_connection_service_peek() ? "No response from phone"
                                               : "Phone not connected");
  s_readings_avail = 0;
  prv_readings_rebuild_menu();
}

/**
 * @brief Send the index request (day title + availability) for the selected date.
 * @details Sets the loading header, marks availability unknown, sends
 *          ReadingsRequest (+ PrayerLang, so pkjs knows whether to source the day from
 *          Universalis or Evangelizo — see the phone-side READINGS_SOURCES comment)
 *          without a ReadingsSection key, and starts the one-shot timeout.
 * @return void
 */
static void prv_readings_send_index_request(void) {
  char date_str[9];
  prv_format_yyyymmdd(s_readings_date_ts, date_str);

  s_readings_avail = -1;
  snprintf(s_readings_day_title, sizeof(s_readings_day_title), "Loading...");

  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
    dict_write_cstring(iter, MESSAGE_KEY_ReadingsRequest, date_str);
    dict_write_cstring(iter, MESSAGE_KEY_PrayerLang, lang_current_code());
    app_message_outbox_send();
  }

  if (s_readings_index_timer) app_timer_cancel(s_readings_index_timer);
  s_readings_index_timer =
      app_timer_register(READINGS_INDEX_TIMEOUT_MS, prv_readings_index_timeout, NULL);
}

/**
 * @brief Called by main.c when the index reply (ReadingsDay + ReadingsAvail) arrives.
 * @details Stores the day/saint header and availability bitmask, cancels the timeout,
 *          and rebuilds the readings menu if it is on screen.
 * @param day_title Day/saint title string from the phone.
 * @param avail     Availability bitmask ((1 << section id) per available reading).
 * @return void
 */
void menu_window_readings_index_received(const char *day_title, int32_t avail) {
  if (s_readings_index_timer) {
    app_timer_cancel(s_readings_index_timer);
    s_readings_index_timer = NULL;
  }
  snprintf(s_readings_day_title, sizeof(s_readings_day_title), "%s",
           (day_title && day_title[0]) ? day_title : "Daily Readings");
  s_readings_avail = (avail >= 0) ? avail : 0;
  if (s_readings_window && window_is_loaded(s_readings_window)) {
    prv_readings_rebuild_menu();
  }
}

/**
 * @brief Request one reading section and open the Reader to show it.
 * @details Puts the "Loading..." placeholder in the readings cache, sends
 *          ReadingsRequest + ReadingsSection + PrayerLang, and pushes the reader in
 *          readings mode (its own timeout/error UI covers the wait).
 * @param section Protocol section id (0..READINGS_SECTION_COUNT-1).
 * @return void
 */
static void prv_request_reading_section(int section) {
  char date_str[9];
  prv_format_yyyymmdd(s_readings_date_ts, date_str);

  lang_readings_received("Loading...", NULL);

  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
    dict_write_cstring(iter, MESSAGE_KEY_ReadingsRequest, date_str);
    dict_write_int32(iter, MESSAGE_KEY_ReadingsSection, section);
    dict_write_cstring(iter, MESSAGE_KEY_PrayerLang, lang_current_code());
    app_message_outbox_send();
  }

  reader_window_prepare_readings();
  window_stack_push(reader_window_get(), true);
}

// ── Date picker (sub-window of the readings menu) ────────────────────────────

/**
 * @brief SimpleMenuLayer callback: choose a date and return to the readings menu.
 * @details Stores the picked date and its Day-row subtitle, invalidates the
 *          availability (forcing a fresh index request on reappear), and pops back.
 * @param index Index into s_date_items[] / s_date_times[].
 * @param ctx   Unused context pointer.
 * @return void
 */
static void date_item_selected(int index, void *ctx) {
  (void)ctx;
  if (index < 0 || index >= READINGS_DATE_ITEMS) return;
  s_readings_date_ts = s_date_times[index];
  snprintf(s_readings_date_sub, sizeof(s_readings_date_sub), "%s",
           (index == 0) ? lang_chrome_today() : s_date_labels[index]);
  s_readings_avail = -1;
  window_stack_pop(true);
}

/**
 * @brief Window load handler: build the 7-day date picker menu.
 * @details Normalises today to midnight, then generates 7 date entries labelled
 *          "DDD M/D/YY" for today through today+6 days.
 * @param window The date picker window being loaded.
 * @return void
 */
static void datepick_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  time_t now = time(NULL);
  struct tm *tm_now = localtime(&now);
  tm_now->tm_hour = 0; tm_now->tm_min = 0; tm_now->tm_sec = 0;
  time_t today = mktime(tm_now);

  for (int i = 0; i < READINGS_DATE_ITEMS; i++) {
    time_t day_ts = today + (time_t)(i * 24 * 3600);
    s_date_times[i] = day_ts;
    struct tm *t = localtime(&day_ts);
    snprintf(s_date_labels[i], sizeof(s_date_labels[i]), "%s %d/%d/%02d",
             lang_ui_day(t->tm_wday),
             t->tm_mon + 1, t->tm_mday, (1900 + t->tm_year) % 100);
    s_date_items[i] = (SimpleMenuItem){
      .title    = s_date_labels[i],
      .subtitle = (i == 0) ? lang_chrome_today() : NULL,
      .callback = date_item_selected,
    };
  }

  s_date_section[0] = (SimpleMenuSection){
    .title     = lang_chrome_choose_day(),
    .items     = s_date_items,
    .num_items = READINGS_DATE_ITEMS,
  };
  s_datepick_layer = simple_menu_layer_create(bounds, window, s_date_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_datepick_layer));
}

/**
 * @brief Window unload handler: destroy the date picker menu layer.
 * @param window The date picker window being unloaded.
 * @return void
 */
static void datepick_window_unload(Window *window) {
  simple_menu_layer_destroy(s_datepick_layer);
  s_datepick_layer = NULL;
}

// ── Readings menu (header + reading rows + Day row) ──────────────────────────

/**
 * @brief SimpleMenuLayer callback: open the tapped reading, or the date picker.
 * @details The last row is always the Day row (opens the picker); every other row maps
 *          to a protocol section id via s_reading_row_section[].
 * @param index Row index within the single menu section.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void reading_row_selected(int index, void *ctx) {
  (void)ctx;
  if (index < 0 || index >= s_reading_row_count) return;

  if (index == s_reading_row_count - 1) {
    // Day row → date picker
    if (!s_datepick_window) {
      s_datepick_window = window_create();
      window_set_window_handlers(s_datepick_window, (WindowHandlers){
        .load   = datepick_window_load,
        .unload = datepick_window_unload,
      });
    }
    window_stack_push(s_datepick_window, true);
    return;
  }

  prv_request_reading_section(s_reading_row_section[index]);
}

// The readings menu is a raw MenuLayer rather than a SimpleMenuLayer: the header shows
// the day/saint title from Universalis (e.g. "Saint Bartholomew, Apostle - Feast"),
// which routinely overflows the fixed single-line SimpleMenuLayer section header.  A
// custom get_header_height/draw_header pair sizes the header to the wrapped text and
// draws it over as many lines as it needs.

/** Horizontal padding inside the header cell. */
#define READINGS_HEADER_INSET 5
/** Font used for the header (matches the system menu header style, but wrapped). */
#define READINGS_HEADER_FONT FONT_KEY_GOTHIC_14_BOLD

/** @brief MenuLayer callback: single section. */
static uint16_t readings_menu_get_num_sections(MenuLayer *ml, void *ctx) {
  (void)ml; (void)ctx;
  return 1;
}

/** @brief MenuLayer callback: current number of rows (readings + Day row). */
static uint16_t readings_menu_get_num_rows(MenuLayer *ml, uint16_t section, void *ctx) {
  (void)ml; (void)section; (void)ctx;
  return (uint16_t)s_reading_row_count;
}

/**
 * @brief MenuLayer callback: header height sized to the wrapped day/saint title.
 * @details Measures s_readings_day_title at the menu's current width with word wrap and
 *          adds vertical padding, so the header grows to two or more lines as needed.
 */
static int16_t readings_menu_get_header_height(MenuLayer *ml, uint16_t section, void *ctx) {
  (void)section; (void)ctx;
  GRect bounds = layer_get_bounds(menu_layer_get_layer(ml));
  GSize size = graphics_text_layout_get_content_size(
      s_readings_day_title, fonts_get_system_font(READINGS_HEADER_FONT),
      GRect(0, 0, bounds.size.w - 2 * READINGS_HEADER_INSET, 200),
      GTextOverflowModeWordWrap, GTextAlignmentLeft);
  return (int16_t)(size.h + 6);
}

/** @brief MenuLayer callback: draw the wrapped day/saint title as the header. */
static void readings_menu_draw_header(GContext *ctx, const Layer *cell_layer,
                                      uint16_t section, void *data) {
  (void)section; (void)data;
  GRect b = layer_get_bounds(cell_layer);
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, s_readings_day_title,
                     fonts_get_system_font(READINGS_HEADER_FONT),
                     GRect(b.origin.x + READINGS_HEADER_INSET, b.origin.y,
                           b.size.w - 2 * READINGS_HEADER_INSET, b.size.h),
                     GTextOverflowModeWordWrap,
                     PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft), NULL);
}

/** @brief MenuLayer callback: draw one row (reading label, or the Day row). */
static void readings_menu_draw_row(GContext *ctx, const Layer *cell_layer,
                                   MenuIndex *cell_index, void *data) {
  (void)data;
  int row = cell_index->row;
  if (row == s_reading_row_count - 1) {
    menu_cell_basic_draw(ctx, cell_layer, lang_chrome_choose_day(), s_readings_date_sub, NULL);
  } else if (row >= 0 && row < s_reading_row_count) {
    menu_cell_basic_draw(ctx, cell_layer,
                         lang_chrome_reading_label(s_reading_row_section[row]), NULL, NULL);
  }
}

/** @brief MenuLayer callback: forward selection to reading_row_selected(). */
static void readings_menu_select(MenuLayer *ml, MenuIndex *cell_index, void *ctx) {
  (void)ml; (void)ctx;
  reading_row_selected(cell_index->row, NULL);
}

/**
 * @brief (Re)build the readings menu row model from the current availability state.
 * @details One row per available reading (per the availability bitmask; none while
 *          loading), then the Day row.  The MenuLayer itself is persistent — it just
 *          reloads its data from the updated model (header included).
 * @return void
 */
static void prv_readings_rebuild_menu(void) {
  int n = 0;
  if (s_readings_avail > 0) {
    for (int sec = 0; sec < READINGS_SECTION_COUNT; sec++) {
      if (s_readings_avail & (1 << sec)) {
        s_reading_row_section[n++] = sec;
      }
    }
  }
  n++;  // Day row, always last
  s_reading_row_count = n;

  if (s_readings_menu_layer) {
    menu_layer_reload_data(s_readings_menu_layer);
  }
}

/**
 * @brief Window load handler: create the MenuLayer and build the initial (loading) model.
 * @details The index request itself is sent by the appear handler, which always fires
 *          right after load on push — sending from both would double-request.
 * @param window The readings menu window being loaded.
 * @return void
 */
static void readings_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  snprintf(s_readings_day_title, sizeof(s_readings_day_title), "Loading...");

  s_readings_menu_layer = menu_layer_create(bounds);
  menu_layer_set_callbacks(s_readings_menu_layer, NULL, (MenuLayerCallbacks){
    .get_num_sections  = readings_menu_get_num_sections,
    .get_num_rows      = readings_menu_get_num_rows,
    .get_header_height = readings_menu_get_header_height,
    .draw_header       = readings_menu_draw_header,
    .draw_row          = readings_menu_draw_row,
    .select_click      = readings_menu_select,
  });
  menu_layer_set_click_config_onto_window(s_readings_menu_layer, window);
  layer_add_child(root, menu_layer_get_layer(s_readings_menu_layer));

  prv_readings_rebuild_menu();
}

/**
 * @brief Window appear handler: request the index when it isn't known yet.
 * @details Fires on first push and when returning from sub-windows.  Availability is
 *          -1 on a fresh open and after date_item_selected() picked a new date — both
 *          need a fresh index request; returning from the Reader (availability known)
 *          does not.
 * @param window The readings menu window (re)appearing.
 * @return void
 */
static void readings_window_appear(Window *window) {
  (void)window;
  if (s_readings_avail < 0) {
    prv_readings_send_index_request();
    prv_readings_rebuild_menu();
  }
}

/**
 * @brief Window unload handler: destroy the readings menu layer and cancel the timeout.
 * @param window The readings menu window being unloaded.
 * @return void
 */
static void readings_window_unload(Window *window) {
  if (s_readings_index_timer) {
    app_timer_cancel(s_readings_index_timer);
    s_readings_index_timer = NULL;
  }
  menu_layer_destroy(s_readings_menu_layer);
  s_readings_menu_layer = NULL;
}

/**
 * @brief SimpleMenuLayer callback: open the Daily Readings menu for today.
 * @details Saves the menu position, resets the selection to today, and pushes the
 *          readings menu window (created lazily).
 * @param index Unused item index.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void open_daily_readings(int index, void *ctx) {
  prv_save_menu_position();

  // Default to today on every fresh open
  time_t now = time(NULL);
  struct tm *tm_now = localtime(&now);
  tm_now->tm_hour = 0; tm_now->tm_min = 0; tm_now->tm_sec = 0;
  s_readings_date_ts = mktime(tm_now);
  snprintf(s_readings_date_sub, sizeof(s_readings_date_sub), "%s", lang_chrome_today());
  s_readings_avail = -1;

  if (!s_readings_window) {
    s_readings_window = window_create();
    window_set_window_handlers(s_readings_window, (WindowHandlers){
      .load   = readings_window_load,
      .appear = readings_window_appear,
      .unload = readings_window_unload,
    });
  }
  window_stack_push(s_readings_window, true);
}
#endif /* !PBL_PLATFORM_APLITE */

// ── Prayer Drawer (not on aplite) ────────────────────────────────────────────
#if !defined(PBL_PLATFORM_APLITE)
/**
 * @brief SimpleMenuLayer callback: open the selected prayer in the reader window.
 * @details Resolves the entry at index in s_drawer_entries[]: if it is an extra prayer
 *          calls reader_window_prepare_extra(); otherwise calls reader_window_prepare()
 *          for the fixed PrayerType.  Then pushes the reader window.
 * @param index Index into s_drawer_entries[]; must be 0–(s_drawer_item_count-1).
 * @param ctx   Unused context pointer.
 * @return void
 */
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

/**
 * @brief Window load handler: build and display the prayer drawer list.
 * @details Heap-allocates s_drawer_entries, s_drawer_items, and s_drawer_section arrays
 *          (freed in drawer_window_unload).  Populates entries via lang_build_prayer_drawer()
 *          and creates the SimpleMenuLayer.  Pops the window immediately on malloc failure.
 * @param window The prayer drawer window being loaded.
 * @return void
 */
static void drawer_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  /* Allocate drawer arrays on the heap — freed in drawer_window_unload */
  s_drawer_entries = (PrayerDrawerEntry *)malloc(DRAWER_MAX_ITEMS * sizeof(PrayerDrawerEntry));
  s_drawer_items   = (SimpleMenuItem *)malloc(DRAWER_MAX_ITEMS * sizeof(SimpleMenuItem));
  s_drawer_section = (SimpleMenuSection *)malloc(sizeof(SimpleMenuSection));

  if (!s_drawer_entries || !s_drawer_items || !s_drawer_section) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "drawer_window_load: malloc failed");
    free(s_drawer_entries); s_drawer_entries = NULL;
    free(s_drawer_items);   s_drawer_items   = NULL;
    free(s_drawer_section); s_drawer_section = NULL;
    window_stack_pop(false);
    return;
  }

  s_drawer_item_count = lang_build_prayer_drawer(s_drawer_entries, DRAWER_MAX_ITEMS);
  for (int i = 0; i < s_drawer_item_count; i++) {
    s_drawer_items[i] = (SimpleMenuItem){
      .title    = s_drawer_entries[i].title,
      .callback = drawer_item_selected,
    };
  }
  *s_drawer_section = (SimpleMenuSection){
    .title     = lang_ui_all_rosary_prayers(),
    .items     = s_drawer_items,
    .num_items = s_drawer_item_count,
  };
  s_drawer_layer = simple_menu_layer_create(bounds, window, s_drawer_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_drawer_layer));
}

/**
 * @brief Window unload handler: destroy the prayer drawer menu layer and free heap arrays.
 * @details Destroys s_drawer_layer, then frees the three heap arrays allocated in
 *          drawer_window_load (s_drawer_entries, s_drawer_items, s_drawer_section).
 * @param window The prayer drawer window being unloaded.
 * @return void
 */
static void drawer_window_unload(Window *window) {
  simple_menu_layer_destroy(s_drawer_layer);
  s_drawer_layer = NULL;
  free(s_drawer_entries); s_drawer_entries = NULL;
  free(s_drawer_items);   s_drawer_items   = NULL;
  free(s_drawer_section); s_drawer_section = NULL;
  s_drawer_item_count = 0;
}

/**
 * @brief SimpleMenuLayer callback: push the prayer drawer window.
 * @details Saves the menu position, creates the drawer window lazily on first call,
 *          and pushes it onto the window stack.
 * @param index Unused item index.
 * @param ctx   Unused context pointer.
 * @return void
 */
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
#endif /* !PBL_PLATFORM_APLITE */

// ── Main menu builder ─────────────────────────────────────────────────────────
/**
 * @brief Destroy and recreate the main SimpleMenuLayer with current state.
 * @details Removes and destroys the existing s_menu_layer if present, then rebuilds all
 *          sections (Rosary, Daily Readings, Prayer Drawer on non-aplite, Settings) with
 *          current resume/mystery subtitles, and restores the saved selection index.
 * @param window The main menu window.
 * @return void
 */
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
    RosaryStep step;
    rosary_get_step((uint16_t)seq, &step);
    if (step.chapter_index == 0) {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: Introduction");
    } else if (step.chapter_index == ROSARY_NUM_CHAPTERS - 1) {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: Conclusion");
    } else {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: %s %d.%d",
               (m < MYSTERY_COUNT) ? lang_mystery_family_short(m) : "?",
               (int)step.chapter_index,
               (int)step.local_step + 1);
    }
  } else {
    snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "%s",
             get_day_mystery_label());
  }
  s_rosary_main_items[0] = (SimpleMenuItem){
    .title    = lang_ui_rosary(),
    .subtitle = s_rosary_main_subtitle,
    .callback = open_rosary_menu,
  };
  s_sections[0] = (SimpleMenuSection){
    .title     = NULL,
    .items     = s_rosary_main_items,
    .num_items = NUM_ROSARY_MAIN_ITEMS,
  };

  int next_section = 1;

#if !defined(PBL_PLATFORM_APLITE)
  // Section 1: Daily Readings (not on aplite — no Reader window to display content)
  s_readings_main_items[0] = (SimpleMenuItem){
    .title    = lang_chrome_daily_readings(),
    .subtitle = "",
    .callback = open_daily_readings,
  };
  s_sections[next_section++] = (SimpleMenuSection){
    .title     = NULL,
    .items     = s_readings_main_items,
    .num_items = NUM_READINGS_MAIN_ITEMS,
  };

  /* Section 2: Prayer Drawer (all platforms except aplite, including diorite) */
  s_ref_items[0] = (SimpleMenuItem){
    .title    = lang_ui_prayer_drawer(),
    .subtitle = lang_ui_all_rosary_prayers(),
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
    .title    = lang_chrome_settings(),
    .subtitle = lang_chrome_settings_str(CS_APPEARANCE_SUB),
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
/**
 * @brief Window load handler: perform the first build of the main menu.
 * @details Delegates entirely to prv_rebuild_menu().
 * @param window The main menu window being loaded.
 * @return void
 */
static void window_load(Window *window) {
  prv_rebuild_menu(window);
}

/**
 * @brief Window appear handler: update the Rosary subtitle and mark the menu layer dirty.
 * @details Refreshes the resume/mystery subtitle string in s_rosary_main_subtitle without
 *          rebuilding the full menu, then marks the layer dirty for redraw.  Falls back to
 *          prv_rebuild_menu() if s_menu_layer was destroyed while hidden.
 * @param window The main menu window reappearing.
 * @return void
 */
static void window_appear(Window *window) {
  /* Always a full rebuild, never just layer_mark_dirty(): SimpleMenuItem holds
     .title/.subtitle as `const char *`, so the strings shown are whatever
     lang_ui()/lang_chrome_*() returned when the rows were last built. Marking dirty
     re-renders those same stale pointers — which kept the menu in English forever once
     it had been built before the chrome-strings blob arrived. prv_rebuild_menu() also
     recomputes the Rosary row's resume/today subtitle, so this covers the returning-
     from-tracker case that used to be handled by hand here. */
  prv_rebuild_menu(window);
}

/**
 * @brief Window unload handler: destroy all menu layers and child windows.
 * @details Destroys s_menu_layer plus all lazily-created child windows: drawer, settings,
 *          rosary sub-menu, and readings windows.  Sets all pointers to NULL.
 * @param window The main menu window being unloaded.
 * @return void
 */
static void window_unload(Window *window) {
  if (s_menu_layer) {
    simple_menu_layer_destroy(s_menu_layer);
    s_menu_layer = NULL;
  }
#if !defined(PBL_PLATFORM_APLITE)
  if (s_drawer_window) {
    window_destroy(s_drawer_window);
    s_drawer_window = NULL;
  }
#endif
  if (s_settings_window) {
    window_destroy(s_settings_window);
    s_settings_window = NULL;
  }
  if (s_setcat_window) {
    window_destroy(s_setcat_window);
    s_setcat_window = NULL;
  }
  if (s_language_window) {
    window_destroy(s_language_window);
    s_language_window = NULL;
  }
  if (s_rosary_window) {
    window_destroy(s_rosary_window);
    s_rosary_window = NULL;
  }
#if !defined(PBL_PLATFORM_APLITE)
  if (s_readings_window) {
    window_destroy(s_readings_window);
    s_readings_window = NULL;
  }
  if (s_datepick_window) {
    window_destroy(s_datepick_window);
    s_datepick_window = NULL;
  }
#endif
}

// ── Public API ────────────────────────────────────────────────────────────────
/**
 * @brief Create the main menu window and register its handlers.
 * @details Creates the Pebble Window with load, appear, and unload handlers.
 *          Does not push the window; caller must do that via menu_window_get().
 * @return void
 */
void menu_window_create(void) {
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){
    .load   = window_load,
    .appear = window_appear,
    .unload = window_unload,
  });
}

/**
 * @brief Destroy the main menu window and free its resources.
 * @details Destroys the window if it exists and sets the pointer to NULL.
 *          Safe to call even if the window was never created.
 * @return void
 */
void menu_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

/**
 * @brief Return the main menu Window pointer.
 * @details Valid between menu_window_create() and menu_window_destroy().
 * @return Pointer to the main menu Window, or NULL if not yet created.
 */
Window *menu_window_get(void) {
  return s_window;
}

/**
 * @brief Rebuild every currently-loaded menu window's rows in place.
 * @details See menu_window_refresh()'s doc comment in window_menu.h for why a rebuild
 *          (rather than layer_mark_dirty()) is what's needed.  Covers the main menu, and
 *          — since a ChromeResponse can land while the user is already sitting on
 *          Settings (most likely right after picking a language that's never been used
 *          before, so nothing was available to restore from persist) — the top-level
 *          Settings window and its category sub-window too; those windows only rebuild
 *          on their own .appear otherwise, which doesn't fire for a window that's
 *          already topmost when the response arrives.  Each check no-ops when that
 *          particular window isn't currently loaded.
 * @return void
 */
void menu_window_refresh(void) {
  if (s_window && window_is_loaded(s_window)) {
    prv_rebuild_menu(s_window);
  }
  if (s_settings_layer) {
    prv_build_settings_top_items();
    layer_mark_dirty(simple_menu_layer_get_layer(s_settings_layer));
  }
  if (s_setcat_layer) {
    prv_build_settings_items();
    layer_mark_dirty(simple_menu_layer_get_layer(s_setcat_layer));
  }
}
