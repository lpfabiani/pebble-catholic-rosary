#include "window_tracker.h"
#include "window_reader.h"
#include "window_base.h"
#include "rosary_data.h"
#include "lang_pack.h"
#include "theme.h"
#include <pebble.h>

// ── State ─────────────────────────────────────────────────────────────────────
static Window    *s_window;
static TextLayer *s_prayer_name_layer;
static TextLayer *s_counter_layer;
static TextLayer *s_subtitle_layer;

// ── Completion screen ─────────────────────────────────────────────────────────
static Window    *s_complete_window;
static TextLayer *s_complete_label;

// ── Jump-to menu ──────────────────────────────────────────────────────────────
static Window          *s_jump_window;
static SimpleMenuLayer *s_jump_layer;
#define JUMP_ITEMS 7
static SimpleMenuItem    s_jump_items[JUMP_ITEMS];
static SimpleMenuSection s_jump_section[1];

static char s_counter_buf[16];
static char s_header_buf[48];

extern RosaryState g_state;

void save_rosary_state(void);
void clear_rosary_state(void);

// ── helpers: find seq_index for each jump target ──────────────────────────────
static int prv_seq_for_global_step(int gs) {
  for (int i = 0; i < ROSARY_SEQ_LEN; i++) {
    if ((int)g_sequence[i].global_step == gs) return i;
  }
  return 0;
}

// ── Content update ────────────────────────────────────────────────────────────
static void prv_update_header(void) {
  const RosaryStep *step = &g_sequence[g_state.seq_index];
  if (step->mystery_index != NO_MYSTERY) {
    snprintf(s_header_buf, sizeof(s_header_buf), "%s %d",
             lang_mystery_family_short(g_state.mystery),
             (int)step->mystery_index + 1);
  } else {
    snprintf(s_header_buf, sizeof(s_header_buf), "%s",
             step->global_step == 1
               ? lang_ui_introduction()
               : lang_ui_conclusion());
  }
  window_base_set_title(s_header_buf);
}

static void update_content(void) {
  prv_update_header();
  const RosaryStep *step = &g_sequence[g_state.seq_index];

  if (step->prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
    text_layer_set_text(s_prayer_name_layer,
      lang_mystery_name(g_state.mystery, step->mystery_index));
    text_layer_set_text(s_counter_layer, "");
    if (s_subtitle_layer)
      text_layer_set_text(s_subtitle_layer, lang_ui_pause_reflection());
  } else if (step->hail_mary_count > 0) {
    text_layer_set_text(s_prayer_name_layer,
      lang_prayer_title(step->prayer_type));
    snprintf(s_counter_buf, sizeof(s_counter_buf),
             "%d / 10", step->hail_mary_count);
    text_layer_set_text(s_counter_layer, s_counter_buf);
    if (s_subtitle_layer) text_layer_set_text(s_subtitle_layer, "");
  } else {
    text_layer_set_text(s_prayer_name_layer,
      lang_prayer_title(step->prayer_type));
    text_layer_set_text(s_counter_layer, "");
    if (s_subtitle_layer) text_layer_set_text(s_subtitle_layer, "");
  }
}

// ── Refresh ───────────────────────────────────────────────────────────────────
static void prv_refresh_layers(void) {
  update_content();
  window_base_refresh();
}

// ── Completion screen ─────────────────────────────────────────────────────────
static void prv_go_to_main_menu(void) {
  window_stack_pop_all(true);
}

static void complete_select_or_down(ClickRecognizerRef recognizer, void *ctx) {
  prv_go_to_main_menu();
}

static void complete_click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_SELECT, complete_select_or_down);
  window_single_click_subscribe(BUTTON_ID_DOWN,   complete_select_or_down);
  window_single_click_subscribe(BUTTON_ID_BACK,   complete_select_or_down);
}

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

static void complete_window_unload(Window *window) {
  text_layer_destroy(s_complete_label);
  s_complete_label = NULL;
  window_destroy(s_complete_window);
  s_complete_window = NULL;
}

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
static void jump_item_selected(int index, void *ctx) {
  int gs = (index == 0) ? 1 : (index == 6) ? 7 : index + 1;
  g_state.seq_index = (uint16_t)prv_seq_for_global_step(gs);
  save_rosary_state();
  window_stack_pop(true);
  prv_refresh_layers();
}

static void jump_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  const char *mystery_short[] = { "Joyful", "Sorrowful", "Glorious", "Luminous" };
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

static void jump_window_unload(Window *window) {
  simple_menu_layer_destroy(s_jump_layer);
  s_jump_layer = NULL;
  window_destroy(s_jump_window);
  s_jump_window = NULL;
}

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
static void advance_seq_index(void) {
  if (g_state.seq_index < ROSARY_SEQ_LEN - 1) {
    g_state.seq_index++;
    if (!g_settings.fatima_included &&
        g_sequence[g_state.seq_index].prayer_type == PRAYER_FATIMA &&
        g_state.seq_index < ROSARY_SEQ_LEN - 1) {
      g_state.seq_index++;
    }
  }
}

static void retreat_seq_index(void) {
  if (g_state.seq_index > 0) {
    g_state.seq_index--;
    if (!g_settings.fatima_included &&
        g_sequence[g_state.seq_index].prayer_type == PRAYER_FATIMA &&
        g_state.seq_index > 0) {
      g_state.seq_index--;
    }
  }
}

static void down_click(ClickRecognizerRef recognizer, void *ctx) {
  if (g_state.seq_index >= ROSARY_SEQ_LEN - 1) {
    prv_show_complete();
    return;
  }
  advance_seq_index();
  prv_refresh_layers();
  save_rosary_state();

  if (g_settings.vibration_enabled) {
    const RosaryStep *step = &g_sequence[g_state.seq_index];
    bool boundary = (step->local_step == 0 ||
                     step->local_step == step->local_total - 1);
    if (boundary) {
      vibes_long_pulse();
    } else {
      vibes_short_pulse();
    }
  }
}

static void up_click(ClickRecognizerRef recognizer, void *ctx) {
  retreat_seq_index();
  prv_refresh_layers();
  save_rosary_state();
}

static void up_long_click(ClickRecognizerRef recognizer, void *ctx) {
  const RosaryStep *step = &g_sequence[g_state.seq_index];
  int first = (int)g_state.seq_index - (int)step->local_step;
  if (first < 0) first = 0;
  g_state.seq_index = (uint16_t)first;
  prv_refresh_layers();
  save_rosary_state();
}

static void select_click(ClickRecognizerRef recognizer, void *ctx) {
#if !defined(PBL_PLATFORM_APLITE) && !defined(PBL_PLATFORM_DIORITE)
  const RosaryStep *step = &g_sequence[g_state.seq_index];
  reader_window_prepare(true, step->prayer_type);
  window_stack_push(reader_window_get(), true);
#endif
}

static void select_long_click(ClickRecognizerRef recognizer, void *ctx) {
  prv_show_jump_menu();
}

static void back_click(ClickRecognizerRef recognizer, void *ctx) {
  save_rosary_state();
  window_stack_pop(true);
}

static void click_config_provider(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_DOWN,   down_click);
  window_single_click_subscribe(BUTTON_ID_UP,     up_click);
  window_long_click_subscribe(BUTTON_ID_UP,    700, up_long_click,      NULL);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_long_click_subscribe(BUTTON_ID_SELECT, 700, select_long_click, NULL);
  window_single_click_subscribe(BUTTON_ID_BACK,   back_click);
}

// ── Theme application ─────────────────────────────────────────────────────────
static void prv_apply_theme(void) {
  ThemeColors tc = theme_get_colors();
  window_base_apply_theme(s_window);
  text_layer_set_text_color(s_prayer_name_layer, tc.primary);
  text_layer_set_text_color(s_counter_layer,     tc.accent);
  if (s_subtitle_layer)
    text_layer_set_text_color(s_subtitle_layer,  tc.dim);
}

// ── Window handlers ───────────────────────────────────────────────────────────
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

  window_set_click_config_provider(window, click_config_provider);
  prv_apply_theme();
  update_content();
}

static void window_appear(Window *window) {
  prv_apply_theme();
  prv_refresh_layers();
}

static void window_unload(Window *window) {
  window_base_unload();
  text_layer_destroy(s_prayer_name_layer);
  text_layer_destroy(s_counter_layer);
  if (s_subtitle_layer) text_layer_destroy(s_subtitle_layer);
}

// ── Public API ────────────────────────────────────────────────────────────────
void tracker_window_create(void) {
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){
    .load   = window_load,
    .appear = window_appear,
    .unload = window_unload,
  });
}

void tracker_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

Window *tracker_window_get(void) {
  return s_window;
}

void tracker_window_refresh(void) {
  if (s_window && window_is_loaded(s_window)) {
    prv_refresh_layers();
  }
}

void tracker_advance(void) {
  advance_seq_index();
  save_rosary_state();
  tracker_window_refresh();
}
