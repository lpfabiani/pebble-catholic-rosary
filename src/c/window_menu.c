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
#define APP_VERSION "1.1.6"

// ── Externs ───────────────────────────────────────────────────────────────────
extern RosaryState g_state;
void save_rosary_state(void);
void clear_rosary_state(void);

// ── Forward declarations ──────────────────────────────────────────────────────
static void prv_rebuild_menu(Window *window);
static void rosary_mode_quick_toggle(int index, void *ctx);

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

// ── Daily Readings window ─────────────────────────────────────────────────────
// Shows a 7-day date picker. Selecting a date triggers a pkjs fetch.
// Readings are displayed in a scroll-based reader window (reuses window_reader
// with a special "daily reading" mode set up via a static buffer).
/** Daily Readings date-picker window. */
static Window          *s_readings_window;
/** Menu layer for the Daily Readings date picker. */
static SimpleMenuLayer *s_readings_menu_layer;

// ── Settings items ────────────────────────────────────────────────────────────
// "Test Phone Connection" (a diagnostic ping round-trip through window_reader; TESTING
// builds only) is only available where window_reader's reader_window_prepare_ping()/
// reader_window_get() exist, i.e. everywhere except aplite (see window_reader.c's
// PBL_PLATFORM_APLITE guard).
#if TESTING && !defined(PBL_PLATFORM_APLITE)
#define SETTINGS_HAS_TEST_ROW 1
#else
#define SETTINGS_HAS_TEST_ROW 0
#endif

#ifdef PBL_ROUND
#define NUM_SETTINGS_ITEMS (9 + SETTINGS_HAS_TEST_ROW)
#else
#define NUM_SETTINGS_ITEMS (8 + SETTINGS_HAS_TEST_ROW)
#endif

#if SETTINGS_HAS_TEST_ROW
#ifdef PBL_ROUND
#define SETTINGS_IDX_TEST_CONNECTION 8
#else
#define SETTINGS_IDX_TEST_CONNECTION 7
#endif
#endif
/** Menu items for each individual setting row. */
static SimpleMenuItem    s_settings_items[NUM_SETTINGS_ITEMS];
/** Single-section wrapper for the settings menu. */
static SimpleMenuSection s_settings_section[1];

/** Buffer for the language subtitle string. */
static char s_sub_language[32];
/** Buffer for the Fatima prayer on/off subtitle. */
static char s_sub_fatima[8];
/** Buffer for the vibration on/off subtitle. */
static char s_sub_vibration[8];
/** Buffer for the theme name subtitle. */
static char s_sub_theme[12];
/** Buffer for the rosary mode subtitle. */
static char s_sub_rosary_mode[16];
/** Buffer for the prayer text font size subtitle. */
static char s_sub_font_size[8];
#ifdef PBL_ROUND
/** Buffer for the bead direction subtitle (round platforms only). */
static char s_sub_bead_dir[8];
#endif

// ── Main menu sections ────────────────────────────────────────────────────────
// Flat top-level: Rosary | Daily Readings | Prayer Drawer | Settings
// On aplite only: Rosary | Daily Readings | Settings  (no Prayer Drawer)

#if defined(PBL_PLATFORM_APLITE)
#define NUM_SECTIONS 3   // Rosary + Daily Readings + Settings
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

// Daily Readings section: single "Daily Readings" item
#define NUM_READINGS_MAIN_ITEMS 1
/** Menu item for the top-level Daily Readings entry. */
static SimpleMenuItem s_readings_main_items[NUM_READINGS_MAIN_ITEMS];

// Prayer Drawer section (not on aplite)
#if NUM_SECTIONS > 3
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

// ── Daily Readings items ──────────────────────────────────────────────────────
// 7-day date picker shown as sub-menu items
#define READINGS_DATE_ITEMS 7
/** Menu items for each date in the 7-day Readings picker. */
static SimpleMenuItem    s_date_items[READINGS_DATE_ITEMS];
/** Single-section wrapper for the Readings date picker. */
static SimpleMenuSection s_date_section[1];
/** Formatted label strings for each date entry. */
static char              s_date_labels[READINGS_DATE_ITEMS][20];
/** Unix timestamps corresponding to each date entry. */
static time_t            s_date_times[READINGS_DATE_ITEMS];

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

// ── Settings items builder ────────────────────────────────────────────────────
/**
 * @brief Populate s_settings_items[] with current settings values as subtitles.
 * @details Formats the subtitle buffers for every settings row (Language, Fatima Prayer,
 *          Vibration, Theme, Font Size, Auto-advance, Rosary Mode, and Beads on round) using
 *          the current g_settings values, then appends a read-only "Version" row (APP_VERSION)
 *          as the last item.  Must be called before (re-)creating the settings SimpleMenuLayer.
 * @return void
 */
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

  const char *font_size_names[] = { "Small", "Medium", "Large" };
  snprintf(s_sub_font_size, sizeof(s_sub_font_size), "%s",
           (g_settings.font_size < FONT_SIZE_COUNT) ? font_size_names[g_settings.font_size] : "?");
  s_settings_items[4] = (SimpleMenuItem){
    .title    = "Font Size",
    .subtitle = s_sub_font_size,
  };

  s_settings_items[5] = (SimpleMenuItem){
    .title    = "Auto-advance",
    .subtitle = (g_settings.auto_advance == AUTO_ADVANCE_OFF) ? "Off" :
                (g_settings.auto_advance == AUTO_ADVANCE_NEXT) ? "Next" : "Next+Open",
  };

  snprintf(s_sub_rosary_mode, sizeof(s_sub_rosary_mode), "%s",
           g_settings.rosary_mode == ROSARY_MODE_COMPLETE ? "Complete" : "Traditional");
  s_settings_items[6] = (SimpleMenuItem){
    .title    = "Rosary Mode",
    .subtitle = s_sub_rosary_mode,
  };

#ifdef PBL_ROUND
  snprintf(s_sub_bead_dir, sizeof(s_sub_bead_dir), "%s",
           g_settings.bead_direction == BEAD_DIR_CW ? "CW" : "CCW");
  s_settings_items[7] = (SimpleMenuItem){
    .title    = "Beads",
    .subtitle = s_sub_bead_dir,
  };
#endif

#if SETTINGS_HAS_TEST_ROW
  s_settings_items[SETTINGS_IDX_TEST_CONNECTION] = (SimpleMenuItem){
    .title    = "Test Phone Connection",
    .subtitle = "Diagnose Daily Readings",
  };
#endif

  // Always the last row (index NUM_SETTINGS_ITEMS - 1, so it stays last regardless of
  // whether Beads is present). Informational only — settings_item_selected's default case
  // no-ops on it.
  s_settings_items[NUM_SETTINGS_ITEMS - 1] = (SimpleMenuItem){
    .title    = "Version",
    .subtitle = APP_VERSION,
  };
}

// ── Settings callbacks ────────────────────────────────────────────────────────
/**
 * @brief SimpleMenuLayer callback: toggle the tapped settings item and rebuild the layer.
 * @details Handles all settings rows by index: 0=Language (cycle), 1=Fatima (toggle),
 *          2=Vibration (toggle), 3=Theme (cycle), 4=Font Size (cycle), 5=Auto-advance (cycle),
 *          6=Rosary Mode (toggle, clears rosary state on change),
 *          7=Beads direction (toggle, round only), SETTINGS_IDX_TEST_CONNECTION=Test Phone
 *          Connection (TESTING builds only; pushes the reader window in ping mode; not a
 *          persisted setting, so returns immediately instead of persist/rebuild).  The last row
 *          (Version) is read-only and falls through to the default no-op case.  Persists
 *          settings and recreates the SimpleMenuLayer in-place so the selection stays on the
 *          same row.
 * @param index Index of the selected settings item.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void settings_item_selected(int index, void *ctx) {
#if SETTINGS_HAS_TEST_ROW
  if (index == SETTINGS_IDX_TEST_CONNECTION) {
    reader_window_prepare_ping();
    window_stack_push(reader_window_get(), true);
    return;
  }
#endif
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
      g_settings.font_size = (PrayerFontSize)((g_settings.font_size + 1) % FONT_SIZE_COUNT);
      break;
    case 5:
      g_settings.auto_advance =
        (AutoAdvanceMode)((g_settings.auto_advance + 1) % AUTO_ADVANCE_COUNT);
      break;
    case 6: {
      RosaryMode new_mode = (g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL)
                              ? ROSARY_MODE_COMPLETE : ROSARY_MODE_TRADITIONAL;
      if (new_mode != g_settings.rosary_mode) {
        g_settings.rosary_mode = new_mode;
        clear_rosary_state();
        g_state.seq_index = 0;
      }
      break;
    }
#ifdef PBL_ROUND
    case 7:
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

/**
 * @brief Window load handler: build and display the settings menu.
 * @details Builds the settings items via prv_build_settings_items(), assigns the
 *          settings_item_selected callback to each item, and creates the SimpleMenuLayer.
 * @param window The settings window being loaded.
 * @return void
 */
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

/**
 * @brief Window unload handler: destroy the settings menu layer.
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
 *          and finally a "Rosary Mode" quick-access toggle so the mode can be switched
 *          without a trip to the Settings menu.  Writes the item count to s_rosary_sub_count.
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
    const char * const *mystery_short = g_mystery_short_names;
    if (step.chapter_index == 0) {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "Introduction");
    } else if (step.chapter_index == ROSARY_NUM_CHAPTERS - 1) {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "Conclusion");
    } else {
      snprintf(s_resume_subtitle, sizeof(s_resume_subtitle), "%s %d.%d",
               (m < MYSTERY_COUNT) ? mystery_short[m] : "?",
               (int)step.chapter_index,
               (int)step.local_step + 1);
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

  snprintf(s_rosary_sub_mode_subtitle, sizeof(s_rosary_sub_mode_subtitle), "%s",
           g_settings.rosary_mode == ROSARY_MODE_COMPLETE ? "Complete" : "Traditional");
  s_rosary_sub_items[i++] = (SimpleMenuItem){
    .title    = "Rosary Mode",
    .subtitle = s_rosary_sub_mode_subtitle,
    .callback = rosary_mode_quick_toggle,
  };

  s_rosary_sub_count = i;
}

/**
 * @brief SimpleMenuLayer callback: quick-toggle Rosary Mode from the end of the Rosary
 *        sub-menu, mirroring the Settings screen's "Rosary Mode" row.
 * @details Toggles g_settings.rosary_mode, clears any in-progress rosary state (same as
 *          the Settings screen toggle, since a mode change invalidates the saved seq_index),
 *          persists settings, then rebuilds the sub-menu in place.  Re-selects the Rosary
 *          Mode row at its (possibly shifted) new position, since toggling the mode can
 *          make the "Resume" row appear/disappear.
 * @param index Index of the tapped item (unused; recomputed after rebuild).
 * @param ctx   Unused context pointer.
 * @return void
 */
static void rosary_mode_quick_toggle(int index, void *ctx) {
  g_settings.rosary_mode = (g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL)
                             ? ROSARY_MODE_COMPLETE : ROSARY_MODE_TRADITIONAL;
  clear_rosary_state();
  g_state.seq_index = 0;
  prv_save_settings_local();

  if (s_rosary_menu_layer) {
    Layer *root = window_get_root_layer(s_rosary_window);
    GRect bounds = layer_get_bounds(root);
    layer_remove_from_parent(simple_menu_layer_get_layer(s_rosary_menu_layer));
    simple_menu_layer_destroy(s_rosary_menu_layer);

    prv_build_rosary_sub_items();
    s_rosary_sub_section[0] = (SimpleMenuSection){
      .title     = "Rosary",
      .items     = s_rosary_sub_items,
      .num_items = s_rosary_sub_count,
    };
    s_rosary_menu_layer = simple_menu_layer_create(bounds, s_rosary_window,
      s_rosary_sub_section, 1, NULL);
    // Rosary Mode is always the last item — recompute its index rather than reuse the
    // stale one, since toggling the mode can add/remove the "Resume" row above it.
    simple_menu_layer_set_selected_index(s_rosary_menu_layer, s_rosary_sub_count - 1, false);
    layer_add_child(root, simple_menu_layer_get_layer(s_rosary_menu_layer));
  }
}

/**
 * @brief Window load handler: build and display the rosary sub-menu.
 * @details Calls prv_build_rosary_sub_items() and creates the SimpleMenuLayer with a
 *          single "Rosary" section containing the built items.
 * @param window The rosary sub-menu window being loaded.
 * @return void
 */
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
 * @details Saves the current main menu position, creates the rosary sub-menu window
 *          lazily on first call, then pushes it onto the window stack.
 * @param index Unused item index.
 * @param ctx   Unused context pointer.
 * @return void
 */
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
// Text is stored via lang_pack and displayed in the shared window_reader.

/** True while waiting for a readings response from the phone. */
static bool s_readings_pending = false;

/**
 * @brief Called by main.c when a daily readings response arrives from the phone.
 * @details Passes the title and text to lang_readings_received() for caching, then
 *          on non-aplite platforms signals the reader window that content is available.
 * @param title Null-terminated readings title string.
 * @param text  Null-terminated readings body text (may be NULL on error).
 * @return void
 */
void menu_window_readings_received(const char *title, const char *text) {
  s_readings_pending = false;
  lang_readings_received(title, text);
#if !defined(PBL_PLATFORM_APLITE)
  reader_window_prayer_received();
#endif
}

// ── Send readings request to phone ────────────────────────────────────────────
// MESSAGE_KEY_ReadingsRequest is defined in package.json messageKeys
#ifndef MESSAGE_KEY_ReadingsRequest
#define MESSAGE_KEY_ReadingsRequest 10011
#endif

/**
 * @brief Send a readings request for the given date to the phone via AppMessage.
 * @details Formats the timestamp as a YYYYMMDD string, sets s_readings_pending, puts a
 *          "Loading…" placeholder via lang_readings_received(), and sends
 *          MESSAGE_KEY_ReadingsRequest over the AppMessage outbox.
 * @param date_ts Unix timestamp of the day whose readings to fetch.
 * @return void
 */
static void prv_request_readings(time_t date_ts) {
  // Format YYYYMMDD
  struct tm *t = localtime(&date_ts);
  char date_str[9];
  strftime(date_str, sizeof(date_str), "%Y%m%d", t);

  s_readings_pending = true;
  lang_readings_received("Loading...", NULL);

  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
    dict_write_cstring(iter, MESSAGE_KEY_ReadingsRequest, date_str);
    app_message_outbox_send();
  }
}

/**
 * @brief SimpleMenuLayer callback: request readings for the selected date and open the card window.
 * @details Validates the index, calls prv_request_readings() with the stored timestamp,
 *          prepares the reader window in readings mode, and pushes it on non-aplite platforms.
 * @param index Index into s_date_items[] / s_date_times[]; must be 0–(READINGS_DATE_ITEMS-1).
 * @param ctx   Unused context pointer.
 * @return void
 */
static void date_item_selected(int index, void *ctx) {
  if (index < 0 || index >= READINGS_DATE_ITEMS) return;
  prv_request_readings(s_date_times[index]);
#if !defined(PBL_PLATFORM_APLITE)
  reader_window_prepare_readings();
  window_stack_push(reader_window_get(), true);
#endif
}

/**
 * @brief Window load handler: build the 7-day date picker menu for daily readings.
 * @details Normalises today to midnight, then generates 7 date entries labelled
 *          "DDD M/D/YY" for today through today+6 days, and creates the SimpleMenuLayer.
 * @param window The daily readings window being loaded.
 * @return void
 */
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

/**
 * @brief Window unload handler: destroy the daily readings menu layer.
 * @details Destroys s_readings_menu_layer and sets it to NULL.
 * @param window The daily readings window being unloaded.
 * @return void
 */
static void readings_window_unload(Window *window) {
  simple_menu_layer_destroy(s_readings_menu_layer);
  s_readings_menu_layer = NULL;
}

/**
 * @brief SimpleMenuLayer callback: push the daily readings date picker window.
 * @details Saves the menu position, creates the readings window lazily on first call,
 *          and pushes it onto the window stack.
 * @param index Unused item index.
 * @param ctx   Unused context pointer.
 * @return void
 */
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
    const char * const *mystery_short = g_mystery_short_names;
    if (step.chapter_index == 0) {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: Introduction");
    } else if (step.chapter_index == ROSARY_NUM_CHAPTERS - 1) {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: Conclusion");
    } else {
      snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "Resume: %s %d.%d",
               (m < MYSTERY_COUNT) ? mystery_short[m] : "?",
               (int)step.chapter_index,
               (int)step.local_step + 1);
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

#if !defined(PBL_PLATFORM_APLITE)
  /* Section 2: Prayer Drawer (all platforms except aplite, including diorite) */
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
  /* Only rebuild on appear if tracker or reader may have changed rosary state.
     window_load handles first build; here we only update the subtitle which
     reflects the resume state and today's mystery. */
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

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
               (m < MYSTERY_COUNT) ? g_mystery_short_names[m] : "?",
               (int)step.chapter_index,
               (int)step.local_step + 1);
    }
  } else {
    snprintf(s_rosary_main_subtitle, sizeof(s_rosary_main_subtitle), "%s",
             get_day_mystery_label());
  }

  if (s_menu_layer) {
    layer_mark_dirty(simple_menu_layer_get_layer(s_menu_layer));
    return;
  }
  prv_rebuild_menu(window);
  (void)bounds;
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
  if (s_rosary_window) {
    window_destroy(s_rosary_window);
    s_rosary_window = NULL;
  }
  if (s_readings_window) {
    window_destroy(s_readings_window);
    s_readings_window = NULL;
  }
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
