#include "window_base.h"
#include "theme.h"
#include "rosary_data.h"
#include <pebble.h>

// ── External state ────────────────────────────────────────────────────────────
extern RosaryState   g_state;
extern AppSettings   g_settings;

// ── Layout constants (rectangular) ───────────────────────────────────────────
#define ROSARY_COL_W  18
#define BEAD_STRIP_W  12
#define TITLE_H       22
#define TITLE_Y        4
#define HEADER_H      20
#define HEADER_Y       4

// ── Module-level layer state ──────────────────────────────────────────────────
static Layer     *s_rosary_layer;    // round: bead ring; rect: rosary column
static Layer     *s_decade_layer;   // rect only: right bead strip
static Layer     *s_title_bg_layer; // title bar background (both platforms)
static TextLayer *s_title_layer;    // title text (both platforms)

// ── Integer sqrt (round platforms) ───────────────────────────────────────────
// Params:  n — value to compute the integer square root of
// Returns: floor(sqrt(n))
#ifdef PBL_ROUND
static uint32_t prv_isqrt(uint32_t n) {
  if (n == 0) return 0;
  uint32_t x = n;
  uint32_t y = (x + 1) / 2;
  while (y < x) { x = y; y = (x + n / x) / 2; }
  return x;
}
#endif

// ── Trig helper (round platforms) ────────────────────────────────────────────
// Converts a polar coordinate (center, radius, angle) to a Cartesian GPoint.
// Params:  center — origin of the circle
//          R      — radius in pixels
//          angle  — angle in TRIG_MAX_ANGLE units, 0 = top, increasing clockwise
// Returns: GPoint at the specified position on the circle
#ifdef PBL_ROUND
static GPoint prv_angle_to_point(GPoint center, int R, int32_t angle) {
  int32_t a = angle + TRIG_MAX_ANGLE / 2;
  int32_t s = sin_lookup(a);
  int32_t c = cos_lookup(a);
  int x = center.x + (int)(R * s / TRIG_MAX_RATIO);
  int y = center.y - (int)(R * c / TRIG_MAX_RATIO);
  return GPoint(x, y);
}
#endif

// ── Forward declarations ──────────────────────────────────────────────────────
#ifdef PBL_ROUND
static GColor prayer_type_color(PrayerType type);
#endif

// ── Drawing: progress bar ─────────────────────────────────────────────────────
// Draws a horizontal row of n_total bead segments inside frame.
// Segments before active_index are filled with bead_done; active_index with
// colors[i] (or bead_active if colors is NULL); future segments are outlines.
// Params:  ctx          — graphics context
//          frame        — bounding rect for the entire bar
//          n_total      — total number of segments
//          active_index — index of the currently active segment (0-based)
//          colors       — per-segment fill colors, or NULL to use bead_active
// Returns: void
void draw_progress_bar(GContext *ctx, GRect frame, int n_total, int active_index,
                       const GColor *colors) {
  if (n_total <= 0) return;
  ThemeColors tc = theme_get_colors();
  int total_w = frame.size.w;
  int h = frame.size.h;
  int y = frame.origin.y;
  int x0 = frame.origin.x;

  for (int i = 0; i < n_total; i++) {
    int seg_x = x0 + (i * (total_w - (n_total - 1))) / n_total + i;
    int next_x = x0 + ((i + 1) * (total_w - (n_total - 1))) / n_total + (i + 1);
    int seg_w = next_x - seg_x - 1;
    if (seg_w < 1) seg_w = 1;
    GRect seg = GRect(seg_x, y, seg_w, h);
    GColor col = colors ? colors[i] : tc.bead_active;

    if (i < active_index) {
      graphics_context_set_fill_color(ctx, tc.bead_done);
      graphics_fill_rect(ctx, seg, 1, GCornersAll);
    } else if (i == active_index) {
      graphics_context_set_fill_color(ctx, col);
      graphics_fill_rect(ctx, seg, 1, GCornersAll);
    } else {
      graphics_context_set_stroke_color(ctx, tc.bead_border);
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_rect(ctx, seg);
    }
  }
}

// ── Drawing: rosary column and bead strip (rect only) ────────────────────────
#ifndef PBL_ROUND

// Draws the left rosary column showing 8 sections (5 decades + intro + conclusion + cross).
// Each section is filled (done/active) or outlined (future) based on active_global_step.
// Params:  ctx                — graphics context
//          frame              — bounding rect of the column (full screen height)
//          active_global_step — current global step index (0–7) into the rosary
// Returns: void
static void prv_draw_rosary_column(GContext *ctx, GRect frame, int active_global_step) {
  int x = frame.origin.x;
  int y = frame.origin.y;
  int w = frame.size.w;
  int h = frame.size.h;
  ThemeColors tc = theme_get_colors();

  graphics_context_set_fill_color(ctx, tc.title_bg);
  graphics_fill_rect(ctx, frame, 0, GCornerNone);

  int cross_h = 18;
  int concl_h = 14;
  int intro_h = 14;
  int remaining = h - cross_h - concl_h - intro_h - 6;
  int decade_h = remaining / 5;
  if (decade_h < 8) decade_h = 8;

  #define SEC_COLOR(ss) \
    ((active_global_step > (ss))  ? tc.bead_done   : \
     (active_global_step == (ss)) ? tc.bead_active : GColorClear)

  int cx = x + w / 2;
  int cur_y = y;

  for (int step = 6; step >= 2; step--) {
    GColor fill = SEC_COLOR(step);
    GRect seg = GRect(x + 1, cur_y, w - 2, decade_h);
    if (!gcolor_equal(fill, GColorClear)) {
      graphics_context_set_fill_color(ctx, fill);
      graphics_fill_rect(ctx, seg, 3, GCornersAll);
    } else {
      graphics_context_set_stroke_color(ctx, tc.bead_border);
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_round_rect(ctx, seg, 3);
    }
    cur_y += decade_h + 1;
  }

  { GColor fill = SEC_COLOR(1);
    GRect seg = GRect(x + 1, cur_y, w - 2, intro_h);
    if (!gcolor_equal(fill, GColorClear)) {
      graphics_context_set_fill_color(ctx, fill);
      graphics_fill_rect(ctx, seg, 3, GCornersAll);
    } else {
      graphics_context_set_stroke_color(ctx, tc.bead_border);
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_round_rect(ctx, seg, 3);
    }
    cur_y += intro_h + 1;
  }

  { GColor fill = SEC_COLOR(7);
    GRect seg = GRect(x + 1, cur_y, w - 2, concl_h);
    if (!gcolor_equal(fill, GColorClear)) {
      graphics_context_set_fill_color(ctx, fill);
      graphics_fill_rect(ctx, seg, 3, GCornersAll);
    } else {
      graphics_context_set_stroke_color(ctx, tc.bead_border);
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_round_rect(ctx, seg, 3);
    }
    cur_y += concl_h + 1;
  }

  { int cross_y = cur_y + 1;
    graphics_context_set_stroke_color(ctx, tc.bead_active);
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_line(ctx, GPoint(cx, cross_y), GPoint(cx, cross_y + cross_h - 2));
    int horiz_y = cross_y + (cross_h - 2) / 3;
    graphics_draw_line(ctx, GPoint(x + 1, horiz_y), GPoint(x + w - 2, horiz_y));
  }

  #undef SEC_COLOR
}

// Draws the right bead strip showing the beads for the current decade.
// Beads before active_index are filled (done); active_index filled (active);
// future beads are outlines.
// Params:  ctx          — graphics context
//          frame        — bounding rect of the strip (full screen height)
//          n_total      — total beads in the current section (e.g. 10 for a decade)
//          active_index — index of the currently active bead (0-based)
// Returns: void
static void prv_draw_bead_strip(GContext *ctx, GRect frame, int n_total, int active_index) {
  if (n_total <= 0) return;
  ThemeColors tc = theme_get_colors();

  graphics_context_set_fill_color(ctx, tc.title_bg);
  graphics_fill_rect(ctx, frame, 0, GCornerNone);

  int cx = frame.origin.x + frame.size.w / 2;
  int total_h = frame.size.h;
  int diam = (total_h - (n_total - 1)) / n_total;
  if (diam < 2) diam = 2;
  if (diam > 8) diam = 8;
  int r = diam / 2;
  int strip_h = n_total * diam + (n_total - 1);
  int start_y = frame.origin.y + (total_h - strip_h) / 2;

  for (int i = 0; i < n_total; i++) {
    int bead_cy = start_y + i * (diam + 1) + r;
    GPoint center = GPoint(cx, bead_cy);
    graphics_context_set_stroke_color(ctx, tc.bead_border);
    if (i < active_index) {
      graphics_context_set_fill_color(ctx, tc.bead_done);
      graphics_fill_circle(ctx, center, r);
    } else if (i == active_index) {
      graphics_context_set_fill_color(ctx, tc.bead_active);
      graphics_fill_circle(ctx, center, r);
    } else {
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_circle(ctx, center, r);
    }
  }
}

#endif /* !PBL_ROUND */

// ── Drawing: rosary ring (round) ──────────────────────────────────────────────
// Draws the full rosary ring: annulus background, cross, and all 77 beads.
// All geometry is derived from center.x (screen half-width) so it adapts to
// any square round platform without hardcoded sizes.
//
// Geometry derivation:
//   screen_r     = center.x             — pixels from center to screen edge
//   bead_r_large = is_gabbro ? 5 : 4    — large bead radius (mystery + hail holy queen);
//                                          5px on Gabbro (screen_r >= 130), 4px on Chalk
//   bead_r_small = is_gabbro ? 3 : 2    — small bead radius
//   R            = screen_r - bead_r_large - 1
//                                       — bead track center; outer bead edge is
//                                          exactly 1px from the screen border
//   inner_r      = R - bead_r_large - 1 — inner edge of the annulus; 1px inside
//                                          the inner bead edge
//   ring_w       = screen_r - inner_r   — total annulus band width
//
// Params:  ctx       — graphics context
//          center    — screen center point (cx, cy); center.x == half screen width
//          seq_index — index of the currently active bead in g_sequence (0-based)
//          clockwise — if true, beads are laid out clockwise; otherwise counter-clockwise
// Returns: void
#ifdef PBL_ROUND
static void prv_draw_rosary_ring(GContext *ctx, GPoint center,
                                 int seq_index, bool clockwise) {
  ThemeColors tc = theme_get_colors();

  int screen_r     = center.x;
  bool is_gabbro   = (screen_r >= 130);
  int bead_r_large = is_gabbro ? 5 : 4;
  int bead_r_small = is_gabbro ? 3 : 2;
  int R       = screen_r - bead_r_large - 1;
  int inner_r = R - bead_r_large - 1;
  int ring_w  = screen_r - inner_r;

  // Annulus background: stroke a circle whose center line sits midway through
  // the band; stroke width equals ring_w so it fills the full annulus.
  // Fill is GColorClear — window background shows through the center.
  graphics_context_set_stroke_color(ctx, tc.title_bg);
  graphics_context_set_stroke_width(ctx, ring_w);
  graphics_context_set_fill_color(ctx, GColorClear);
  graphics_draw_circle(ctx, center, inner_r + ring_w / 2);

  // Cross at angle 0 (bottom), in bead_active color
  { int bar_h = bead_r_large + 4;
    int arm_w = bead_r_large - 1;
    int cross_R = R - bead_r_large - 3;
    GPoint cross_c = prv_angle_to_point(center, cross_R, 0);
    graphics_context_set_stroke_color(ctx, tc.bead_active);
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_line(ctx,
      GPoint(cross_c.x, cross_c.y - bar_h),
      GPoint(cross_c.x, cross_c.y + 2));
    int horiz_y = cross_c.y - bar_h + (bar_h * 2 / 5);
    graphics_draw_line(ctx,
      GPoint(cross_c.x - arm_w, horiz_y),
      GPoint(cross_c.x + arm_w, horiz_y));
  }

  // All 77 beads
  for (int i = 0; i < ROSARY_SEQ_LEN; i++) {
    int32_t bead_angle = ((int32_t)i * TRIG_MAX_ANGLE + TRIG_MAX_ANGLE / 2) / ROSARY_SEQ_LEN;
    if (clockwise) bead_angle = -bead_angle;
    GPoint pt = prv_angle_to_point(center, R, bead_angle);

    PrayerType ptype = g_sequence[i].prayer_type;
    GColor col = prayer_type_color(ptype);
    bool is_large = (ptype == PRAYER_ANNOUNCE_MYSTERY || ptype == PRAYER_HAIL_HOLY_QUEEN);
    int r = is_large ? bead_r_large : bead_r_small;

    graphics_context_set_stroke_color(ctx, tc.bead_border);
    if (i < seq_index) {
      graphics_context_set_fill_color(ctx, tc.bead_done);
      graphics_fill_circle(ctx, pt, r);
    } else if (i == seq_index) {
      graphics_context_set_stroke_color(ctx, tc.bead_active);
      graphics_context_set_fill_color(ctx, col);
      graphics_fill_circle(ctx, pt, r);
    } else {
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_circle(ctx, pt, r);
    }
  }
}
#endif /* PBL_ROUND */

// ── Layer update procs ────────────────────────────────────────────────────────

// Layer update proc for s_rosary_layer on round screens.
// Derives screen center from layer bounds and delegates to prv_draw_rosary_ring.
// Params:  layer — the layer being redrawn (full-screen bounds)
//          ctx   — graphics context
// Returns: void
#ifdef PBL_ROUND
static void prv_rosary_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  int w = bounds.size.w;
  GPoint center = GPoint(w / 2, bounds.size.h / 2);
  prv_draw_rosary_ring(ctx, center,
                       (int)g_state.seq_index,
                       g_settings.bead_direction == BEAD_DIR_CW);
}
#else

// Layer update proc for s_rosary_layer on rect screens (left column).
// Params:  layer — the column layer (ROSARY_COL_W wide, full screen height)
//          ctx   — graphics context
// Returns: void
static void prv_rosary_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  const RosaryStep *step = &g_sequence[g_state.seq_index];
  prv_draw_rosary_column(ctx, bounds, (int)step->global_step);
}

// Layer update proc for s_decade_layer on rect screens (right bead strip).
// Params:  layer — the strip layer (BEAD_STRIP_W wide, full screen height)
//          ctx   — graphics context
// Returns: void
static void prv_decade_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  const RosaryStep *step = &g_sequence[g_state.seq_index];
  int n      = step->local_total;
  int active = step->local_step;
  prv_draw_bead_strip(ctx, bounds, n, active);
}

#endif

// Layer update proc for s_title_bg_layer (both platforms).
// Fills the title bar area with tc.title_bg.
// Params:  layer — the title background layer
//          ctx   — graphics context
// Returns: void
static void prv_title_bg_update(Layer *layer, GContext *ctx) {
  ThemeColors tc = theme_get_colors();
  GRect bounds = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, tc.title_bg);
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);
}


// ── Public API ────────────────────────────────────────────────────────────────

// Creates and adds all structural layers (title bar, title text, bead tracker).
// Must be called from window_load(). Returns a layout descriptor so callers
// can place their own content layers in the remaining space.
//
// Layer order (bottom to top):
//   s_title_bg_layer → s_title_layer → s_rosary_layer [→ s_decade_layer on rect]
//
// Params:  window    — the window being loaded
//          show_ring — if true, the bead tracker ring/column/strip is drawn
//          title     — string to display in the title bar (must remain valid for
//                      the window's lifetime; not copied)
// Returns: WindowBaseLayout with content_rect, content_w, scroll_h
WindowBaseLayout window_base_load(Window *window, bool show_ring, const char *title) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  int bw = bounds.size.w;
  int bh = bounds.size.h;

  WindowBaseLayout layout;

#ifdef PBL_ROUND
  // ── Round layout ─────────────────────────────────────────────────────────────
  // Geometry mirrors prv_draw_rosary_ring so title/content align with the ring.
  int cx       = bw / 2;
  int cy       = bh / 2;
  int screen_r = cx;
  bool is_gabbro = (screen_r >= 130);
  int bead_rl  = is_gabbro ? 5 : 4;
  int R        = screen_r - bead_rl - 1;
  int inner_r  = R - bead_rl - 1;

  int title_y_val = cy - inner_r + 4;
  int title_bar_h = title_y_val + HEADER_H + 2;

  // Layer order: s_title_bg_layer → s_title_layer → s_rosary_layer
  s_title_bg_layer = layer_create(GRect(0, 0, bw, title_bar_h));
  layer_set_update_proc(s_title_bg_layer, prv_title_bg_update);
  layer_add_child(root, s_title_bg_layer);

  GRect title_rect = GRect(cx - inner_r, title_y_val, inner_r * 2, TITLE_H);
  ThemeColors tc = theme_get_colors();
  s_title_layer = text_layer_create(title_rect);
  text_layer_set_background_color(s_title_layer, GColorClear);
  text_layer_set_text_color(s_title_layer, tc.primary);
  text_layer_set_font(s_title_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_text_alignment(s_title_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_title_layer, GTextOverflowModeTrailingEllipsis);
  text_layer_set_text(s_title_layer, title ? title : "");
  layer_add_child(root, text_layer_get_layer(s_title_layer));

  if (show_ring) {
    s_rosary_layer = layer_create(bounds);
    layer_set_update_proc(s_rosary_layer, prv_rosary_update);
    layer_add_child(root, s_rosary_layer);
  } else {
    s_rosary_layer = NULL;
  }
  s_decade_layer = NULL;

  // Content: chord-width rectangle below title, stopping before ring bottom
  int scroll_y = title_y_val + TITLE_H + 2;
  int dy_top   = cy - scroll_y;
  int chord_half = (int)prv_isqrt(
    (uint32_t)(inner_r * inner_r > (uint32_t)(dy_top * dy_top)
               ? (uint32_t)(inner_r * inner_r) - (uint32_t)(dy_top * dy_top)
               : 0));
  int content_w = chord_half * 2;
  int scroll_h  = (cy + inner_r) - scroll_y - (bead_rl + 8);

  layout.content_rect = GRect(cx - chord_half, scroll_y, content_w, scroll_h);
  layout.content_w    = content_w;
  layout.scroll_h     = scroll_h;

#else
  // ── Rectangular layout ────────────────────────────────────────────────────────
  int col_x     = 0;
  int strip_x   = bw - BEAD_STRIP_W;
  int content_x = ROSARY_COL_W + 2;
  int content_w = strip_x - content_x - 2;

  int title_bar_h = HEADER_Y + HEADER_H + 2;

  // Layer order: s_title_bg_layer → s_title_layer → s_rosary_layer → s_decade_layer
  s_title_bg_layer = layer_create(GRect(0, 0, bw, title_bar_h));
  layer_set_update_proc(s_title_bg_layer, prv_title_bg_update);
  layer_add_child(root, s_title_bg_layer);

  GRect title_rect = GRect(show_ring ? (ROSARY_COL_W + 2) : 2,
                           TITLE_Y,
                           show_ring ? (bw - ROSARY_COL_W - BEAD_STRIP_W - 4) : (bw - 4),
                           HEADER_H);
  ThemeColors tc = theme_get_colors();
  s_title_layer = text_layer_create(title_rect);
  text_layer_set_background_color(s_title_layer, GColorClear);
  text_layer_set_text_color(s_title_layer, tc.primary);
  text_layer_set_font(s_title_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_text_alignment(s_title_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_title_layer, GTextOverflowModeTrailingEllipsis);
  text_layer_set_text(s_title_layer, title ? title : "");
  layer_add_child(root, text_layer_get_layer(s_title_layer));

  if (show_ring) {
    s_rosary_layer = layer_create(GRect(col_x, 0, ROSARY_COL_W, bh));
    layer_set_update_proc(s_rosary_layer, prv_rosary_update);
    layer_add_child(root, s_rosary_layer);

    s_decade_layer = layer_create(GRect(strip_x, 0, BEAD_STRIP_W, bh));
    layer_set_update_proc(s_decade_layer, prv_decade_update);
    layer_add_child(root, s_decade_layer);
  } else {
    s_rosary_layer = NULL;
    s_decade_layer = NULL;
    content_x = 2;
    content_w = bw - 4;
  }

  int content_y = HEADER_Y + HEADER_H + 4;
  int content_h = bh - content_y - 4;
  layout.content_rect = GRect(content_x, content_y, content_w, content_h);
  layout.content_w    = content_w;
  layout.scroll_h     = content_h;
#endif

  return layout;
}

// Destroys all layers created by window_base_load().
// Must be called from window_unload().
// Params:  none
// Returns: void
void window_base_unload(void) {
  if (s_title_layer)    { text_layer_destroy(s_title_layer);   s_title_layer    = NULL; }
  if (s_title_bg_layer) { layer_destroy(s_title_bg_layer);     s_title_bg_layer = NULL; }
  if (s_rosary_layer)   { layer_destroy(s_rosary_layer);       s_rosary_layer   = NULL; }
  if (s_decade_layer)   { layer_destroy(s_decade_layer);       s_decade_layer   = NULL; }
}

// Marks the bead tracker layers dirty so they redraw.
// Call after g_state.seq_index changes (e.g. on bead advance).
// Params:  none
// Returns: void
void window_base_refresh(void) {
  if (s_rosary_layer)  layer_mark_dirty(s_rosary_layer);
  if (s_decade_layer)  layer_mark_dirty(s_decade_layer);
}

// Updates window background color and marks all structural layers dirty.
// Call from window_appear() and whenever the theme changes.
// Params:  window — the window whose background color to update
// Returns: void
void window_base_apply_theme(Window *window) {
  ThemeColors tc = theme_get_colors();
  window_set_background_color(window, tc.background);
  if (s_title_layer)    text_layer_set_text_color(s_title_layer, tc.primary);
  if (s_title_bg_layer) layer_mark_dirty(s_title_bg_layer);
  if (s_rosary_layer)   layer_mark_dirty(s_rosary_layer);
  if (s_decade_layer)   layer_mark_dirty(s_decade_layer);
}

// Updates the title text shown in the title bar.
// The string must remain valid as long as the window is visible.
// Params:  title — new title string, or NULL to clear
// Returns: void
void window_base_set_title(const char *title) {
  if (s_title_layer) text_layer_set_text(s_title_layer, title ? title : "");
}

// ── Color helpers (round only) ────────────────────────────────────────────────

// Returns the fill color for a bead of the given prayer type (color platforms only).
// On B&W platforms, returns bead_active from the current theme.
// Params:  type — the PrayerType of the bead
// Returns: GColor to use as the bead fill
#ifdef PBL_ROUND
static GColor prayer_type_color(PrayerType type) {
#ifdef PBL_COLOR
  switch (type) {
    case PRAYER_SIGN_OF_CROSS:      return GColorYellow;
    case PRAYER_OPENING_INVOCATION: return GColorLightGray;
    case PRAYER_ANNOUNCE_MYSTERY:   return GColorCyan;
    case PRAYER_OUR_FATHER:         return GColorMagenta;
    case PRAYER_HAIL_MARY:          return GColorTiffanyBlue;
    case PRAYER_GLORY_BE:           return GColorOrange;
    case PRAYER_FATIMA:             return GColorMelon;
    case PRAYER_HAIL_HOLY_QUEEN:    return GColorYellow;
    case PRAYER_CLOSING_DIALOGUE:   return GColorLightGray;
    case PRAYER_LITANY_OF_LORETO:   return GColorCadetBlue;
    default:                        return GColorWhite;
  }
#else
  return theme_get_colors().bead_active;
#endif
}
#endif /* PBL_ROUND */
