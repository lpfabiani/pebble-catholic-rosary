#include "window_reader.h"
#include "window_tracker.h"
#include "window_base.h"
#include "rosary_data.h"
#include "lang_pack.h"
#include "theme.h"
#include <pebble.h>

#define SCROLL_STEP   40
#define SCROLL_BAR_W  10

// ── State ─────────────────────────────────────────────────────────────────────
static Window      *s_window;
static ScrollLayer *s_scroll_layer;
static TextLayer   *s_text_layer;
static Layer       *s_scroll_progress_layer;

static bool        s_from_tracker;
static PrayerType  s_prayer_type;
static bool        s_is_extra;
static int         s_extra_index;

static int         s_content_h;
static int         s_content_w;

extern RosaryState g_state;

// ── Scroll progress bar ───────────────────────────────────────────────────────
static void scroll_progress_update(Layer *layer, GContext *ctx) {
  ThemeColors tc = theme_get_colors();
  GRect bounds = layer_get_bounds(layer);
  int visible_h = bounds.size.h;
  int total_h = s_content_h > visible_h ? s_content_h : visible_h;
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  int scroll_y = -offset.y;

  graphics_context_set_fill_color(ctx, tc.scrollbar_track);
  graphics_fill_rect(ctx, GRect(2, 0, 6, visible_h), 3, GCornersAll);

  if (total_h > visible_h) {
    int thumb_h = (visible_h * visible_h) / total_h;
    if (thumb_h < 10) thumb_h = 10;
    int max_scroll = total_h - visible_h;
    int thumb_y = (max_scroll > 0) ?
      (scroll_y * (visible_h - thumb_h)) / max_scroll : 0;
    graphics_context_set_fill_color(ctx, tc.scrollbar_thumb);
    graphics_fill_rect(ctx, GRect(2, thumb_y, 6, thumb_h), 3, GCornersAll);
  }
}

static void scroll_offset_changed(ScrollLayer *sl, void *ctx) {
  layer_mark_dirty(s_scroll_progress_layer);
}

// ── Theme application ─────────────────────────────────────────────────────────
static void prv_apply_theme(void) {
  ThemeColors tc = theme_get_colors();
  window_base_apply_theme(s_window);
  text_layer_set_text_color(s_text_layer, tc.primary);
  layer_mark_dirty(s_scroll_progress_layer);
}

// ── Button handlers ───────────────────────────────────────────────────────────
static bool prv_at_bottom(void) {
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  GRect frame = layer_get_bounds(scroll_layer_get_layer(s_scroll_layer));
  return (-offset.y + frame.size.h >= s_content_h);
}

static void reader_up_click(ClickRecognizerRef recognizer, void *ctx) {
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  int new_y = offset.y + SCROLL_STEP;
  if (new_y > 0) new_y = 0;
#ifdef PBL_ROUND
  scroll_layer_set_content_offset(s_scroll_layer, GPoint(0, new_y), false);
#else
  scroll_layer_set_content_offset(s_scroll_layer, GPoint(0, new_y), true);
#endif
}

static void reader_down_click(ClickRecognizerRef recognizer, void *ctx) {
  if (s_from_tracker && prv_at_bottom()) {
    bool at_last = (g_state.seq_index >= ROSARY_SEQ_LEN - 1);
    if (at_last) {
      window_stack_pop(true);
    } else {
      tracker_advance();
      window_stack_pop(false);
      reader_window_prepare(true, PRAYER_COUNT);
      window_stack_push(s_window, true);
    }
    return;
  }
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  GRect frame = layer_get_bounds(scroll_layer_get_layer(s_scroll_layer));
  int max_offset = -(s_content_h - frame.size.h);
  int new_y = offset.y - SCROLL_STEP;
  if (new_y < max_offset) new_y = max_offset;
#ifdef PBL_ROUND
  scroll_layer_set_content_offset(s_scroll_layer, GPoint(0, new_y), false);
#else
  scroll_layer_set_content_offset(s_scroll_layer, GPoint(0, new_y), true);
#endif
}

static void reader_select_click(ClickRecognizerRef recognizer, void *ctx) {
  window_stack_pop(true);
}

static void reader_back_click(ClickRecognizerRef recognizer, void *ctx) {
  window_stack_pop(true);
}

static void reader_click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_UP,     reader_up_click);
  window_single_click_subscribe(BUTTON_ID_DOWN,   reader_down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, reader_select_click);
  window_single_click_subscribe(BUTTON_ID_BACK,   reader_back_click);
}

// ── Window handlers ───────────────────────────────────────────────────────────
static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);

  // Resolve content before load so we can pass the title to window_base_load
  const char *text;
  const char *title;
  if (s_is_extra) {
    text  = lang_extra_prayer_text(s_extra_index);
    title = lang_extra_prayer_title(s_extra_index);
  } else if (s_from_tracker && s_prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
    const RosaryStep *step = &g_sequence[g_state.seq_index];
    text  = lang_mystery_intro(g_state.mystery, step->mystery_index);
    title = lang_mystery_name(g_state.mystery, step->mystery_index);
  } else {
    text  = lang_prayer_text(s_prayer_type);
    title = lang_prayer_title(s_prayer_type);
  }

  WindowBaseLayout layout = window_base_load(window, s_from_tracker, title);

  int text_x   = layout.content_rect.origin.x;
  int text_w   = layout.content_w;
  int scroll_y = layout.content_rect.origin.y;
  int scroll_h = layout.scroll_h;

  s_content_w = text_w;

  // Scroll layer
  s_scroll_layer = scroll_layer_create(
    GRect(text_x, scroll_y, text_w + SCROLL_BAR_W, scroll_h));
  scroll_layer_set_callbacks(s_scroll_layer,
    (ScrollLayerCallbacks){ .content_offset_changed_handler = scroll_offset_changed });
#ifdef PBL_ROUND
  scroll_layer_set_shadow_hidden(s_scroll_layer, true);
#endif
  scroll_layer_set_shadow_hidden(s_scroll_layer, true);
  layer_add_child(root, scroll_layer_get_layer(s_scroll_layer));

  // Text layer inside scroll
  s_text_layer = text_layer_create(GRect(0, 0, text_w, 4000));
  text_layer_set_background_color(s_text_layer, GColorClear);
  text_layer_set_font(s_text_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18));
  text_layer_set_overflow_mode(s_text_layer, GTextOverflowModeWordWrap);
  text_layer_set_text_alignment(s_text_layer, GTextAlignmentLeft);
  scroll_layer_add_child(s_scroll_layer, text_layer_get_layer(s_text_layer));

  // Scroll progress bar
  s_scroll_progress_layer = layer_create(
    GRect(text_x + text_w, scroll_y, SCROLL_BAR_W, scroll_h));
  layer_set_update_proc(s_scroll_progress_layer, scroll_progress_update);
  layer_add_child(root, s_scroll_progress_layer);

  text_layer_set_text(s_text_layer, text);

  // Measure content height
  GSize content_size = graphics_text_layout_get_content_size(
    text,
    fonts_get_system_font(FONT_KEY_GOTHIC_18),
    GRect(0, 0, s_content_w, 4000),
    GTextOverflowModeWordWrap,
    GTextAlignmentLeft);
  s_content_h = content_size.h + 4;
  scroll_layer_set_content_size(s_scroll_layer, GSize(s_content_w, s_content_h));

  window_set_click_config_provider(window, reader_click_config);
  prv_apply_theme();
}

static void window_unload(Window *window) {
  lang_pack_release_cold();
  window_base_unload();
  text_layer_destroy(s_text_layer);
  scroll_layer_destroy(s_scroll_layer);
  layer_destroy(s_scroll_progress_layer);
}

// ── Public API ────────────────────────────────────────────────────────────────
void reader_window_create(void) {
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){
    .load   = window_load,
    .unload = window_unload,
  });
}

void reader_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

Window *reader_window_get(void) {
  return s_window;
}

void reader_window_prepare(bool from_tracker, PrayerType prayer_type) {
  s_from_tracker = from_tracker;
  s_is_extra     = false;
  if (from_tracker) {
    const RosaryStep *step = &g_sequence[g_state.seq_index];
    s_prayer_type = step->prayer_type;
  } else {
    s_prayer_type = prayer_type;
  }
}

void reader_window_prepare_extra(int extra_index) {
  s_from_tracker = false;
  s_is_extra     = true;
  s_extra_index  = extra_index;
}
