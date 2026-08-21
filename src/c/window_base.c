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
#define TITLE_H       28
#define TITLE_Y        4
#define HEADER_H      26
#define HEADER_Y       4
#define TITLE_FONT_KEY FONT_KEY_GOTHIC_24_BOLD

// ── Title marquee scrolling ───────────────────────────────────────────────────
#define TITLE_SCROLL_STEP_PX   3
#define TITLE_SCROLL_TICK_MS   60
#define TITLE_SCROLL_PAUSE_MS  900

// ── Module-level layer state ──────────────────────────────────────────────────
/** Root layer of the window currently loaded via window_base_load(); this SDK has no
 *  layer_get_parent(), so it's cached here for window_base_raise_ring_to_front(). */
static Layer     *s_root_layer;
/** Bead ring layer (round) or rosary column layer (rectangular). */
static Layer     *s_rosary_layer;
/** Decade bead strip layer (rectangular platforms only). */
static Layer     *s_decade_layer;
/** Title bar background layer (both platforms). */
static Layer     *s_title_bg_layer;
/** Fill color for s_title_bg_layer, cached from the ThemeColors last passed to
 *  window_base_apply_theme_colors() — callers (e.g. the Reader in Daily Readings mode) may
 *  pass a palette other than theme_get_colors() (theme_get_colors_neutral()), and the title
 *  bar's background must track whichever one was actually applied, same as the title text
 *  color already does, rather than always recomputing the standard theme. */
static GColor     s_title_bg_color;
/** Clipping container for the title text layer; sized to the visible title bar area so a
 *  wider-than-visible title layer (marquee scrolling) doesn't bleed into neighboring layers. */
static Layer     *s_title_clip_layer;
/** Title text layer (both platforms); child of s_title_clip_layer. */
static TextLayer *s_title_layer;
/** Timer driving the title marquee animation, or NULL when the title fits and isn't scrolling. */
static AppTimer   *s_title_scroll_timer;
/** Current x offset of s_title_layer within s_title_clip_layer (<= 0). */
static int         s_title_scroll_x;
/** Leftmost x offset reachable while scrolling (<= 0); 0 when the title isn't scrolling. */
static int         s_title_scroll_min;
/** Scroll direction: -1 while moving left, +1 while bouncing back right. */
static int         s_title_scroll_dir;
/** Size of the visible title-bar clip window (local coordinates). */
static GSize        s_title_visible_size;

// ── Integer sqrt (round platforms) ───────────────────────────────────────────
#ifdef PBL_ROUND
/**
 * @brief Compute the integer square root of n using Newton's method.
 * @details Iterates until convergence; returns 0 for n=0.  Used on round platforms
 *          to compute chord half-widths for the content area inside the bead ring.
 * @param n Non-negative integer value.
 * @return floor(sqrt(n)).
 */
static uint32_t prv_isqrt(uint32_t n) {
  if (n == 0) return 0;
  uint32_t x = n;
  uint32_t y = (x + 1) / 2;
  while (y < x) { x = y; y = (x + n / x) / 2; }
  return x;
}

/**
 * @brief Return the ring's inner-circle chord half-width (px from screen center) at
 *        absolute screen row y.
 * @details Mirrors the same geometry window_base_load() and prv_draw_rosary_ring() use for
 *          the ring's inner boundary.  A rectangle sized for one row's chord is NOT safe at
 *          every row — the true chord narrows again away from the vertical center in both
 *          directions — so callers that must position an element at a specific height
 *          without overlapping the bead ring or being clipped by the round bezel (e.g. the
 *          Reader's scroll arrows) should measure at their own actual row instead of
 *          assuming a shared rect's fixed width applies everywhere.
 * @param y Absolute screen row, same coordinate space as window_base_load()'s content_rect.
 * @return Chord half-width in pixels, or 0 if y is outside the inner circle entirely.
 */
int window_base_round_chord_half_at_y(int y) {
  if (!s_root_layer) return 0;
  GRect bounds = layer_get_bounds(s_root_layer);
  int cx = bounds.size.w / 2;
  int cy = bounds.size.h / 2;
  int screen_r = cx;
  bool is_gabbro = (screen_r >= 130);
  int bead_rl  = is_gabbro ? 5 : 4;
  int R        = screen_r - bead_rl - 1;
  int inner_r  = R - bead_rl - 1;
  int dy = cy - y;
  uint32_t inner_r_sq = (uint32_t)inner_r * (uint32_t)inner_r;
  uint32_t dy_sq      = (uint32_t)(dy * dy);
  return (int)prv_isqrt(inner_r_sq > dy_sq ? inner_r_sq - dy_sq : 0);
}
#endif

// ── Trig helper (round platforms) ────────────────────────────────────────────
#ifdef PBL_ROUND
/**
 * @brief Convert a polar coordinate to a Cartesian GPoint on a circle.
 * @details Applies sin/cos lookup with angle offset so that angle=0 maps to the top
 *          of the circle and angles increase clockwise.  The TRIG_MAX_ANGLE / 2 offset
 *          accounts for the Pebble trig convention (0 = right, positive = counter-CW).
 * @param center Origin of the circle in screen coordinates.
 * @param R      Radius in pixels.
 * @param angle  Angle in TRIG_MAX_ANGLE units (0 = top, increasing clockwise).
 * @return GPoint at the specified polar position.
 */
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

// ── Drawing: rosary column and bead strip (rect only) ────────────────────────
#ifndef PBL_ROUND

/**
 * @brief Draw the left rosary column: cross + intro bar + 5 decades + conclusion bar.
 * @details Renders top-to-bottom in chronological rosary order: the cross symbol first,
 *          then the intro bar (segment 1), then decades 1→5 (segments 2→6), then the
 *          conclusion bar (segment 7).  This keeps forward progress (Down button) always
 *          moving the highlighted segment further down the screen, matching the right
 *          bead strip and the physical Up/Down button layout.
 *          Each segment is filled with bead_done, bead_active, or outlined with
 *          bead_border depending on how active_global compares to the segment index.
 *          The cross color mirrors active/done/future based on chapter_index/local_step.
 * @param ctx           Graphics context.
 * @param frame         Full bounding rect of the column layer.
 * @param chapter_index 0=intro, 1–5=decades, 6=conclusion (RosaryStep.chapter_index).
 * @param local_step    0-based step within the current chapter (used for cross state).
 * @return void
 */
static void prv_draw_rosary_column(GContext *ctx, GRect frame,
                                   int chapter_index, int local_step) {
  int x = frame.origin.x;
  int y = frame.origin.y;
  int w = frame.size.w;
  int h = frame.size.h;
  ThemeColors tc = theme_get_colors();

  graphics_context_set_fill_color(ctx, tc.title_bg);
  graphics_fill_rect(ctx, frame, 0, GCornerNone);

  int cross_h  = 18;
  int concl_h  = 14;
  int intro_h  = 14;
  int remaining = h - cross_h - concl_h - intro_h - 6;
  int decade_h  = remaining / 5;
  if (decade_h < 8) decade_h = 8;

  // SEC_COLOR: ch is the chapter_index of the segment being drawn (1=intro, 2-6=decades, 7=conclusion)
  // active_global = chapter_index + 1 (1-based for the column)
  int active_global = chapter_index + 1;
  #define SEC_COLOR(ss) \
    ((active_global > (ss))  ? tc.bead_done   : \
     (active_global == (ss)) ? tc.bead_active : GColorClear)

  int cx    = x + w / 2;
  int cur_y = y;

  // Cross: active when on intro step 0, done once past the intro, future otherwise
  { int cross_y = cur_y + 1;
    GColor cross_col;
    if (chapter_index == 0 && local_step == 0) {
      cross_col = tc.bead_active;  // currently on cross step
    } else if (chapter_index > 0) {
      cross_col = tc.bead_done;    // past the intro
    } else {
      cross_col = tc.bead_border;  // not yet reached (shouldn't happen at seq_index=0)
    }
    graphics_context_set_stroke_color(ctx, cross_col);
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_line(ctx, GPoint(cx, cross_y), GPoint(cx, cross_y + cross_h - 2));
    int horiz_y = cross_y + (cross_h - 2) / 3;
    graphics_draw_line(ctx, GPoint(x + 1, horiz_y), GPoint(x + w - 2, horiz_y));
    cur_y += cross_h + 1;
  }

  // Intro bar (segment 1)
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

  // Decades 1→5 (drawn top to bottom as segments 2→6)
  for (int step = 2; step <= 6; step++) {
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

  // Conclusion bar (segment 7)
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
  }

  #undef SEC_COLOR
}

/**
 * @brief Draw the right bead strip showing the physical beads for the current section.
 * @details Draws n_total equally-spaced circles vertically centred in frame.  Bead
 *          diameter is clamped to 2–8 px.  Beads before active_index are filled bead_done;
 *          the active bead is filled bead_active; beads after are outlined with bead_border.
 *          active_index == -1 renders all beads as future; active_index == n_total renders
 *          all as done.  The bead at big_index (if any, e.g. Announce Mystery / Our Father /
 *          Hail Holy Queen) is drawn with a larger radius than the rest, mirroring the
 *          bead_r_large / bead_r_small distinction used on the round-screen ring.
 * @param ctx          Graphics context.
 * @param frame        Bounding rect of the strip (full screen height).
 * @param n_total      Total physical beads in the current section; no-op if <= 0.
 * @param active_index 0-based index of the active bead, -1 for all-future, n_total for all-done.
 * @param big_index    0-based index of the single large bead in this section, or -1 if none.
 * @return void
 */
static void prv_draw_bead_strip(GContext *ctx, GRect frame, int n_total, int active_index,
                                int big_index) {
  if (n_total <= 0) return;
  ThemeColors tc = theme_get_colors();

  graphics_context_set_fill_color(ctx, tc.title_bg);
  graphics_fill_rect(ctx, frame, 0, GCornerNone);

  int cx = frame.origin.x + frame.size.w / 2;
  int total_h = frame.size.h;
  int diam = (total_h - (n_total - 1)) / n_total;
  if (diam < 2) diam = 2;
  if (diam > 8) diam = 8;
  int r_small = diam / 2;
  int r_big   = r_small + 2;
  if (r_big > 8) r_big = 8;
  int strip_h = n_total * diam + (n_total - 1);
  int start_y = frame.origin.y + (total_h - strip_h) / 2;

  for (int i = 0; i < n_total; i++) {
    int r = (i == big_index) ? r_big : r_small;
    int bead_cy = start_y + i * (diam + 1) + r_small;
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
#ifdef PBL_ROUND
/**
 * @brief Draw the full rosary ring: annulus background, cross, and all beads.
 * @details Draws the annular band via a thick-stroke circle, then the cross symbol at
 *          angle 0 (bottom of ring) colored active/done/future based on seq_index.
 *          Iterates all rosary_seq_len() beads: BEAD_CROSS and BEAD_NONE steps are skipped
 *          (cross symbol serves as the visual for BEAD_CROSS; BEAD_NONE steps share the
 *          previous bead) — mode-independent, so the ring shows the same fixed set of
 *          physical beads in both Traditional and Complete mode, matching the rect decade
 *          strip's fixed bead count.  ANNOUNCE_MYSTERY and OUR_FATHER beads use
 *          bead_r_large; all others use bead_r_small.  Beads are laid out CW or CCW
 *          according to the clockwise flag.  Bead coloring: done = bead_done filled,
 *          active = prayer_type_color filled with bead_active stroke, future = outline.
 * @param ctx       Graphics context.
 * @param center    Screen center (cx, cy); center.x must equal half the screen width.
 * @param seq_index Index of the currently active step (0-based, from g_state.seq_index).
 * @param clockwise If true, beads are laid out clockwise; otherwise counter-clockwise.
 * @return void
 */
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

  // Cross at angle 0 (bottom) — color reflects done/active/future state
  { int bar_h = bead_r_large + 4;
    int arm_w = bead_r_large - 1;
    int cross_R = R - bead_r_large - 3;
    GPoint cross_c = prv_angle_to_point(center, cross_R, 0);
    RosaryStep cur_step;
    rosary_get_step((uint16_t)seq_index, &cur_step);
    // Cross is active when on a BEAD_CROSS step or a BEAD_NONE step of the intro — those
    // share the cross bead rather than having their own, in both modes (mode-independent,
    // matching the rect decade strip's fixed bead count).
    bool on_cross = (cur_step.bead_type == BEAD_CROSS) ||
                    (cur_step.chapter_index == 0 && cur_step.bead_type == BEAD_NONE);
    GColor cross_col = on_cross ? tc.bead_active :
                       (seq_index > 0) ? tc.bead_done : tc.bead_border;
    graphics_context_set_stroke_color(ctx, cross_col);
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_line(ctx,
      GPoint(cross_c.x, cross_c.y - bar_h),
      GPoint(cross_c.x, cross_c.y + 2));
    int horiz_y = cross_c.y - bar_h + (bar_h * 2 / 5);
    graphics_draw_line(ctx,
      GPoint(cross_c.x - arm_w, horiz_y),
      GPoint(cross_c.x + arm_w, horiz_y));
  }

  // Count visible beads first so angles are evenly distributed around the ring.
  // BEAD_NONE and BEAD_CROSS steps are never shown as circles — mode-independent, so the
  // ring shows the same fixed set of physical beads in both Traditional and Complete mode
  // (the cross symbol handles BEAD_CROSS; BEAD_NONE steps share the previous bead).
  int seq_len = (int)rosary_seq_len();
  int n_visible = 0;
  int active_vis = -1;  // visible index of the currently active bead
  int last_vis_before = -1;  // last visible bead index before seq_index
  for (int i = 0; i < seq_len; i++) {
    RosaryStep bs;
    rosary_get_step((uint16_t)i, &bs);
    if (bs.bead_type == BEAD_CROSS) continue;
    if (bs.bead_type == BEAD_NONE) continue;
    if (i < seq_index) last_vis_before = n_visible;
    if (i == seq_index) active_vis = n_visible;
    n_visible++;
  }
  // On a BEAD_NONE step (no visible bead), highlight the last passed bead instead.
  if (active_vis < 0) active_vis = last_vis_before;

  int vis = 0;
  for (int i = 0; i < seq_len; i++) {
    RosaryStep bead_step;
    rosary_get_step((uint16_t)i, &bead_step);

    if (bead_step.bead_type == BEAD_CROSS) continue;
    if (bead_step.bead_type == BEAD_NONE) continue;

    int32_t bead_angle = ((int32_t)vis * TRIG_MAX_ANGLE + TRIG_MAX_ANGLE / 2) / n_visible;
    if (clockwise) bead_angle = -bead_angle;
    GPoint pt = prv_angle_to_point(center, R, bead_angle);

    GColor col = prayer_type_color(bead_step.prayer_type);
    int r = (bead_step.bead_type == BEAD_BIG) ? bead_r_large : bead_r_small;

    graphics_context_set_stroke_color(ctx, tc.bead_border);
    if (vis < active_vis) {
      graphics_context_set_fill_color(ctx, tc.bead_done);
      graphics_fill_circle(ctx, pt, r);
    } else if (vis == active_vis) {
      graphics_context_set_stroke_color(ctx, tc.bead_active);
      graphics_context_set_fill_color(ctx, col);
      graphics_fill_circle(ctx, pt, r);
    } else {
      graphics_context_set_stroke_width(ctx, 1);
      graphics_draw_circle(ctx, pt, r);
    }
    vis++;
  }
}
#endif /* PBL_ROUND */

// ── Layer update procs ────────────────────────────────────────────────────────

#ifdef PBL_ROUND
/**
 * @brief Layer update proc for s_rosary_layer on round screens.
 * @details Passes g_state.seq_index and the bead_direction setting to prv_draw_rosary_ring().
 * @param layer The layer being redrawn (full-screen bounds).
 * @param ctx   Graphics context.
 * @return void
 */
static void prv_rosary_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  int w = bounds.size.w;
  GPoint center = GPoint(w / 2, bounds.size.h / 2);
  prv_draw_rosary_ring(ctx, center,
                       (int)g_state.seq_index,
                       g_settings.bead_direction == BEAD_DIR_CW);
}
#else

/**
 * @brief Layer update proc for s_rosary_layer on rect screens (left column).
 * @details Calls rosary_get_step(g_state.seq_index) and passes chapter_index and
 *          local_step to prv_draw_rosary_column().
 * @param layer The column layer (ROSARY_COL_W wide, full screen height).
 * @param ctx   Graphics context.
 * @return void
 */
static void prv_rosary_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  RosaryStep step;
  rosary_get_step(g_state.seq_index, &step);
  prv_draw_rosary_column(ctx, bounds, (int)step.chapter_index, (int)step.local_step);
}

/**
 * @brief Layer update proc for s_decade_layer on rect screens (right bead strip).
 * @details Walks the current chapter's RosaryStepDef array and counts steps whose
 *          has_a_bead != BEAD_NONE — this is mode-independent, so a decade always shows
 *          exactly 11 physical beads (1 BEAD_BIG Announce Mystery + 10 BEAD_SMALL Hail
 *          Marys) in both Traditional and Complete mode; Our Father/Glory Be/Fatima share
 *          the Announce Mystery bead and never add extra beads.  Derives draw_active: index
 *          of the active bead (-1 = all future, n_beads = all done) from the current step's
 *          bead_type, and big_index: the 0-based index of the section's BEAD_BIG bead (if
 *          any) so it renders larger than the BEAD_SMALL beads.
 * @param layer The bead strip layer (BEAD_STRIP_W wide, full screen height).
 * @param ctx   Graphics context.
 * @return void
 */
static void prv_decade_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  RosaryStep step;
  rosary_get_step(g_state.seq_index, &step);

  uint8_t ctype = g_rosary_chapters[step.chapter_index];
  uint8_t len   = g_chapter_structure_len[ctype];
  const RosaryStepDef *arr = g_chapter_structure[ctype];

  // Count physical beads visible in the current mode, find active index and the
  // single large bead (if any) in this section.
  int n_beads      = 0;
  int beads_before = 0;
  int big_index    = -1;

  for (uint8_t k = 0; k < len; k++) {
    uint8_t bt = arr[k].has_a_bead;
    if (bt == BEAD_NONE) continue;
    if (bt == BEAD_BIG) big_index = n_beads;
    if (k < step.local_step) beads_before++;
    n_beads++;
  }

  if (n_beads == 0) return;

  // active index:
  //   current step has a bead  → highlight that bead (its 0-based index = beads_before)
  //   current step is BEAD_NONE → keep the last-passed bead highlighted (beads_before - 1),
  //                               or -1 (all-future) if no bead has been passed yet
  int draw_active;
  if (step.bead_type != BEAD_NONE) {
    draw_active = beads_before;
  } else {
    draw_active = beads_before - 1;  // -1 when beads_before==0 (all future)
  }
  prv_draw_bead_strip(ctx, bounds, n_beads, draw_active, big_index);
}

#endif

/**
 * @brief Layer update proc for s_title_bg_layer: fill the title bar with s_title_bg_color.
 * @details Simple solid-fill rectangle; called whenever the theme changes or the window
 *          first loads.  Uses the cached s_title_bg_color (set by
 *          window_base_apply_theme_colors()) rather than recomputing theme_get_colors()
 *          itself, so it stays consistent with whatever palette was actually applied —
 *          e.g. theme_get_colors_neutral() for the Reader's Daily Readings mode.
 * @param layer The title background layer.
 * @param ctx   Graphics context.
 * @return void
 */
static void prv_title_bg_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, s_title_bg_color);
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);
}


// ── Title marquee scrolling ────────────────────────────────────────────────────

/**
 * @brief Cancel the title marquee timer, if running.
 * @return void
 */
static void prv_title_scroll_stop(void) {
  if (s_title_scroll_timer) {
    app_timer_cancel(s_title_scroll_timer);
    s_title_scroll_timer = NULL;
  }
}

/**
 * @brief AppTimer callback: advance the title marquee by one step and reschedule.
 * @details Moves s_title_layer's x offset by TITLE_SCROLL_STEP_PX in the current direction.
 *          On reaching either end (0 or s_title_scroll_min), clamps, reverses direction, and
 *          pauses for TITLE_SCROLL_PAUSE_MS before resuming; otherwise reschedules after
 *          TITLE_SCROLL_TICK_MS.
 * @param data Unused context pointer.
 * @return void
 */
static void prv_title_scroll_tick(void *data) {
  s_title_scroll_timer = NULL;
  if (!s_title_layer) return;

  s_title_scroll_x += s_title_scroll_dir * TITLE_SCROLL_STEP_PX;
  uint32_t delay = TITLE_SCROLL_TICK_MS;
  if (s_title_scroll_x <= s_title_scroll_min) {
    s_title_scroll_x   = s_title_scroll_min;
    s_title_scroll_dir = 1;
    delay = TITLE_SCROLL_PAUSE_MS;
  } else if (s_title_scroll_x >= 0) {
    s_title_scroll_x   = 0;
    s_title_scroll_dir = -1;
    delay = TITLE_SCROLL_PAUSE_MS;
  }

  Layer *tl = text_layer_get_layer(s_title_layer);
  GRect f = layer_get_frame(tl);
  f.origin.x = s_title_scroll_x;
  layer_set_frame(tl, f);

  s_title_scroll_timer = app_timer_register(delay, prv_title_scroll_tick, NULL);
}

/**
 * @brief (Re)measure the title text and either center it statically or start marquee scrolling.
 * @details Measures the natural single-line width of title at TITLE_FONT_KEY.  If it fits
 *          within s_title_visible_size, centers it with no animation.  Otherwise left-aligns
 *          it, widens its frame to the natural width, and starts an AppTimer-driven marquee
 *          that scrolls left, pauses, bounces back right, pauses, and repeats.
 * @param title Title string to measure and display (may be NULL).
 * @return void
 */
static void prv_title_refresh(const char *title) {
  prv_title_scroll_stop();
  if (!s_title_layer) return;

  const char *t = title ? title : "";
  GSize natural = graphics_text_layout_get_content_size(
    t, fonts_get_system_font(TITLE_FONT_KEY),
    GRect(0, 0, 2000, s_title_visible_size.h),
    GTextOverflowModeFill, GTextAlignmentLeft);

  Layer *tl = text_layer_get_layer(s_title_layer);
  s_title_scroll_x = 0;

  if (natural.w <= s_title_visible_size.w) {
    text_layer_set_text_alignment(s_title_layer, GTextAlignmentCenter);
    layer_set_frame(tl, GRect(0, 0, s_title_visible_size.w, s_title_visible_size.h));
    s_title_scroll_min = 0;
  } else {
    text_layer_set_text_alignment(s_title_layer, GTextAlignmentLeft);
    layer_set_frame(tl, GRect(0, 0, natural.w, s_title_visible_size.h));
    s_title_scroll_min = s_title_visible_size.w - natural.w;  // negative
    s_title_scroll_dir = -1;
    s_title_scroll_timer = app_timer_register(TITLE_SCROLL_PAUSE_MS, prv_title_scroll_tick, NULL);
  }
}

/**
 * @brief Create the clipped, marquee-capable title bar text layer.
 * @details Creates s_title_clip_layer at title_rect (added to root; Layer clipping is on by
 *          default so children wider than the frame are cropped), then s_title_layer as its
 *          child in local coordinates so prv_title_refresh() can resize/reposition it for
 *          marquee scrolling without bleeding into neighboring layers (bead ring/column).
 * @param root       Root layer of the window being loaded.
 * @param title_rect On-screen rect for the visible title area.
 * @param title      Initial title text (may be NULL).
 * @return void
 */
static void prv_build_title(Layer *root, GRect title_rect, const char *title) {
  ThemeColors tc = theme_get_colors();

  s_title_clip_layer = layer_create(title_rect);
  layer_add_child(root, s_title_clip_layer);

  s_title_visible_size = title_rect.size;

  s_title_layer = text_layer_create(GRect(0, 0, title_rect.size.w, title_rect.size.h));
  text_layer_set_background_color(s_title_layer, GColorClear);
  text_layer_set_text_color(s_title_layer, tc.bead_border);
  text_layer_set_font(s_title_layer, fonts_get_system_font(TITLE_FONT_KEY));
  text_layer_set_text_alignment(s_title_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_title_layer, GTextOverflowModeFill);
  text_layer_set_text(s_title_layer, title ? title : "");
  layer_add_child(s_title_clip_layer, text_layer_get_layer(s_title_layer));

  prv_title_refresh(title);
}

// ── Public API ────────────────────────────────────────────────────────────────

/**
 * @brief Create and add all structural layers (title bar, title text, bead tracker).
 * @details On round platforms creates the annular title background, title TextLayer, and
 *          (if show_ring) the full-screen rosary ring layer.  The content rect is computed
 *          as the chord-width inscribed rectangle below the title inside the ring.
 *          On rect platforms creates the narrow left column layer, right bead strip layer,
 *          title background, and title text.  The content rect is the central text area
 *          between the column and strip.  All layers are added to the root layer in the
 *          correct z-order.
 * @param window    The window being loaded (root layer is used as parent).
 * @param show_ring If true, the bead tracker ring/column/strip layers are created.
 * @param title     String to display in the title bar; must remain valid for the window's lifetime.
 * @return WindowBaseLayout describing content_rect, content_w, and scroll_h for child layers.
 */
WindowBaseLayout window_base_load(Window *window, bool show_ring, const char *title) {
  Layer *root = window_get_root_layer(window);
  s_root_layer = root;
  // Safe default before the caller's own apply_theme() call (always made before window_load
  // returns, i.e. before the first paint) picks the real palette — see s_title_bg_color.
  s_title_bg_color = theme_get_colors().title_bg;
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

  // Title width: use the chord width at the title box's vertical center (title_y_val +
  // TITLE_H/2), not the full inner_r*2 diameter. The diameter is only actually usable at the
  // ring's vertical center — using it here overestimated available space, so text that "fit"
  // per this width could still get clipped by the round bezel.  Using the box's own top row
  // instead (the single narrowest point) swung too far the other way and made the title
  // needlessly cramped, since the glyphs themselves sit roughly centered within TITLE_H, not
  // flush against its very top pixel.  The center row is the practical middle ground: safe
  // for where the text actually renders, without being overly conservative.
  int dy_title = cy - (title_y_val + TITLE_H / 2);
  int title_chord_half = (int)prv_isqrt(
    (uint32_t)(inner_r * inner_r > (uint32_t)(dy_title * dy_title)
               ? (uint32_t)(inner_r * inner_r) - (uint32_t)(dy_title * dy_title)
               : 0));
  GRect title_rect = GRect(cx - title_chord_half, title_y_val, title_chord_half * 2, TITLE_H);
  prv_build_title(root, title_rect, title);

  if (show_ring) {
    s_rosary_layer = layer_create(bounds);
    layer_set_update_proc(s_rosary_layer, prv_rosary_update);
    layer_add_child(root, s_rosary_layer);
  } else {
    s_rosary_layer = NULL;
  }
  s_decade_layer = NULL;

  // Content: chord-width rectangle below title, stopping before ring bottom.
  // scroll_y must equal title_bar_h exactly (the title plate's actual bottom edge) — using
  // a separately-derived offset here left a stray gap of bare window background between
  // the title plate and the first line of content.
  int scroll_y = title_bar_h;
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
  prv_build_title(root, title_rect, title);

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

/**
 * @brief Destroy all layers created by window_base_load().
 * @details Stops any in-progress title marquee timer, then destroys s_title_layer,
 *          s_title_clip_layer, s_title_bg_layer, s_rosary_layer, and s_decade_layer in that
 *          order, setting each module pointer to NULL.  Safe to call even if some layers
 *          were not created (show_ring=false).
 * @return void
 */
void window_base_unload(void) {
  prv_title_scroll_stop();
  if (s_title_layer)      { text_layer_destroy(s_title_layer);   s_title_layer      = NULL; }
  if (s_title_clip_layer) { layer_destroy(s_title_clip_layer);   s_title_clip_layer = NULL; }
  if (s_title_bg_layer)   { layer_destroy(s_title_bg_layer);     s_title_bg_layer   = NULL; }
  if (s_rosary_layer)     { layer_destroy(s_rosary_layer);       s_rosary_layer     = NULL; }
  if (s_decade_layer)     { layer_destroy(s_decade_layer);       s_decade_layer     = NULL; }
  s_root_layer = NULL;
}

/**
 * @brief Mark the bead tracker layers dirty so they redraw on the next frame.
 * @details Marks s_rosary_layer and s_decade_layer dirty if they exist.  Called by the
 *          tracker window after advancing the seq_index to reflect the new position.
 * @return void
 */
void window_base_refresh(void) {
  if (s_rosary_layer)  layer_mark_dirty(s_rosary_layer);
  if (s_decade_layer)  layer_mark_dirty(s_decade_layer);
}

/**
 * @brief Update the window background color and mark all structural layers dirty.
 * @details Sets the window background to tc.background, updates the title text color to
 *          tc.bead_border, caches tc.title_bg into s_title_bg_color for prv_title_bg_update(),
 *          and marks the title background, rosary, and decade layers dirty.
 * @param window The window whose background color to update.
 * @param tc     ThemeColors struct with the new color values to apply.
 * @return void
 */
void window_base_apply_theme_colors(Window *window, ThemeColors tc) {
  window_set_background_color(window, tc.background);
  if (s_title_layer)    text_layer_set_text_color(s_title_layer, tc.bead_border);
  s_title_bg_color = tc.title_bg;
  if (s_title_bg_layer) layer_mark_dirty(s_title_bg_layer);
  if (s_rosary_layer)   layer_mark_dirty(s_rosary_layer);
  if (s_decade_layer)   layer_mark_dirty(s_decade_layer);
}

/**
 * @brief Apply the current color theme to the window and all structural layers.
 * @details Convenience wrapper that reads theme_get_colors() and delegates to
 *          window_base_apply_theme_colors().
 * @param window The window to update.
 * @return void
 */
void window_base_apply_theme(Window *window) {
  window_base_apply_theme_colors(window, theme_get_colors());
}

/**
 * @brief Update the title text shown in the title bar.
 * @details Passes title to text_layer_set_text(); if title is NULL, sets an empty string.
 *          The string must remain valid for as long as the title layer exists.  Also
 *          re-measures the new text via prv_title_refresh(), restarting the marquee
 *          animation if the new title is too wide to fit, or centering it statically
 *          otherwise.
 * @param title New title string, or NULL to show an empty title.
 * @return void
 */
void window_base_set_title(const char *title) {
  if (!s_title_layer) return;
  text_layer_set_text(s_title_layer, title ? title : "");
  prv_title_refresh(title);
}

/**
 * @brief Re-stack the ring/column and decade-strip layers above all their current siblings.
 * @details Removes s_rosary_layer (ring on round, left column on rect) and s_decade_layer
 *          (right bead strip, rect only) from their parent (the window's root layer, cached
 *          in s_root_layer since this SDK has no layer_get_parent()) and re-adds them, which
 *          appends each to the end of the parent's child list — Pebble draws children
 *          back-to-front, so last added draws on top.  Safe to call repeatedly; no-op for
 *          either layer that doesn't exist (e.g. s_decade_layer on round, or show_ring=false).
 * @return void
 */
void window_base_raise_ring_to_front(void) {
  if (!s_root_layer) return;
  if (s_rosary_layer) {
    layer_remove_from_parent(s_rosary_layer);
    layer_add_child(s_root_layer, s_rosary_layer);
  }
  if (s_decade_layer) {
    layer_remove_from_parent(s_decade_layer);
    layer_add_child(s_root_layer, s_decade_layer);
  }
}

// ── Color helpers (round only) ────────────────────────────────────────────────

#ifdef PBL_ROUND
/**
 * @brief Return the fill color for a bead of the given prayer type.
 * @details On color platforms each prayer type maps to a distinct GColor for visual
 *          differentiation on the ring.  On B&W platforms always returns bead_active so
 *          the color-switch code is compiled out.
 * @param type The PrayerType of the bead being drawn.
 * @return GColor to use as the active bead fill.
 */
static GColor prayer_type_color(PrayerType type) {
#ifdef PBL_COLOR
  switch (type) {
    case PRAYER_SIGN_OF_CROSS:      return GColorYellow;
    case PRAYER_OPENING_INVOCATION: return GColorLightGray;
    case PRAYER_APOSTLES_CREED:     return GColorYellow;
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
