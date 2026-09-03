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
/** Drawn cross glyph shown instead of s_prayer_name_layer on the very first step (Sign of
 *  the Cross) — same frame as s_prayer_name_layer, visibility toggled between the two. */
static Layer     *s_cross_glyph_layer;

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
/** Content area cached from window_base_load(), reused by prv_layout_content() every time
 *  update_content() runs (not just at window_load) since the block's required height
 *  changes with the text — round and rect alike. */
static GRect s_content_rect;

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

// ── Cross glyph (first step of the intro) ────────────────────────────────────────
/**
 * @brief Layer update proc: draw a bold Latin cross filling the layer's bounds.
 * @details Shown instead of the "Sign of the Cross" text label on the very first step,
 *          since that text is redundant with an actual cross graphic.  Proportions follow
 *          a standard Latin cross (crossbar in the upper third of the vertical bar),
 *          scaled to the layer's bounds so it adapts to both round and rect layouts.
 * @param layer The cross glyph layer (same frame as s_prayer_name_layer).
 * @param ctx   Graphics context.
 * @return void
 */
static void prv_cross_glyph_update(Layer *layer, GContext *ctx) {
  ThemeColors tc = theme_get_colors();
  GRect b = layer_get_bounds(layer);
  int cx = b.origin.x + b.size.w / 2;
  int cy = b.origin.y + b.size.h / 2;

  int bar_h = (b.size.h * 7) / 10;
  int max_bar_h = b.size.w * 2;
  if (bar_h > max_bar_h) bar_h = max_bar_h;
  if (bar_h < 20) bar_h = (b.size.h < 20) ? b.size.h : 20;

  int top    = cy - bar_h / 2;
  int bottom = cy + bar_h / 2;
  int arm_y  = top + bar_h * 3 / 10;
  int arm_half = bar_h * 3 / 10;
  int max_arm = b.size.w / 2 - 4;
  if (max_arm < 4) max_arm = 4;
  if (arm_half > max_arm) arm_half = max_arm;

  graphics_context_set_stroke_color(ctx, tc.primary);
  graphics_context_set_stroke_width(ctx, 5);
  graphics_draw_line(ctx, GPoint(cx, top), GPoint(cx, bottom));
  graphics_draw_line(ctx, GPoint(cx - arm_half, arm_y), GPoint(cx + arm_half, arm_y));
}

/** Minimum height reserved for the cross glyph slot when it's the visible "name". */
#define CROSS_GLYPH_MIN_H 64
/** Vertical gap between two adjacent non-empty segments of the name/counter/subtitle block.
 *  Without it, a segment's measured height touches the very next one's top pixel, and
 *  descenders (g, y, j, ...) on the upper segment's last line can render as clipped against
 *  it since they extend a couple of pixels below the measured line height. */
#define LAYOUT_GAP 4
/** Extra height added to the measured prayer-name box itself (not just the gap after it):
 *  graphics_text_layout_get_content_size() alone left descenders on the name's last line
 *  clipped against the name TextLayer's own bottom edge, since a TextLayer clips to its own
 *  frame regardless of what (if anything) sits below it — the LAYOUT_GAP alone couldn't fix
 *  that, only the box's own height can. */
#define NAME_DESCENDER_PAD 4

/**
 * @brief Measure the word-wrapped pixel height of text in font at the given width.
 * @param text  String to measure; NULL or "" measures as 0 (nothing reserved for it).
 * @param font  Font to measure with.
 * @param width Wrap width in pixels.
 * @return Content height in pixels, or 0 for empty/NULL text.
 */
static int prv_measure_h(const char *text, GFont font, int width) {
  if (!text || !text[0]) return 0;
  GSize sz = graphics_text_layout_get_content_size(
    text, font, GRect(0, 0, width, 2000), GTextOverflowModeWordWrap, GTextAlignmentCenter);
  return sz.h;
}

/**
 * @brief Re-measure and reposition the name/counter/subtitle layers as a group, vertically
 *        centered within s_content_rect, each sized to its actual current text instead of a
 *        fixed guess.  Used on both round and rect screens.
 * @details Fixes two things the old fixed layout had: long mystery/decade names being
 *          silently clipped on narrow round screens (chalk), where the name got a fixed
 *          52px regardless of content even though content_rect often had far more room to
 *          spare once the counter/subtitle were empty; and, on rect screens, the name/
 *          counter/subtitle sitting at fixed offsets from each other with visible gaps even
 *          when one or two of them were empty, instead of compacting together as a group
 *          like round already did.  Measures counter and subtitle first (0 height if
 *          empty), then the name at GOTHIC_24_BOLD; if the three don't fit within the full
 *          content height even then, retries the name at GOTHIC_18_BOLD.  When show_cross
 *          is true, reserves CROSS_GLYPH_MIN_H for the glyph instead of measuring text.
 * @param show_cross    True on the Sign-of-the-Cross step (name_text is unused).
 * @param name_text     Prayer/mystery name text (ignored when show_cross).
 * @param counter_text  Hail-Mary counter text, or "" (occupies 0 height).
 * @param subtitle_text Subtitle text, or "" (occupies 0 height); NULL if no subtitle layer.
 * @return void
 */
static void prv_layout_content(bool show_cross, const char *name_text,
                                const char *counter_text, const char *subtitle_text) {
  int cx    = s_content_rect.origin.x;
  int cw    = s_content_rect.size.w;
  int max_h = s_content_rect.size.h;

  GFont name_font_big   = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GFont name_font_small = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  GFont counter_font    = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  GFont subtitle_font   = fonts_get_system_font(FONT_KEY_GOTHIC_18);

  int counter_h  = prv_measure_h(counter_text, counter_font, cw);
  int subtitle_h = prv_measure_h(subtitle_text, subtitle_font, cw);

  GFont name_font;
  int name_h;
  if (show_cross) {
    name_font = name_font_big;  // irrelevant — the text layer is hidden
    name_h    = CROSS_GLYPH_MIN_H;
  } else {
    name_font = name_font_big;
    name_h    = prv_measure_h(name_text, name_font, cw);
    if (name_h + counter_h + subtitle_h > max_h) {
      name_font = name_font_small;
      name_h    = prv_measure_h(name_text, name_font, cw);
    }
    if (name_h > 0) name_h += NAME_DESCENDER_PAD;
  }

  // Gaps only between segments that both actually have content, so an empty middle segment
  // doesn't leave a phantom double gap.
  int gap_after_name    = (name_h > 0 && (counter_h > 0 || subtitle_h > 0)) ? LAYOUT_GAP : 0;
  int gap_after_counter = (counter_h > 0 && subtitle_h > 0) ? LAYOUT_GAP : 0;

  int total_h = name_h + gap_after_name + counter_h + gap_after_counter + subtitle_h;
  if (total_h > max_h) total_h = max_h;  // last-resort clamp; WordWrap clips silently

  int y = s_content_rect.origin.y + (max_h - total_h) / 2;
  if (y < s_content_rect.origin.y) y = s_content_rect.origin.y;

  GRect name_frame = GRect(cx, y, cw, name_h);
  layer_set_frame(text_layer_get_layer(s_prayer_name_layer), name_frame);
  if (s_cross_glyph_layer) layer_set_frame(s_cross_glyph_layer, name_frame);
  text_layer_set_font(s_prayer_name_layer, name_font);
  y += name_h + gap_after_name;

  layer_set_frame(text_layer_get_layer(s_counter_layer), GRect(cx, y, cw, counter_h));
  y += counter_h + gap_after_counter;

  if (s_subtitle_layer) {
    layer_set_frame(text_layer_get_layer(s_subtitle_layer), GRect(cx, y, cw, subtitle_h));
  }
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
 * @details For PRAYER_ANNOUNCE_MYSTERY shows the mystery name.  For PRAYER_HAIL_MARY shows
 *          the title plus an "N / M" hail-mary counter.  On any Sign of the Cross step — the
 *          very first step of the Intro, and the very last step of the Conclusion, the only
 *          two places PRAYER_SIGN_OF_CROSS appears — shows the same drawn cross glyph instead
 *          of the text label — redundant text, since these are the only steps that get a
 *          picture.  For all other prayers shows the title alone.
 *
 *          Subtitle priority (computed once, independent of the name/counter branch above):
 *          in Traditional mode, whenever the *next* step shares this bead (no physical bead
 *          of its own — Apostles' Creed, Our Father-in-a-decade, Glory Be, Fatima, Closing
 *          Dialogue, Litany of Loreto), shows that next prayer's title, since the Tracker's
 *          own Down button will skip straight past it.  This applies uniformly — including
 *          on the Sign-of-the-Cross step (next = Apostles' Creed) and on the last Hail Mary
 *          of every decade/the Intro (next = Glory Be) — and takes priority over the
 *          Announce-Mystery reflection prompt, since Announce Mystery's next step (the
 *          decade's Our Father) always shares its bead too.  Only when that doesn't apply
 *          does PRAYER_ANNOUNCE_MYSTERY fall back to "Pause for reflection".
 *
 *          Finishes by calling prv_layout_content() (round and rect alike) to re-measure and
 *          reposition the whole name/counter/subtitle block for whatever text (or cross
 *          glyph) is now showing.
 * @return void
 */
static void update_content(void) {
  prv_update_header();
  RosaryStep step;
  rosary_get_step(g_state.seq_index, &step);

  // PRAYER_SIGN_OF_CROSS occurs exactly twice: the Intro's first step and the Conclusion's
  // last step — both get the cross glyph instead of text.
  bool is_cross_step = (step.prayer_type == PRAYER_SIGN_OF_CROSS);
  const char *name_text = "";
  const char *counter_text = "";
  const char *subtitle_text = "";

  if (step.prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
    name_text = lang_mystery_name(g_state.mystery, step.mystery_index);
  } else if (step.hail_mary_count > 0) {
    name_text = lang_prayer_title(step.prayer_type);
    snprintf(s_counter_buf, sizeof(s_counter_buf),
             "%d / %d", step.hail_mary_count, step.hail_mary_total);
    counter_text = s_counter_buf;
  } else if (is_cross_step) {
    // name_text stays "" — the cross glyph layer is shown instead, see below.
  } else {
    name_text = lang_prayer_title(step.prayer_type);
  }

  if (s_subtitle_layer) {
    if (g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL &&
        step.next_bead_type == BEAD_NONE) {
      uint16_t next_idx = g_state.seq_index + 1;
      if (next_idx < rosary_seq_len()) {
        RosaryStep next_step;
        rosary_get_step(next_idx, &next_step);
        subtitle_text = lang_prayer_title(next_step.prayer_type);
      }
    } else if (step.prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
      subtitle_text = lang_ui_pause_reflection();
    }
  }

  text_layer_set_text(s_prayer_name_layer, name_text);
  text_layer_set_text(s_counter_layer, counter_text);
  if (s_subtitle_layer) text_layer_set_text(s_subtitle_layer, subtitle_text);

  layer_set_hidden(text_layer_get_layer(s_prayer_name_layer), is_cross_step);
  if (s_cross_glyph_layer) {
    layer_set_hidden(s_cross_glyph_layer, !is_cross_step);
    layer_mark_dirty(s_cross_glyph_layer);
  }

  prv_layout_content(is_cross_step, name_text, counter_text,
                      s_subtitle_layer ? subtitle_text : NULL);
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

  static char s_complete_text[80];
  snprintf(s_complete_text, sizeof(s_complete_text), "\n\n\n%s",
           lang_chrome_rosary_complete());

  s_complete_label = text_layer_create(bounds);
  text_layer_set_background_color(s_complete_label, GColorClear);
  text_layer_set_text_color(s_complete_label, GColorWhite);
  text_layer_set_font(s_complete_label,
    fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));
  text_layer_set_text_alignment(s_complete_label, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_complete_label, GTextOverflowModeWordWrap);
  text_layer_set_text(s_complete_label, s_complete_text);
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

  const char *fam = (g_state.mystery < MYSTERY_COUNT)
                      ? lang_mystery_family_short(g_state.mystery) : "Mystery";

  static char s_mystery_titles[5][24];
  for (int m = 0; m < 5; m++) {
    snprintf(s_mystery_titles[m], sizeof(s_mystery_titles[m]),
             "%s %d", fam, m + 1);
  }

  s_jump_items[0] = (SimpleMenuItem){ .title = lang_ui_introduction(), .callback = jump_item_selected };
  s_jump_items[1] = (SimpleMenuItem){ .title = s_mystery_titles[0],    .callback = jump_item_selected };
  s_jump_items[2] = (SimpleMenuItem){ .title = s_mystery_titles[1],    .callback = jump_item_selected };
  s_jump_items[3] = (SimpleMenuItem){ .title = s_mystery_titles[2],    .callback = jump_item_selected };
  s_jump_items[4] = (SimpleMenuItem){ .title = s_mystery_titles[3],    .callback = jump_item_selected };
  s_jump_items[5] = (SimpleMenuItem){ .title = s_mystery_titles[4],    .callback = jump_item_selected };
  s_jump_items[6] = (SimpleMenuItem){ .title = lang_ui_conclusion(),   .callback = jump_item_selected };

  s_jump_section[0] = (SimpleMenuSection){
    .title     = lang_chrome_jump_to(),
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

#if FEATURE_DARK_PRAYING
// ── Dark Praying (backlight suppression) ──────────────────────────────────────
// Fully isolated feature block (see FEATURE_DARK_PRAYING in rosary_data.h): when the
// "Dark Praying" setting is on AND the rosary mode is Traditional AND this tracker
// window is on top of the stack, ask the firmware to keep the backlight off so button
// presses while advancing beads don't light up the screen (e.g. praying in a dark
// room).  Everything reverts on window disappear / mode change / setting change, and
// the firmware clears any app light override on app exit anyway.
//
// NOTE: this relies on light_enable(false) overriding the firmware's automatic
// backlight-on-button behavior.  SDK documentation is ambiguous about that semantic on
// real hardware; if testing shows the screen still lights up, flip the feature flag off.

/** True while we are holding the backlight suppressed. */
static bool s_backlight_suppressed = false;

/**
 * @brief Hand backlight control back to the firmware.
 * @details No-op unless currently suppressed.  Uses light_enable_interaction() (a normal
 *          momentary light) as the release signal so the firmware's automatic scheduling
 *          takes over again.
 * @return void
 */
static void prv_dark_praying_release(void) {
  if (!s_backlight_suppressed) return;
  s_backlight_suppressed = false;
  light_enable_interaction();
}

/**
 * @brief Apply or release backlight suppression based on the current conditions.
 * @details Suppresses only when the Dark Praying setting is enabled, the rosary mode is
 *          Traditional, and the tracker window is topmost.  light_enable(false) is
 *          re-asserted on every call while active (cheap, and self-healing if anything
 *          else touched the light in between).  Called from the window appear handler,
 *          the button click handlers, and tracker_window_refresh() (which runs after any
 *          settings change).
 * @return void
 */
static void prv_dark_praying_update(void) {
  bool want = g_settings.dark_praying &&
              g_settings.rosary_mode == ROSARY_MODE_TRADITIONAL &&
              window_stack_get_top_window() == s_window;
  if (want) {
    light_enable(false);
    s_backlight_suppressed = true;
  } else {
    prv_dark_praying_release();
  }
}
#endif /* FEATURE_DARK_PRAYING */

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
/**
 * @brief Fire the bead-advance vibration at the configured intensity.
 * @details VIB_HIGH keeps the original firmware pulses (double/short); VIB_LOW plays
 *          much shorter custom patterns for a subtle tap; VIB_OFF is silent.
 * @param strong true for the decade/big-bead emphasis pattern, false for a normal bead.
 * @return void
 */
static void prv_vibrate_bead(bool strong) {
  switch (g_settings.vibration_level) {
    case VIB_HIGH:
      if (strong) vibes_double_pulse(); else vibes_short_pulse();
      break;
    case VIB_LOW: {
      static const uint32_t low_bead[]   = { 40 };
      static const uint32_t low_strong[] = { 60, 120, 60 };
      VibePattern pattern = {
        .durations    = strong ? low_strong : low_bead,
        .num_segments = strong ? ARRAY_LENGTH(low_strong) : ARRAY_LENGTH(low_bead),
      };
      vibes_enqueue_custom_pattern(pattern);
      break;
    }
    default:
      break;  /* VIB_OFF */
  }
}

/**
 * @brief Public wrapper: play the small-bead vibration at the configured level.
 * @details Settings-menu preview hook — see window_tracker.h.
 * @return void
 */
void tracker_vibrate_bead_preview(void) {
  prv_vibrate_bead(false);
}

static void down_click(ClickRecognizerRef recognizer, void *ctx) {
#if FEATURE_DARK_PRAYING
  prv_dark_praying_update();
#endif
  if (g_state.seq_index >= rosary_seq_len() - 1) {
    prv_show_complete();
    return;
  }
  advance_seq_index();
  prv_refresh_layers();
  save_rosary_state();

  {
    RosaryStep step;
    rosary_get_step(g_state.seq_index, &step);
    bool is_last_hm = (step.prayer_type == PRAYER_HAIL_MARY &&
                       step.hail_mary_count == step.hail_mary_total);
    if (step.bead_type == BEAD_BIG || step.bead_type == BEAD_CROSS || is_last_hm) {
      prv_vibrate_bead(true);
    } else if (step.bead_type == BEAD_SMALL) {
      prv_vibrate_bead(false);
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
#if FEATURE_DARK_PRAYING
  prv_dark_praying_update();
#endif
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
 *          and optional subtitle layer (dim); marks the cross glyph layer dirty so it
 *          redraws in the new primary color.
 * @return void
 */
static void prv_apply_theme(void) {
  ThemeColors tc = theme_get_colors();
  window_base_apply_theme(s_window);
  text_layer_set_text_color(s_prayer_name_layer, tc.primary);
  text_layer_set_text_color(s_counter_layer,     tc.accent);
  if (s_subtitle_layer)
    text_layer_set_text_color(s_subtitle_layer,  tc.dim);
  if (s_cross_glyph_layer) layer_mark_dirty(s_cross_glyph_layer);
}

// ── Window handlers ───────────────────────────────────────────────────────────
/**
 * @brief Window load handler: create all text layers and set up click handlers.
 * @details Calls window_base_load() to create the rosary ring/column and title bar, then
 *          creates the prayer name, counter, subtitle, and cross glyph layers inside the
 *          content rect with placeholder frames — update_content() (called at the end of
 *          this function) positions them for real via prv_layout_content(), the same way on
 *          round and rect.  Applies theme and populates initial content.
 * @param window The tracker window being loaded.
 * @return void
 */
static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  // Compute header string before load so it can be passed as the initial title
  prv_update_header();
  WindowBaseLayout layout = window_base_load(window, true, s_header_buf);

  // ── Prayer name, counter, subtitle — placed inside content_rect ───────────
  // Layers are created here with placeholder frames (content_rect-sized) and immediately
  // repositioned/resized by prv_layout_content(), called from update_content() at the end
  // of this function — see that function for the real layout.  Same approach on round and
  // rect, so both compact the name/counter/subtitle block together the same way instead of
  // rect using fixed offsets between them regardless of which ones actually have text.
  GRect cr = layout.content_rect;
  s_content_rect = cr;

  s_prayer_name_layer = text_layer_create(cr);
  text_layer_set_font(s_prayer_name_layer, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));
  text_layer_set_background_color(s_prayer_name_layer, GColorClear);
  text_layer_set_text_alignment(s_prayer_name_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_prayer_name_layer, GTextOverflowModeWordWrap);
  layer_add_child(root, text_layer_get_layer(s_prayer_name_layer));

  // Cross glyph: same frame as s_prayer_name_layer, shown instead of it on the first step.
  s_cross_glyph_layer = layer_create(layer_get_frame(text_layer_get_layer(s_prayer_name_layer)));
  layer_set_update_proc(s_cross_glyph_layer, prv_cross_glyph_update);
  layer_set_hidden(s_cross_glyph_layer, true);
  layer_add_child(root, s_cross_glyph_layer);

  s_counter_layer = text_layer_create(cr);
  text_layer_set_font(s_counter_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_background_color(s_counter_layer, GColorClear);
  text_layer_set_text_alignment(s_counter_layer, GTextAlignmentCenter);
  layer_add_child(root, text_layer_get_layer(s_counter_layer));

  s_subtitle_layer = text_layer_create(cr);
  text_layer_set_font(s_subtitle_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18));
  text_layer_set_background_color(s_subtitle_layer, GColorClear);
  text_layer_set_text_alignment(s_subtitle_layer, GTextAlignmentCenter);
  layer_add_child(root, text_layer_get_layer(s_subtitle_layer));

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
#if FEATURE_DARK_PRAYING
  prv_dark_praying_update();
#endif
}

#if FEATURE_DARK_PRAYING
/**
 * @brief Window disappear handler: release any backlight suppression.
 * @details The Dark Praying suppression only applies while the tracker is the visible
 *          window; leaving it (Reader push, back to menu, app exit) restores normal
 *          backlight behavior.
 * @param window The tracker window disappearing.
 * @return void
 */
static void window_disappear(Window *window) {
  prv_dark_praying_release();
}
#endif

/**
 * @brief Window unload handler: destroy all text layers created at load time.
 * @details Calls window_base_unload() for the structural layers, then destroys the prayer
 *          name, counter, subtitle, and cross glyph layers.
 * @param window The tracker window being unloaded.
 * @return void
 */
static void window_unload(Window *window) {
  window_base_unload();
  text_layer_destroy(s_prayer_name_layer);
  text_layer_destroy(s_counter_layer);
  if (s_subtitle_layer) text_layer_destroy(s_subtitle_layer);
  if (s_cross_glyph_layer) { layer_destroy(s_cross_glyph_layer); s_cross_glyph_layer = NULL; }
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
    .load      = window_load,
    .appear    = window_appear,
#if FEATURE_DARK_PRAYING
    .disappear = window_disappear,
#endif
    .unload    = window_unload,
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
#if FEATURE_DARK_PRAYING
    // Settings (dark praying / rosary mode) may have just changed via phone or the
    // Settings menu — re-evaluate suppression (no-ops unless the tracker is topmost).
    prv_dark_praying_update();
#endif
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
