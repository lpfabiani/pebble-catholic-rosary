#include "window_tracker.h"
#include "window_reader.h"
#include "window_base.h"
#include "rosary_data.h"
#include "lang_pack.h"
#include "theme.h"
#include <pebble.h>
#include <string.h>

// ── State ─────────────────────────────────────────────────────────────────────
/** Main tracker window. */
static Window    *s_window;
/** Text layer displaying the current prayer name. */
static TextLayer *s_prayer_name_layer;
/** Text layer displaying the bead/repetition counter. */
static TextLayer *s_counter_layer;
/** Text layer displaying the mystery subtitle. */
static TextLayer *s_subtitle_layer;

// ── Completion screen ─────────────────────────────────────────────────────────
/** Window shown when the full Rosary sequence is complete. */
static Window    *s_complete_window;
/** Label shown on the completion screen. */
static TextLayer *s_complete_label;

// ── Jump-to menu ──────────────────────────────────────────────────────────────
/** Window containing the jump-to-mystery menu. */
static Window          *s_jump_window;
/** Menu layer for the jump-to-mystery menu. */
static SimpleMenuLayer *s_jump_layer;
#define JUMP_ITEMS 7
/** Menu items for each jumpable mystery/step. */
static SimpleMenuItem    s_jump_items[JUMP_ITEMS];
/** Single-section wrapper for the jump menu. */
static SimpleMenuSection s_jump_section[1];

/** Buffer for the formatted bead counter string (e.g., "3 / 10"). */
static char s_counter_buf[16];
/** Buffer for the formatted header/title string shown in the jump menu. */
static char s_header_buf[48];

extern RosaryState g_state;

void save_rosary_state(void);
void clear_rosary_state(void);

// ── helpers: find seq_index for each jump target ──────────────────────────────

/** @brief Lookup table: chapter_index (0–6) → first seq_index for that chapter.
 *  Initialized by prv_init_step_lut() at window create time. */
static uint8_t s_step_lut[ROSARY_NUM_CHAPTERS] = {0};

/**
 * @brief Rebuild the chapter-to-seq_index lookup table respecting the current rosary_mode.
 * @details Walks the entire sequence once via rosary_get_step() and records the first
 *          seq_index at which each chapter_index is first encountered.  Must be called
 *          after rosary_mode changes (e.g. on window_appear) so the jump menu targets
 *          remain correct for both Traditional and Complete modes.
 * @return void
 */
static void prv_init_step_lut(void) {
  // Walk the sequence once using rosary_get_step to respect rosary_mode.
  // s_step_lut[ch] = first seq_index of chapter ch.
  uint16_t seq_len = rosary_seq_len();
  uint8_t prev_ch = 0xFF;
  for (uint16_t i = 0; i < seq_len; i++) {
    RosaryStep step;
    rosary_get_step(i, &step);
    if (step.chapter_index != prev_ch) {
      s_step_lut[step.chapter_index] = (uint8_t)i;
      prev_ch = step.chapter_index;
    }
  }
}

/**
 * @brief Return the first seq_index for the given chapter, clamped to 0 on out-of-range.
 * @details Reads from s_step_lut[], which must have been populated by prv_init_step_lut().
 * @param ch Chapter index 0–(ROSARY_NUM_CHAPTERS-1).
 * @return First seq_index of the chapter, or 0 if ch is out of range.
 */
static int prv_seq_for_chapter(int ch) {
  if (ch < 0 || ch >= ROSARY_NUM_CHAPTERS) return 0;
  return (int)s_step_lut[ch];
}

// ── Content update ────────────────────────────────────────────────────────────
/**
 * @brief Compose the title bar header string from the current rosary step and update it.
 * @details For decade chapters the header is "FamilyShort N" (e.g. "Joyful 3").
 *          For the intro it shows the localised "Introduction" label, and for the
 *          conclusion it shows the localised "Conclusion" label.
 * @return void
 */
static void prv_update_header(void) {
  RosaryStep step;
  rosary_get_step(g_state.seq_index, &step);
  if (step.mystery_index != NO_MYSTERY) {
    snprintf(s_header_buf, sizeof(s_header_buf), "%s %d",
             lang_mystery_family_short(g_state.mystery),
             (int)step.mystery_index + 1);
  } else {
    snprintf(s_header_buf, sizeof(s_header_buf), "%s",
             step.chapter_index == 0
               ? lang_ui_introduction()
               : lang_ui_conclusion());
  }
  window_base_set_title(s_header_buf);
}

/**
 * @brief Update prayer name, counter, and subtitle text layers to reflect the current step.
 * @details For PRAYER_ANNOUNCE_MYSTERY shows the mystery name and a reflection prompt.
 *          For PRAYER_HAIL_MARY shows the title plus an "N / M" hail-mary counter.
 *          For all other prayers shows the title alone.  In Traditional mode the cross
 *          bead subtitle hints the Apostles' Creed.
 * @return void
 */
static void update_content(void) {
  prv_update_header();
  RosaryStep step;
  rosary_get_step(g_state.seq_index, &step);

  if (step.prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
    text_layer_set_text(s_prayer_name_layer,
      lang_mystery_name(g_state.mystery, step.mystery_index));
    text_layer_set_text(s_counter_layer, "");
    if (s_subtitle_layer)
      text_layer_set_text(s_subtitle_layer, lang_ui_pause_reflection());
  } else if (step.hail_mary_count > 0) {
    text_layer_set_text(s_prayer_name_layer,
      lang_prayer_title(step.prayer_type));
    snprintf(s_counter_buf, sizeof(s_counter_buf),
             "%d / %d", step.hail_mary_count, step.hail_mary_total);
    text_layer_set_text(s_counter_layer, s_counter_buf);
    if (s_subtitle_layer) text_layer_set_text(s_subtitle_layer, "");
  } else {
    text_layer_set_text(s_prayer_name_layer,
      lang_prayer_title(step.prayer_type));
    text_layer_set_text(s_counter_layer, "");
    if (s_subtitle_layer) {
      // In Traditional mode, when the next step has no physical bead, show its
      // name as a subtitle so the user knows what to pray before advancing.
      const char *sub = "";
      if (g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL &&
          step.next_bead_type == BEAD_NONE) {
        uint16_t next_idx = g_state.seq_index + 1;
        if (next_idx < rosary_seq_len()) {
          RosaryStep next_step;
          rosary_get_step(next_idx, &next_step);
          sub = lang_prayer_title(next_step.prayer_type);
        }
      }
      text_layer_set_text(s_subtitle_layer, sub);
    }
  }
}

// ── Refresh ───────────────────────────────────────────────────────────────────
/**
 * @brief Refresh all text and bead tracker layers with the current rosary state.
 * @return void
 */
static void prv_refresh_layers(void) {
  update_content();
  window_base_refresh();
}

// ── Completion screen ─────────────────────────────────────────────────────────
/**
 * @brief Pop all windows to return to the main menu after rosary completion.
 * @return void
 */
static void prv_go_to_main_menu(void) {
  window_stack_pop_all(true);
}

/**
 * @brief Click handler: return to the main menu from the completion screen.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void complete_select_or_down(ClickRecognizerRef recognizer, void *ctx) {
  prv_go_to_main_menu();
}

/**
 * @brief Click config provider for the completion screen.
 * @param ctx Unused context pointer.
 * @return void
 */
static void complete_click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_SELECT, complete_select_or_down);
  window_single_click_subscribe(BUTTON_ID_DOWN,   complete_select_or_down);
  window_single_click_subscribe(BUTTON_ID_BACK,   complete_select_or_down);
}

/**
 * @brief Window load handler: display the "Rosary complete" screen.
 * @param window The completion window being loaded.
 * @return void
 */
static void complete_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  window_set_background_color(window, GColorBlack);

  s_complete_label = text_layer_create(bounds);
  text_layer_set_background_color(s_complete_label, GColorClear);
  text_layer_set_text_color(s_complete_label, GColorWhite);
  text_layer_set_font(s_complete_label,
    fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));
  text_layer_set_text_alignment(s_complete_label, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_complete_label, GTextOverflowModeWordWrap);
  text_layer_set_text(s_complete_label,
    "\n\n\nRosary complete\n\nGlory be to God");
  layer_add_child(root, text_layer_get_layer(s_complete_label));

  window_set_click_config_provider(window, complete_click_config);
}

/**
 * @brief Window unload handler: destroy the completion screen and its window.
 * @param window The completion window being unloaded.
 * @return void
 */
static void complete_window_unload(Window *window) {
  text_layer_destroy(s_complete_label);
  s_complete_label = NULL;
  window_destroy(s_complete_window);
  s_complete_window = NULL;
}

/**
 * @brief Clear the saved rosary state and push the completion screen.
 * @return void
 */
static void prv_show_complete(void) {
  clear_rosary_state();
  if (!s_complete_window) {
    s_complete_window = window_create();
    window_set_window_handlers(s_complete_window, (WindowHandlers){
      .load   = complete_window_load,
      .unload = complete_window_unload,
    });
  }
  window_stack_push(s_complete_window, true);
}

// ── Jump-to menu ──────────────────────────────────────────────────────────────
/**
 * @brief SimpleMenuLayer callback: jump to the selected rosary section.
 * @param index Index into the jump menu items.
 * @param ctx   Unused context pointer.
 * @return void
 */
static void jump_item_selected(int index, void *ctx) {
  // menu index 0=intro(ch0), 1–5=decades(ch1–5), 6=conclusion(ch6)
  int ch = (index == 6) ? 6 : index;
  g_state.seq_index = (uint16_t)prv_seq_for_chapter(ch);
  save_rosary_state();
  window_stack_pop(true);
  prv_refresh_layers();
}

/**
 * @brief Window load handler: build the jump-to section menu.
 * @param window The jump window being loaded.
 * @return void
 */
static void jump_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  const char * const *mystery_short = g_mystery_short_names;
  const char *fam = (g_state.mystery < MYSTERY_COUNT)
                      ? mystery_short[g_state.mystery] : "Mystery";

  static char s_mystery_titles[5][24];
  for (int m = 0; m < 5; m++) {
    snprintf(s_mystery_titles[m], sizeof(s_mystery_titles[m]),
             "%s %d", fam, m + 1);
  }

  s_jump_items[0] = (SimpleMenuItem){ .title = "Introduction",       .callback = jump_item_selected };
  s_jump_items[1] = (SimpleMenuItem){ .title = s_mystery_titles[0],  .callback = jump_item_selected };
  s_jump_items[2] = (SimpleMenuItem){ .title = s_mystery_titles[1],  .callback = jump_item_selected };
  s_jump_items[3] = (SimpleMenuItem){ .title = s_mystery_titles[2],  .callback = jump_item_selected };
  s_jump_items[4] = (SimpleMenuItem){ .title = s_mystery_titles[3],  .callback = jump_item_selected };
  s_jump_items[5] = (SimpleMenuItem){ .title = s_mystery_titles[4],  .callback = jump_item_selected };
  s_jump_items[6] = (SimpleMenuItem){ .title = "Closing",            .callback = jump_item_selected };

  s_jump_section[0] = (SimpleMenuSection){
    .title     = "Jump to",
    .items     = s_jump_items,
    .num_items = JUMP_ITEMS,
  };
  s_jump_layer = simple_menu_layer_create(bounds, window, s_jump_section, 1, NULL);
  layer_add_child(root, simple_menu_layer_get_layer(s_jump_layer));
}

/**
 * @brief Window unload handler: destroy the jump menu layer and window.
 * @param window The jump window being unloaded.
 * @return void
 */
static void jump_window_unload(Window *window) {
  simple_menu_layer_destroy(s_jump_layer);
  s_jump_layer = NULL;
  window_destroy(s_jump_window);
  s_jump_window = NULL;
}

/**
 * @brief Create (if needed) and push the jump-to section menu window.
 * @return void
 */
static void prv_show_jump_menu(void) {
  if (!s_jump_window) {
    s_jump_window = window_create();
    window_set_window_handlers(s_jump_window, (WindowHandlers){
      .load   = jump_window_load,
      .unload = jump_window_unload,
    });
  }
  window_stack_push(s_jump_window, true);
}

// ── Button handlers ───────────────────────────────────────────────────────────
/**
 * @brief Return true if the step at seq_index should be skipped in the tracker.
 * @details In Traditional mode, BEAD_NONE steps have no physical bead and are shown
 *          only as subtitles; the tracker advances past them automatically.
 *          PRAYER_FATIMA is also skipped when fatima_included is false.
 * @param idx Sequence index to test.
 * @return true if the step should be skipped.
 */
static bool prv_should_skip(uint16_t idx) {
  RosaryStep step;
  rosary_get_step(idx, &step);
  if (g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL &&
      step.bead_type == BEAD_NONE) return true;
  if (!g_settings.fatima_included &&
      step.prayer_type == PRAYER_FATIMA) return true;
  return false;
}

/**
 * @brief Advance the rosary sequence index by one bead step.
 * @details Increments g_state.seq_index, then keeps incrementing while the
 *          resulting step should be skipped (BEAD_NONE in Traditional mode,
 *          or Fatima when disabled), stopping before the last step.
 * @return void
 */
static void advance_seq_index(void) {
  uint16_t seq_len = rosary_seq_len();
  if (g_state.seq_index < seq_len - 1) {
    g_state.seq_index++;
    while (g_state.seq_index < seq_len - 1 &&
           prv_should_skip(g_state.seq_index)) {
      g_state.seq_index++;
    }
  }
}

/**
 * @brief Return true if the step at idx should be skipped while reading in the Reader window.
 * @details Unlike prv_should_skip(), this ignores rosary_mode entirely — Traditional mode
 *          only changes how many button presses the Tracker needs per bead, not which
 *          prayers get their own Reader screen.  Only PRAYER_FATIMA is skipped, and only
 *          when fatima_included is false, matching the Tracker's own content preference.
 * @param idx Sequence index to test.
 * @return true if the step should be skipped while auto-advancing through Reader screens.
 */
static bool prv_should_skip_reading(uint16_t idx) {
  RosaryStep step;
  rosary_get_step(idx, &step);
  return (!g_settings.fatima_included && step.prayer_type == PRAYER_FATIMA);
}

/**
 * @brief Advance the rosary sequence index by exactly one prayer, for Reader auto-advance.
 * @details Mode-independent counterpart to advance_seq_index(): always steps to the next
 *          individual prayer (Apostles' Creed, Our Father, Glory Be, etc. all get their own
 *          step) regardless of rosary_mode, only skipping Fatima when disabled.  Used by
 *          tracker_advance_reading() so the Reader shows every reading in both modes, while
 *          the Tracker's own Up/Down buttons keep the "one push per bead" behavior of
 *          advance_seq_index()/retreat_seq_index() unchanged.
 * @return void
 */
static void advance_seq_index_reading(void) {
  uint16_t seq_len = rosary_seq_len();
  if (g_state.seq_index < seq_len - 1) {
    g_state.seq_index++;
    while (g_state.seq_index < seq_len - 1 &&
           prv_should_skip_reading(g_state.seq_index)) {
      g_state.seq_index++;
    }
  }
}

/**
 * @brief Retreat the rosary sequence index by one bead step.
 * @details Decrements g_state.seq_index, then keeps decrementing while the
 *          resulting step should be skipped (BEAD_NONE in Traditional mode,
 *          or Fatima when disabled), stopping at index 0.
 * @return void
 */
static void retreat_seq_index(void) {
  if (g_state.seq_index > 0) {
    g_state.seq_index--;
    while (g_state.seq_index > 0 &&
           prv_should_skip(g_state.seq_index)) {
      g_state.seq_index--;
    }
  }
}

/**
 * @brief Down button click handler: advance to the next bead or show completion screen.
 * @details If already at the last step, pushes the completion window.  Otherwise calls
 *          advance_seq_index(), refreshes layers, and persists state.  Vibration only
 *          fires when the destination step is an actual physical bead (bead_type !=
 *          BEAD_NONE), matching a real rosary where the fingers only move when advancing
 *          to a new bead.  Double pulse on BEAD_BIG/BEAD_CROSS beads (Announce Mystery,
 *          Our Father in the Intro, Hail Holy Queen, the Cross) and on the last Hail Mary
 *          of a section; short pulse on any other Hail Mary bead; silent on BEAD_NONE
 *          steps (Apostles' Creed, Our Father in a decade, Glory Be, Fatima, Closing
 *          Dialogue, Litany) since those share the previous bead rather than reaching a
 *          new one.  Applies identically in Traditional and Complete mode.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void down_click(ClickRecognizerRef recognizer, void *ctx) {
  if (g_state.seq_index >= rosary_seq_len() - 1) {
    prv_show_complete();
    return;
  }
  advance_seq_index();
  prv_refresh_layers();
  save_rosary_state();

  if (g_settings.vibration_enabled) {
    RosaryStep step;
    rosary_get_step(g_state.seq_index, &step);
    bool is_last_hm = (step.prayer_type == PRAYER_HAIL_MARY &&
                       step.hail_mary_count == step.hail_mary_total);
    if (step.bead_type == BEAD_BIG || step.bead_type == BEAD_CROSS || is_last_hm) {
      vibes_double_pulse();
    } else if (step.bead_type == BEAD_SMALL) {
      vibes_short_pulse();
    }
    // BEAD_NONE steps: no new bead reached — silent
  }
}

/**
 * @brief Up button click handler: retreat to the previous bead.
 * @details Calls retreat_seq_index(), refreshes all layers, and persists state.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void up_click(ClickRecognizerRef recognizer, void *ctx) {
  retreat_seq_index();
  prv_refresh_layers();
  save_rosary_state();
}

/**
 * @brief Up button long-press handler: jump to the start of the current section.
 * @details Rewinds g_state.seq_index to (seq_index - local_step), placing the user at
 *          local_step 0 of the current chapter.  Refreshes layers and persists state.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void up_long_click(ClickRecognizerRef recognizer, void *ctx) {
  RosaryStep step;
  rosary_get_step(g_state.seq_index, &step);
  int first = (int)g_state.seq_index - (int)step.local_step;
  if (first < 0) first = 0;
  g_state.seq_index = (uint16_t)first;
  prv_refresh_layers();
  save_rosary_state();
}

// ── Not-supported overlay (aplite only) ───────────────────────────────────────

#if defined(PBL_PLATFORM_APLITE)
/** Temporary "not supported" window shown on aplite when select is pressed. */
static Window    *s_ns_window;
/** Text label for the "not supported" window. */
static TextLayer *s_ns_label;

/**
 * @brief Window load handler: show the "not supported" message.
 * @param window The not-supported window being loaded.
 */
static void ns_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  window_set_background_color(window, GColorBlack);
  s_ns_label = text_layer_create(bounds);
  text_layer_set_background_color(s_ns_label, GColorClear);
  text_layer_set_text_color(s_ns_label, GColorWhite);
  text_layer_set_font(s_ns_label, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_text_alignment(s_ns_label, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_ns_label, GTextOverflowModeWordWrap);
  text_layer_set_text(s_ns_label, "\n\nNot supported\nin Original\nPebble");
  layer_add_child(root, text_layer_get_layer(s_ns_label));
}

/**
 * @brief Window unload handler: destroy the "not supported" layers.
 * @param window The not-supported window being unloaded.
 */
static void ns_window_unload(Window *window) {
  text_layer_destroy(s_ns_label);
  s_ns_label = NULL;
  window_destroy(s_ns_window);
  s_ns_window = NULL;
}

/**
 * @brief Click handler: pop the "not supported" window on any button press.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 */
static void ns_any_click(ClickRecognizerRef recognizer, void *ctx) {
  window_stack_pop(true);
}

/**
 * @brief Click config provider for the "not supported" window.
 * @param ctx Unused context pointer.
 */
static void ns_click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_UP,     ns_any_click);
  window_single_click_subscribe(BUTTON_ID_DOWN,   ns_any_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, ns_any_click);
  window_single_click_subscribe(BUTTON_ID_BACK,   ns_any_click);
}

/**
 * @brief Create and push the "Not supported in Original Pebble" overlay window.
 */
static void prv_show_not_supported(void) {
  s_ns_window = window_create();
  window_set_window_handlers(s_ns_window, (WindowHandlers){
    .load   = ns_window_load,
    .unload = ns_window_unload,
  });
  window_set_click_config_provider(s_ns_window, ns_click_config);
  window_stack_push(s_ns_window, true);
}
#endif /* PBL_PLATFORM_APLITE */

/**
 * @brief Select button click handler: open the reader for the current prayer.
 * @details On aplite, shows a brief "not supported" overlay instead of the Reader.
 *          On all other platforms (including diorite), resolves the prayer type —
 *          in Traditional mode on the cross bead (intro step 0) it opens the
 *          Apostles' Creed rather than the Sign of the Cross — then prepares and
 *          pushes the reader window.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void select_click(ClickRecognizerRef recognizer, void *ctx) {
#if defined(PBL_PLATFORM_APLITE)
  prv_show_not_supported();
#else
  RosaryStep step;
  rosary_get_step(g_state.seq_index, &step);
  // In Traditional mode the cross bead (intro step 0) carries Apostles' Creed
  PrayerType pt = (step.chapter_index == 0 && step.local_step == 0 &&
                   g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL)
                    ? PRAYER_APOSTLES_CREED
                    : step.prayer_type;
  reader_window_prepare(true, pt);
  window_stack_push(reader_window_get(), true);
#endif
}

/**
 * @brief Select button long-press handler: show the jump-to section menu.
 * @details Creates the jump window on first use, then pushes it onto the stack.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void select_long_click(ClickRecognizerRef recognizer, void *ctx) {
  prv_show_jump_menu();
}

/**
 * @brief Back button click handler: save state and return to the previous window.
 * @details Persists the current seq_index and mystery before popping the window stack.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void back_click(ClickRecognizerRef recognizer, void *ctx) {
  save_rosary_state();
  window_stack_pop(true);
}

/**
 * @brief Click config provider for the tracker window.
 * @details Registers: Down (advance), Up (retreat), Up long-press 700 ms (section start),
 *          Select (open reader), Select long-press 700 ms (jump menu), Back (save & pop).
 * @param ctx Unused context pointer.
 * @return void
 */
static void click_config_provider(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_DOWN,   down_click);
  window_single_click_subscribe(BUTTON_ID_UP,     up_click);
  window_long_click_subscribe(BUTTON_ID_UP,    700, up_long_click,      NULL);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_long_click_subscribe(BUTTON_ID_SELECT, 700, select_long_click, NULL);
  window_single_click_subscribe(BUTTON_ID_BACK,   back_click);
}

// ── Theme application ─────────────────────────────────────────────────────────
/**
 * @brief Apply the current color theme to all tracker window text layers.
 * @details Updates the base window theme via window_base_apply_theme(), then sets
 *          text colors on the prayer name layer (primary), counter layer (accent),
 *          and optional subtitle layer (dim).
 * @return void
 */
static void prv_apply_theme(void) {
  ThemeColors tc = theme_get_colors();
  window_base_apply_theme(s_window);
  text_layer_set_text_color(s_prayer_name_layer, tc.primary);
  text_layer_set_text_color(s_counter_layer,     tc.accent);
  if (s_subtitle_layer)
    text_layer_set_text_color(s_subtitle_layer,  tc.dim);
}

// ── Window handlers ───────────────────────────────────────────────────────────
/**
 * @brief Window load handler: create all text layers and set up click handlers.
 * @details Calls window_base_load() to create the rosary ring/column and title bar,
 *          then creates the prayer name, counter, and (where screen size permits) subtitle
 *          text layers inside the content rect.  Layout differs between round and rect
 *          platforms.  Applies theme and populates initial content.
 * @param window The tracker window being loaded.
 * @return void
 */
static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  // Compute header string before load so it can be passed as the initial title
  prv_update_header();
  WindowBaseLayout layout = window_base_load(window, true, s_header_buf);

  // ── Prayer name, counter, subtitle — placed inside content_rect ───────────
  GRect cr = layout.content_rect;
  int cx = cr.origin.x;
  int cw = cr.size.w;

#ifdef PBL_ROUND
  // On round: vertically center the content block within content_rect
  int bw = layer_get_bounds(root).size.w;
  bool has_subtitle = (bw >= 200);
  int block_h = 52 + 22 + (has_subtitle ? 18 : 0);
  int name_y = cr.origin.y + (cr.size.h - block_h) / 2;

  s_prayer_name_layer = text_layer_create(GRect(cx, name_y, cw, 52));
  text_layer_set_font(s_prayer_name_layer, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));

  s_counter_layer = text_layer_create(GRect(cx, name_y + 52, cw, 22));
  text_layer_set_font(s_counter_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));

  if (has_subtitle) {
    s_subtitle_layer = text_layer_create(GRect(cx, name_y + 74, cw, 18));
    //text_layer_set_font(s_subtitle_layer, fonts_get_system_font(FONT_KEY_GOTHIC_14));
    text_layer_set_font(s_subtitle_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18));
  } else {
    s_subtitle_layer = NULL;
  }
#else
  // On rect: vertically center prayer name within content_rect
  // name height 68px fits 2 lines of GOTHIC_28_BOLD (~32px/line)
  int name_y = cr.origin.y + (cr.size.h / 2) - 48;
  s_prayer_name_layer = text_layer_create(GRect(cx, name_y, cw, 68));
  //text_layer_set_font(s_prayer_name_layer, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD));
  text_layer_set_font(s_prayer_name_layer, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));

  s_counter_layer = text_layer_create(GRect(cx, name_y + 70, cw, 24));
  //text_layer_set_font(s_counter_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18));
  text_layer_set_font(s_counter_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));

    s_subtitle_layer = text_layer_create(GRect(cx, name_y + 96, cw, 20));
    text_layer_set_font(s_subtitle_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18));
    text_layer_set_text_alignment(s_subtitle_layer, GTextAlignmentCenter);
    text_layer_set_background_color(s_subtitle_layer, GColorClear);
    layer_add_child(root, text_layer_get_layer(s_subtitle_layer));
#endif

  // Common layer setup for prayer name and counter
  text_layer_set_background_color(s_prayer_name_layer, GColorClear);
  text_layer_set_text_alignment(s_prayer_name_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_prayer_name_layer, GTextOverflowModeWordWrap);
  layer_add_child(root, text_layer_get_layer(s_prayer_name_layer));

  text_layer_set_background_color(s_counter_layer, GColorClear);
  text_layer_set_text_alignment(s_counter_layer, GTextAlignmentCenter);
  layer_add_child(root, text_layer_get_layer(s_counter_layer));

#ifdef PBL_ROUND
  if (s_subtitle_layer) {
    text_layer_set_background_color(s_subtitle_layer, GColorClear);
    text_layer_set_text_alignment(s_subtitle_layer, GTextAlignmentCenter);
    layer_add_child(root, text_layer_get_layer(s_subtitle_layer));
  }
#endif
  // Content layers above were added after the ring, which would otherwise draw them on
  // top of it; raise the ring back above them (matters on round screens).
  window_base_raise_ring_to_front();

  window_set_click_config_provider(window, click_config_provider);
  prv_apply_theme();
  update_content();
}

/**
 * @brief Window appear handler: reapply theme and refresh all layers.
 * @details Rebuilds the chapter LUT (rosary_mode may have changed while the settings
 *          window was open), reapplies the current theme, and redraws all content and
 *          bead tracker layers.
 * @param window The tracker window reappearing.
 * @return void
 */
static void window_appear(Window *window) {
  prv_init_step_lut();  // rebuild when mode may have changed
  prv_apply_theme();
  prv_refresh_layers();
}

/**
 * @brief Window unload handler: destroy all text layers created at load time.
 * @details Calls window_base_unload() for the structural layers, then destroys the prayer
 *          name, counter, and subtitle text layers.
 * @param window The tracker window being unloaded.
 * @return void
 */
static void window_unload(Window *window) {
  window_base_unload();
  text_layer_destroy(s_prayer_name_layer);
  text_layer_destroy(s_counter_layer);
  if (s_subtitle_layer) text_layer_destroy(s_subtitle_layer);
}

// ── Public API ────────────────────────────────────────────────────────────────
/**
 * @brief Create the tracker window and register its handlers.
 * @details Pre-builds the chapter LUT and creates the Pebble Window with load,
 *          appear, and unload handlers.  Does not push the window onto the stack.
 * @return void
 */
void tracker_window_create(void) {
  prv_init_step_lut();
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){
    .load   = window_load,
    .appear = window_appear,
    .unload = window_unload,
  });
}

/**
 * @brief Destroy the tracker window and free its resources.
 * @details Destroys the Pebble Window if it exists and sets the module pointer to NULL.
 *          Safe to call even if the window was never created.
 * @return void
 */
void tracker_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

/**
 * @brief Return the tracker Window pointer.
 * @details The returned pointer is valid between tracker_window_create() and
 *          tracker_window_destroy().
 * @return Pointer to the tracker Window, or NULL if not yet created.
 */
Window *tracker_window_get(void) {
  return s_window;
}

/**
 * @brief Refresh the tracker window if it is currently loaded.
 * @details No-op when the window does not exist or is not loaded (e.g. when the menu
 *          is in the foreground).  Safe to call from any context.
 * @return void
 */
void tracker_window_refresh(void) {
  if (s_window && window_is_loaded(s_window)) {
    prv_refresh_layers();
  }
}

/**
 * @brief Advance to the next prayer, persist the new state, and refresh the tracker.
 * @details Called by window_reader.c when auto-advance is active and the user reaches the
 *          bottom of a prayer.  Uses advance_seq_index_reading() — mode-independent, unlike
 *          the Tracker's own Down button — so every individual prayer gets its own Reader
 *          screen in both Traditional and Complete mode; rosary_mode only changes how many
 *          presses the Tracker itself needs per physical bead.  Combines
 *          advance_seq_index_reading(), save_rosary_state(), and tracker_window_refresh().
 * @return void
 */
void tracker_advance(void) {
  advance_seq_index_reading();
  save_rosary_state();
  tracker_window_refresh();
}
