#include "window_reader.h"
#include "window_tracker.h"
#include "window_base.h"
#include "rosary_data.h"
#include "lang_pack.h"
#include "theme.h"
#include <pebble.h>
#include <string.h>

#define SCROLL_STEP   40
#define SCROLL_BAR_W  10
/** Size of the round-screen scroll arrow indicators, next to the ring's vertical center. */
#define SCROLL_ARROW_W 18
#define SCROLL_ARROW_H 16
/** Vertical gap between the up and down arrows, straddling the ring's vertical center. */
#define SCROLL_ARROW_GAP 6
/** Gap kept between an arrow's outer edge and the true circular content boundary. */
#define SCROLL_ARROW_MARGIN 6
/** Appended after the prayer text when opened from the tracker, so the user knows the
 *  next Down press advances to the next prayer (mirrors advancing to the next bead). */
#define NEXT_PRAYER_MARKER "\n\n-----"

#if !defined(PBL_PLATFORM_APLITE)

/** Reader display states. */
typedef enum {
  READER_STATE_LOADING = 0, /**< Waiting for prayer text from the phone. */
  READER_STATE_READY,       /**< Prayer text available; scroll is shown. */
  READER_STATE_ERROR,       /**< Fetch failed after all retries. */
} ReaderState;

// ── State ─────────────────────────────────────────────────────────────────────
/** The reader window. */
static Window      *s_window;
/** Scroll layer that contains the prayer text. */
static ScrollLayer *s_scroll_layer;
/** Text layer inside the scroll layer rendering the prayer body. */
static TextLayer   *s_text_layer;
/** Custom scroll-progress bar layer drawn on the right edge (rect screens only). */
static Layer       *s_scroll_progress_layer;
#ifdef PBL_ROUND
/** Up/down arrow indicators overlaid at the top/bottom of the content area (round screens
 *  only), shown only when there's more content to scroll in that direction. Replace the
 *  native ScrollLayer edge-shadow, which looked out of place hugging the inscribed content
 *  rect rather than the true circular edge (same reasoning as the old custom bar). */
static Layer       *s_scroll_arrow_up;
static Layer       *s_scroll_arrow_down;
#endif

typedef enum {
  READER_MODE_TRACKER = 0, /**< Opened from tracker; auto-advance on bottom. */
  READER_MODE_PRAYER,      /**< Fixed prayer from Prayer Drawer. */
  READER_MODE_EXTRA,       /**< Extra prayer from Prayer Drawer. */
  READER_MODE_READINGS,    /**< Daily readings (no bead ring, neutral theme). */
  READER_MODE_EXPLAINER,   /**< Static first-run Traditional/Complete explainer. */
#if TESTING
  READER_MODE_PING,        /**< Diagnostic phone round-trip (no bead ring, no network). */
#endif
} ReaderMode;

/** Current content mode. */
static ReaderMode  s_mode;
/** PrayerType being displayed (TRACKER and PRAYER modes). */
static PrayerType  s_prayer_type;
/** Zero-based index within extra_prayers (EXTRA mode). */
static int         s_extra_index;
#if TESTING
/** Reply text from the phone's PingResponse (PING mode); empty until received. */
static char        s_ping_text[64];
/** True once a PingResponse has been received for the current window instance. */
static bool        s_ping_received;
#endif

/** Convenience: true when opened from the tracker (for auto-advance). */
#define s_from_tracker (s_mode == READER_MODE_TRACKER)
/** Convenience: true when showing an extra prayer. */
#define s_is_extra     (s_mode == READER_MODE_EXTRA)

/** Measured pixel height of the full prayer text content. */
static int         s_content_h;
/** Pixel width of the text content area. */
static int         s_content_w;
/** Owned buffer holding prayer text + NEXT_PRAYER_MARKER when opened from the tracker;
 *  NULL when displaying the cached prayer text unmodified. */
static char        *s_display_text;

/** Current reader display state. */
static ReaderState s_state;
/** Error code when s_state == READER_STATE_ERROR. */
static int         s_error_code;
/** Number of retry attempts made so far. */
static int         s_retry_count;
/** Timer handle for the loading animation tick or retry delay. */
static AppTimer   *s_retry_timer;

/** Loading animation frame counter (0–7). */
static int         s_anim_frame;
/** Timer handle for the animation tick. */
static AppTimer   *s_anim_timer;
/** Layer rendering the loading animation dots. */
static Layer      *s_anim_layer;
/** Error display text layer. */
static TextLayer  *s_error_layer;

/** Cached layout from window_base_load, used when building layers after load. */
static WindowBaseLayout s_layout;

#define READER_MAX_RETRIES   3    /**< Maximum number of prayer fetch retries. */
#define READER_RETRY_MS    5000   /**< Milliseconds between retry attempts. */
#define READER_ANIM_MS      200   /**< Milliseconds between animation frames. */
/** How long to wait for a Daily Readings or Ping response before showing a timeout error.
 *  Unlike PRAYER/TRACKER/EXTRA modes (retried via app_request_prayer(), a request this
 *  window itself can resend), a Readings request was already sent by window_menu.c before
 *  this window was even pushed, and resending it needs the requested date, which this
 *  window doesn't have — so this is a one-shot timeout, not a retry loop. Ping mode reuses
 *  the same one-shot timeout for consistency, even though it could technically be resent. */
#define PHONE_TIMEOUT_MS 20000

extern RosaryState g_state;

/**
 * @brief Forward declaration: send a PrayerRequest to the phone.
 * Defined in main.c.
 */
extern void app_request_prayer(int32_t prayer_id);

#if TESTING
/**
 * @brief Forward declaration: send a diagnostic PingRequest to the phone.
 * Defined in main.c.
 */
extern void app_request_ping(void);
#endif

// ── Prayer ID helper ──────────────────────────────────────────────────────────

/**
 * @brief Compute the prayer_id for the prayer the reader is currently showing.
 * @details Dispatches on s_mode: READINGS → lang_prayer_id_readings(), EXTRA →
 *          lang_prayer_id_extra(), TRACKER with ANNOUNCE_MYSTERY → mystery prayer_id,
 *          all others → lang_prayer_id_fixed().
 * @return Encoded prayer_id for use with app_request_prayer().
 */
static int32_t prv_current_prayer_id(void) {
  switch (s_mode) {
    case READER_MODE_READINGS: return lang_prayer_id_readings();
    case READER_MODE_EXTRA:    return lang_prayer_id_extra(s_extra_index);
    case READER_MODE_TRACKER:
      if (s_prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
        RosaryStep step;
        rosary_get_step(g_state.seq_index, &step);
        return lang_prayer_id_mystery(g_state.mystery, step.mystery_index);
      }
      /* fall through */
    default:
      return lang_prayer_id_fixed(s_prayer_type);
  }
}

// ── Text resolution ───────────────────────────────────────────────────────────

/**
 * @brief Resolve the prayer text for the currently prepared prayer.
 * @details Returns the appropriate lang_* text function for the current mode.  For
 *          TRACKER + ANNOUNCE_MYSTERY returns the mystery intro text from g_state.
 *          Returns NULL when the download path has not yet received the text.
 * @return Pointer to the text string, or NULL if not yet cached.
 */
/** Static first-run explainer body — see prv_resolve_text()'s READER_MODE_EXPLAINER case.
 *  UI-chrome string, hardcoded English like every other menu/tracker label — in scope
 *  for the full UI localization work (menus, tracker labels, mystery names) tracked
 *  alongside prv_resolve_title()'s "Rosary Modes" for this same mode. */
static const char *const s_explainer_text =
  "Two ways to pray along:\n\n"
  "Traditional advances one press per physical bead, just like beads in your hand. "
  "Silent prayers (Apostles' Creed, Our Father in a decade, Glory Be, Fatima, Closing "
  "Dialogue, Litany) share the bead before or after them.\n\n"
  "Complete stops on every individual prayer, including those.\n\n"
  "Both show every prayer's full text here in the Reader; only the Tracker's "
  "bead-by-bead pacing differs.\n\n"
  "Change anytime in Settings > Praying > Rosary Mode.";

static const char *prv_resolve_text(void) {
  switch (s_mode) {
    case READER_MODE_READINGS:  return lang_readings_text();
    case READER_MODE_EXPLAINER: return s_explainer_text;
#if TESTING
    case READER_MODE_PING:     return s_ping_received ? s_ping_text : NULL;
#endif
    case READER_MODE_EXTRA:    return lang_extra_prayer_text(s_extra_index);
    case READER_MODE_TRACKER:
      if (s_prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
        RosaryStep step;
        rosary_get_step(g_state.seq_index, &step);
        return lang_mystery_intro(g_state.mystery, step.mystery_index);
      }
      /* fall through */
    default:
      return lang_prayer_text(s_prayer_type);
  }
}

/**
 * @brief Resolve the prayer title for the currently prepared prayer.
 * @details Returns the appropriate lang_* title function for the current mode.  For
 *          TRACKER + ANNOUNCE_MYSTERY returns the mystery name from g_state.  Always
 *          returns a non-NULL string (empty string fallback from lang_pack).
 * @return Pointer to the title string (always non-NULL).
 */
static const char *prv_resolve_title(void) {
  switch (s_mode) {
    case READER_MODE_READINGS:  return lang_readings_title();
    case READER_MODE_EXPLAINER: return "Rosary Modes";
#if TESTING
    case READER_MODE_PING:     return "Connection Test";
#endif
    case READER_MODE_EXTRA:    return lang_extra_prayer_title(s_extra_index);
    case READER_MODE_TRACKER:
      if (s_prayer_type == PRAYER_ANNOUNCE_MYSTERY) {
        RosaryStep step;
        rosary_get_step(g_state.seq_index, &step);
        return lang_mystery_name(g_state.mystery, step.mystery_index);
      }
      /* fall through */
    default:
      return lang_prayer_title(s_prayer_type);
  }
}

// ── Scroll progress bar (rect only — round uses the native ScrollLayer shadow) ────────────
#ifndef PBL_ROUND
/**
 * @brief Layer update proc: draw a proportional scroll progress indicator.
 * @details Draws a rounded track and a proportional thumb whose position and height reflect
 *          the current scroll offset relative to s_content_h.  No thumb is drawn when the
 *          content fits within the visible area.
 * @param layer The scroll progress layer (right-edge strip).
 * @param ctx   Graphics context.
 * @return void
 */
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
#endif /* !PBL_ROUND */

// ── Scroll arrows (round only) ────────────────────────────────────────────────
#ifdef PBL_ROUND
/**
 * @brief Layer update proc: draw a small chevron pointing up.
 * @param layer The arrow layer (just above the ring's vertical center).
 * @param ctx   Graphics context.
 * @return void
 */
static void prv_scroll_arrow_up_update(Layer *layer, GContext *ctx) {
  ThemeColors tc = theme_get_colors();
  GRect b = layer_get_bounds(layer);
  int cx = b.origin.x + b.size.w / 2;
  int top = b.origin.y + 2;
  int bottom = b.origin.y + b.size.h - 2;
  graphics_context_set_stroke_color(ctx, tc.dim);
  graphics_context_set_stroke_width(ctx, 2);
  graphics_draw_line(ctx, GPoint(cx - 6, bottom), GPoint(cx, top));
  graphics_draw_line(ctx, GPoint(cx, top), GPoint(cx + 6, bottom));
}

/**
 * @brief Layer update proc: draw a small chevron pointing down.
 * @param layer The arrow layer (just below the ring's vertical center).
 * @param ctx   Graphics context.
 * @return void
 */
static void prv_scroll_arrow_down_update(Layer *layer, GContext *ctx) {
  ThemeColors tc = theme_get_colors();
  GRect b = layer_get_bounds(layer);
  int cx = b.origin.x + b.size.w / 2;
  int top = b.origin.y + 2;
  int bottom = b.origin.y + b.size.h - 2;
  graphics_context_set_stroke_color(ctx, tc.dim);
  graphics_context_set_stroke_width(ctx, 2);
  graphics_draw_line(ctx, GPoint(cx - 6, top), GPoint(cx, bottom));
  graphics_draw_line(ctx, GPoint(cx, bottom), GPoint(cx + 6, top));
}

/**
 * @brief Show/hide the up/down scroll arrows based on the current scroll position.
 * @details Up arrow shows whenever the content is scrolled down at all (offset.y < 0);
 *          down arrow shows whenever more content remains below the visible frame.  Both
 *          naturally disappear at the very top/bottom of the prayer text.  Called after
 *          building the scroll layers and on every content-offset change.
 * @return void
 */
static void prv_update_scroll_arrows(void) {
  if (!s_scroll_arrow_up || !s_scroll_arrow_down) return;
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  GRect frame = layer_get_bounds(scroll_layer_get_layer(s_scroll_layer));
  bool can_up   = offset.y < 0;
  bool can_down = (-offset.y + frame.size.h) < s_content_h;
  layer_set_hidden(s_scroll_arrow_up, !can_up);
  layer_set_hidden(s_scroll_arrow_down, !can_down);
}
#endif /* PBL_ROUND */

/**
 * @brief ScrollLayer callback: mark the progress bar dirty when scroll position changes.
 * @details Called by the Pebble ScrollLayer framework every time the content offset
 *          changes.  Rect screens: keeps the custom progress bar in sync.  Round screens:
 *          updates the up/down scroll arrows instead.
 * @param sl  The scroll layer (unused).
 * @param ctx Unused context pointer.
 * @return void
 */
static void scroll_offset_changed(ScrollLayer *sl, void *ctx) {
  if (s_scroll_progress_layer) layer_mark_dirty(s_scroll_progress_layer);
#ifdef PBL_ROUND
  prv_update_scroll_arrows();
#endif
}

// ── Loading animation ─────────────────────────────────────────────────────────

/**
 * @brief Layer update proc: draw 8 dots around a circle, highlighting the active frame.
 * @details Computes 8 evenly spaced dot positions on a circle whose radius is one-quarter
 *          of the layer's shortest dimension.  The dot at s_anim_frame is drawn in the
 *          accent color; the others in the dim color.
 * @param layer The animation layer (centered in the content rect).
 * @param ctx   Graphics context.
 * @return void
 */
static void anim_layer_update(Layer *layer, GContext *ctx) {
  ThemeColors tc = theme_get_colors();
  GRect bounds = layer_get_bounds(layer);
  int cx = bounds.size.w / 2;
  int cy = bounds.size.h / 2;
  int radius = (bounds.size.w < bounds.size.h ? bounds.size.w : bounds.size.h) / 4;
  int dot_r = 4;

  for (int i = 0; i < 8; i++) {
    /* Angle: 0 = top, clockwise */
    int32_t angle = TRIG_MAX_ANGLE * i / 8;
    int dx = (int)(sin_lookup(angle) * radius / TRIG_MAX_RATIO);
    int dy = -(int)(cos_lookup(angle) * radius / TRIG_MAX_RATIO);
    GPoint center = GPoint(cx + dx, cy + dy);
    if (i == s_anim_frame) {
      graphics_context_set_fill_color(ctx, tc.accent);
    } else {
      graphics_context_set_fill_color(ctx, tc.dim);
    }
    graphics_fill_circle(ctx, center, dot_r);
  }
}

/**
 * @brief AppTimer callback: advance animation frame counter and reschedule.
 * @details Increments s_anim_frame (mod 8), marks the animation layer dirty, then
 *          re-registers itself for READER_ANIM_MS if still in LOADING state.
 * @param context Unused context pointer.
 * @return void
 */
static void anim_timer_callback(void *context) {
  s_anim_timer = NULL;
  s_anim_frame = (s_anim_frame + 1) % 8;
  if (s_anim_layer) layer_mark_dirty(s_anim_layer);
  if (s_state == READER_STATE_LOADING) {
    s_anim_timer = app_timer_register(READER_ANIM_MS, anim_timer_callback, NULL);
  }
}

/**
 * @brief Start the loading animation layer over the content area.
 * @details Creates s_anim_layer sized to s_layout.content_rect, registers
 *          anim_layer_update as its draw proc, and starts the READER_ANIM_MS timer.
 * @param root Root layer of the reader window.
 * @return void
 */
static void prv_start_loading_anim(Layer *root) {
  s_anim_frame = 0;
  GRect cr = s_layout.content_rect;
  s_anim_layer = layer_create(cr);
  layer_set_update_proc(s_anim_layer, anim_layer_update);
  layer_add_child(root, s_anim_layer);
  window_base_raise_ring_to_front();
  s_anim_timer = app_timer_register(READER_ANIM_MS, anim_timer_callback, NULL);
}

/**
 * @brief Stop and destroy the loading animation layer and timer.
 * @details Cancels s_anim_timer if running, removes s_anim_layer from the hierarchy and
 *          destroys it.  Safe to call even if neither is active.
 * @return void
 */
static void prv_stop_loading_anim(void) {
  if (s_anim_timer) {
    app_timer_cancel(s_anim_timer);
    s_anim_timer = NULL;
  }
  if (s_anim_layer) {
    layer_remove_from_parent(s_anim_layer);
    layer_destroy(s_anim_layer);
    s_anim_layer = NULL;
  }
}

// ── Error state ───────────────────────────────────────────────────────────────

/**
 * @brief Return the human-readable error message for a given error code.
 * @details Maps PRAYER_ERR_NO_CONNECTION (0) → "Phone not\nconnected",
 *          PRAYER_ERR_TIMEOUT (2) → "No response\nfrom phone", 3 (watch's own AppMessage
 *          send failed, see reader_window_readings_send_failed()) → "Couldn't send\nrequest",
 *          and all others → "Prayer\nunavailable".
 * @param error_code PRAYER_ERR_* constant (or 3 for a local send failure).
 * @return Pointer to a static error message string.
 */
static const char *prv_error_message(int error_code) {
  switch (error_code) {
    case 0: return "Phone not\nconnected";
    case 2: return "No response\nfrom phone";
    case 3: return "Couldn't send\nrequest";
    default: return "Prayer\nunavailable";
  }
}

/**
 * @brief Show the error state: centered text with icon and message.
 * @details Sets s_state to READER_STATE_ERROR, formats "!\n<message>" into a static
 *          buffer, creates s_error_layer inside the content rect, and adds it to the
 *          layer hierarchy.
 * @param root       Root layer of the reader window.
 * @param error_code PRAYER_ERR_* constant.
 * @return void
 */
static void prv_show_error(Layer *root, int error_code) {
  s_state      = READER_STATE_ERROR;
  s_error_code = error_code;

  GRect cr = s_layout.content_rect;
  /* Build a combined error string "!\nPhone not\nconnected" */
  static char s_err_buf[64];
  snprintf(s_err_buf, sizeof(s_err_buf), "!\n%s", prv_error_message(error_code));

  s_error_layer = text_layer_create(cr);
  text_layer_set_background_color(s_error_layer, GColorClear);
  ThemeColors tc = theme_get_colors();
  text_layer_set_text_color(s_error_layer, tc.primary);
  text_layer_set_font(s_error_layer, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_text_alignment(s_error_layer, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_error_layer, GTextOverflowModeWordWrap);
  text_layer_set_text(s_error_layer, s_err_buf);
  layer_add_child(root, text_layer_get_layer(s_error_layer));
  window_base_raise_ring_to_front();
}

// ── Build scroll/text layers (READY state) ────────────────────────────────────

/**
 * @brief Free the owned display-text buffer built by prv_resolve_display_text(), if any.
 * @return void
 */
static void prv_free_display_text(void) {
  if (s_display_text) {
    free(s_display_text);
    s_display_text = NULL;
  }
}

/**
 * @brief Return the text to actually display, appending NEXT_PRAYER_MARKER when opened
 *        from the tracker so the user knows the next Down press advances to the next prayer.
 * @details Frees any previously owned display buffer, then — only in READER_MODE_TRACKER —
 *          allocates a new buffer holding text + NEXT_PRAYER_MARKER.  In all other modes
 *          (Down doesn't auto-advance there), returns text unmodified.
 * @param text Null-terminated cached prayer text.
 * @return Pointer to display: either text itself, or the newly built s_display_text buffer.
 */
static const char *prv_resolve_display_text(const char *text) {
  prv_free_display_text();
  if (!s_from_tracker) return text;

  size_t len = strlen(text);
  s_display_text = malloc(len + sizeof(NEXT_PRAYER_MARKER));
  if (!s_display_text) return text;
  memcpy(s_display_text, text, len);
  memcpy(s_display_text + len, NEXT_PRAYER_MARKER, sizeof(NEXT_PRAYER_MARKER));
  return s_display_text;
}

/**
 * @brief Return the system font key for the prayer body text, per g_settings.font_size.
 * @return FONT_KEY_GOTHIC_14/18/24 for FONT_SIZE_SMALL/MEDIUM/LARGE.
 */
static const char *prv_prayer_font_key(void) {
  switch (g_settings.font_size) {
    case FONT_SIZE_SMALL: return FONT_KEY_GOTHIC_14;
    case FONT_SIZE_LARGE: return FONT_KEY_GOTHIC_24;
    case FONT_SIZE_MEDIUM:
    default:              return FONT_KEY_GOTHIC_18;
  }
}

/**
 * @brief Build the scroll layer, text layer, and scroll indicator for the READY state.
 * @details Creates s_scroll_layer inside the content rect (full content_w — never narrowed
 *          for the arrows below), the text layer (fixed 4000 px tall) inside the scroll
 *          layer, and a scroll indicator: on rect screens s_scroll_progress_layer (a
 *          proportional bar on the right edge, plus SCROLL_BAR_W reserved in the scroll
 *          layer's own frame); on round screens s_scroll_arrow_up/s_scroll_arrow_down (small
 *          chevrons just outside the text area's own right edge, straddling the ring's
 *          vertical center — the circle's widest point, and so the row with the most
 *          genuine empty space between content_rect's edge and the ring's true inner
 *          boundary, clamped per-row via window_base_round_chord_half_at_y() as a safety
 *          net; shown only when there's more content in that direction).  The native
 *          ScrollLayer edge-shadow is disabled on both — on round it doesn't hug the true
 *          circular edge either, hence the arrows.  Font is g_settings.font_size via
 *          prv_prayer_font_key().  Measures the actual text height via
 *          graphics_text_layout_get_content_size(), sets the scroll content size, and (round)
 *          sets initial arrow visibility via prv_update_scroll_arrows().  Finishes by calling
 *          window_base_raise_ring_to_front() so the bead ring (round screens) always renders
 *          above this newly-added content.
 * @param root Root layer of the reader window.
 * @param text Null-terminated prayer text to display; NEXT_PRAYER_MARKER is appended
 *             internally when opened from the tracker.
 * @return void
 */
static void prv_build_scroll_layers(Layer *root, const char *text) {
  text = prv_resolve_display_text(text);
  GFont prayer_font = fonts_get_system_font(prv_prayer_font_key());

  int text_x   = s_layout.content_rect.origin.x;
  int text_w   = s_layout.content_w;
  int scroll_y = s_layout.content_rect.origin.y;
  int scroll_h = s_layout.scroll_h;

#ifdef PBL_ROUND
  // Scroll arrows sit just outside the text area's own (unshrunk) right edge, straddling
  // the ring's vertical center rather than the content area's top/bottom.  The circle is
  // widest at its vertical center, so that's where the most genuine empty space naturally
  // exists between content_rect's edge (sized conservatively for the row it was computed
  // from) and the ring's true inner boundary — no need to narrow the text layer at all.
  int cy = layer_get_bounds(root).size.h / 2;
  int arrow_up_y   = cy - SCROLL_ARROW_H - SCROLL_ARROW_GAP / 2;
  int arrow_down_y = cy + SCROLL_ARROW_GAP / 2;
  int arrow_x = text_x + text_w;
  // Safety clamp: stay within the true circular boundary at each arrow's own row, in case
  // a given screen's ring geometry leaves less headroom than usual at the vertical center.
  int chord_half_up   = window_base_round_chord_half_at_y(arrow_up_y   + SCROLL_ARROW_H / 2);
  int chord_half_down = window_base_round_chord_half_at_y(arrow_down_y + SCROLL_ARROW_H / 2);
  int safe_chord_half = chord_half_up < chord_half_down ? chord_half_up : chord_half_down;
  int cx = layer_get_bounds(root).size.w / 2;
  int max_arrow_x = cx + safe_chord_half - SCROLL_ARROW_MARGIN - SCROLL_ARROW_W;
  if (arrow_x > max_arrow_x) arrow_x = max_arrow_x;
  if (arrow_x < text_x) arrow_x = text_x;
#endif

  s_content_w = text_w;

  /* Scroll layer */
#ifdef PBL_ROUND
  s_scroll_layer = scroll_layer_create(GRect(text_x, scroll_y, text_w, scroll_h));
#else
  s_scroll_layer = scroll_layer_create(
    GRect(text_x, scroll_y, text_w + SCROLL_BAR_W, scroll_h));
#endif
  scroll_layer_set_callbacks(s_scroll_layer,
    (ScrollLayerCallbacks){ .content_offset_changed_handler = scroll_offset_changed });
  // Native ScrollLayer edge-shadow is never used: on rect it was already off; on round it
  // looked out of place too (a straight-edge gradient that doesn't hug the true circular
  // boundary). Round screens get the custom up/down arrows below instead.
  scroll_layer_set_shadow_hidden(s_scroll_layer, true);
  layer_add_child(root, scroll_layer_get_layer(s_scroll_layer));

  /* Text layer inside scroll */
  s_text_layer = text_layer_create(GRect(0, 0, text_w, 4000));
  text_layer_set_background_color(s_text_layer, GColorClear);
  text_layer_set_font(s_text_layer, prayer_font);
  text_layer_set_overflow_mode(s_text_layer, GTextOverflowModeWordWrap);
  text_layer_set_text_alignment(s_text_layer, GTextAlignmentLeft);
  text_layer_set_text(s_text_layer, text);
  scroll_layer_add_child(s_scroll_layer, text_layer_get_layer(s_text_layer));

#ifndef PBL_ROUND
  /* Scroll progress bar (rect only — round uses the up/down arrows below) */
  s_scroll_progress_layer = layer_create(
    GRect(text_x + text_w, scroll_y, SCROLL_BAR_W, scroll_h));
  layer_set_update_proc(s_scroll_progress_layer, scroll_progress_update);
  layer_add_child(root, s_scroll_progress_layer);
#else
  /* Scroll arrows (round only): positioned above, straddling the ring's vertical center,
   * sharing the same x (vertically aligned) computed above.  Visibility set below once
   * s_content_h is known. */
  s_scroll_arrow_up = layer_create(GRect(arrow_x, arrow_up_y, SCROLL_ARROW_W, SCROLL_ARROW_H));
  layer_set_update_proc(s_scroll_arrow_up, prv_scroll_arrow_up_update);
  layer_add_child(root, s_scroll_arrow_up);

  s_scroll_arrow_down = layer_create(
    GRect(arrow_x, arrow_down_y, SCROLL_ARROW_W, SCROLL_ARROW_H));
  layer_set_update_proc(s_scroll_arrow_down, prv_scroll_arrow_down_update);
  layer_add_child(root, s_scroll_arrow_down);
#endif

  /* Measure content height */
  GSize content_size = graphics_text_layout_get_content_size(
    text,
    prayer_font,
    GRect(0, 0, s_content_w, 4000),
    GTextOverflowModeWordWrap,
    GTextAlignmentLeft);
  s_content_h = content_size.h + 4;
  scroll_layer_set_content_size(s_scroll_layer, GSize(s_content_w, s_content_h));

#ifdef PBL_ROUND
  prv_update_scroll_arrows();
#endif

  window_base_raise_ring_to_front();
}

// ── Theme application ─────────────────────────────────────────────────────────
/**
 * @brief Apply the current color theme to the reader window text and progress layers.
 * @details Uses the neutral theme palette when in READER_MODE_READINGS,
 *          READER_MODE_EXPLAINER, or READER_MODE_PING (none of these have a bead ring
 *          tying them to a themed rosary); otherwise uses the standard theme.  Updates
 *          the base window background plus the text, progress, and error layer colors.
 * @return void
 */
static void prv_apply_theme(void) {
  bool use_neutral = (s_mode == READER_MODE_READINGS || s_mode == READER_MODE_EXPLAINER);
#if TESTING
  use_neutral = use_neutral || (s_mode == READER_MODE_PING);
#endif
  ThemeColors tc = use_neutral ? theme_get_colors_neutral() : theme_get_colors();
  window_base_apply_theme_colors(s_window, tc);
  if (s_text_layer) text_layer_set_text_color(s_text_layer, tc.primary);
  if (s_scroll_progress_layer) layer_mark_dirty(s_scroll_progress_layer);
  if (s_error_layer) text_layer_set_text_color(s_error_layer, tc.primary);
#ifdef PBL_ROUND
  if (s_scroll_arrow_up)   layer_mark_dirty(s_scroll_arrow_up);
  if (s_scroll_arrow_down) layer_mark_dirty(s_scroll_arrow_down);
#endif
}

// ── Button handlers ───────────────────────────────────────────────────────────
/**
 * @brief Return true if the scroll layer is scrolled to the bottom of its content.
 * @details Compares the current scroll offset plus the visible frame height against
 *          s_content_h to determine whether the user has reached the end of the text.
 * @return true when at the bottom (or content fits in one screen), false otherwise.
 */
static bool prv_at_bottom(void) {
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  GRect frame = layer_get_bounds(scroll_layer_get_layer(s_scroll_layer));
  return (-offset.y + frame.size.h >= s_content_h);
}

/**
 * @brief Up button click handler: scroll up or pop if in error/loading state.
 * @details When READY, scrolls the content up by SCROLL_STEP pixels (clamped to 0).
 *          When not READY (loading or error), pops the window to dismiss the reader.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void reader_up_click(ClickRecognizerRef recognizer, void *ctx) {
  if (s_state != READER_STATE_READY) { window_stack_pop(true); return; }
  GPoint offset = scroll_layer_get_content_offset(s_scroll_layer);
  int new_y = offset.y + SCROLL_STEP;
  if (new_y > 0) new_y = 0;
#ifdef PBL_ROUND
  scroll_layer_set_content_offset(s_scroll_layer, GPoint(0, new_y), false);
#else
  scroll_layer_set_content_offset(s_scroll_layer, GPoint(0, new_y), true);
#endif
}

/**
 * @brief Down button click handler: scroll down or advance to next prayer if at the bottom.
 * @details When READY and in TRACKER mode at the bottom: if at the last rosary step, pops;
 *          otherwise calls tracker_advance(), pops without animation, prepares the next
 *          prayer, and re-pushes s_window.  When READY but not at bottom, scrolls down by
 *          SCROLL_STEP.  When not READY, pops to dismiss.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void reader_down_click(ClickRecognizerRef recognizer, void *ctx) {
  if (s_state != READER_STATE_READY) { window_stack_pop(true); return; }
  if (s_from_tracker && prv_at_bottom()) {
    bool at_last = (g_state.seq_index >= rosary_seq_len() - 1);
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

/**
 * @brief Select button click handler: close the reader window.
 * @details Pops the reader window off the stack, returning to the tracker or menu.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void reader_select_click(ClickRecognizerRef recognizer, void *ctx) {
  window_stack_pop(true);
}

/**
 * @brief Back button click handler: close the reader window.
 * @details Pops the reader window off the stack, returning to the tracker or menu.
 * @param recognizer The click recognizer (unused).
 * @param ctx        Unused context pointer.
 * @return void
 */
static void reader_back_click(ClickRecognizerRef recognizer, void *ctx) {
  window_stack_pop(true);
}

/**
 * @brief Click config provider for the reader window.
 * @details Registers: Up (scroll up / dismiss), Down (scroll down / auto-advance),
 *          Select (close), Back (close).
 * @param ctx Unused context pointer.
 * @return void
 */
static void reader_click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_UP,     reader_up_click);
  window_single_click_subscribe(BUTTON_ID_DOWN,   reader_down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, reader_select_click);
  window_single_click_subscribe(BUTTON_ID_BACK,   reader_back_click);
}

// ── Retry timer ───────────────────────────────────────────────────────────────

/**
 * @brief Retry timer callback: re-send the prayer request or show error if disconnected.
 * @details No-ops if s_state is no longer LOADING.  Checks Bluetooth; if disconnected
 *          shows the "no connection" error immediately.  Otherwise re-sends the prayer
 *          request via app_request_prayer().
 * @param context Unused context pointer.
 * @return void
 */
static void prv_retry_timer_callback(void *context) {
  s_retry_timer = NULL;
  if (s_state != READER_STATE_LOADING) return;

  if (!bluetooth_connection_service_peek()) {
    /* Phone disconnected — show error immediately */
    prv_stop_loading_anim();
    Layer *root = window_get_root_layer(s_window);
    prv_show_error(root, 0 /* PRAYER_ERR_NO_CONNECTION */);
    return;
  }

  /* Re-send request */
  app_request_prayer(prv_current_prayer_id());
}

/**
 * @brief Readings/Ping timeout callback: show a "no response" error if still LOADING.
 * @details No-ops if s_state is no longer LOADING (the response already arrived, or the
 *          window closed).  Otherwise reports either "Phone not connected" (if Bluetooth
 *          is down — the request almost certainly never reached the phone at all) or the
 *          generic "No response from phone" (Bluetooth is up, so the request presumably
 *          reached the phone, but nothing came back within PHONE_TIMEOUT_MS — could be the
 *          phone's own network, a blocked/failed HTTPS request to Universalis that never got
 *          far enough to hit fetchDailyReadings()'s own error paths, pkjs not processing the
 *          AppMessage at all, or the response failing to send back over AppMessage).
 *          One-shot: unlike prv_retry_timer_callback(), this never re-arms itself.
 * @param context Unused context pointer.
 * @return void
 */
static void prv_phone_timeout_callback(void *context) {
  s_retry_timer = NULL;
  if (s_state != READER_STATE_LOADING) return;

  APP_LOG(APP_LOG_LEVEL_WARNING, "reader: phone request timed out after %d ms",
          PHONE_TIMEOUT_MS);
  prv_stop_loading_anim();
  Layer *root = window_get_root_layer(s_window);
  prv_show_error(root, bluetooth_connection_service_peek() ? 2 /* PRAYER_ERR_TIMEOUT */
                                                             : 0 /* PRAYER_ERR_NO_CONNECTION */);
}

// ── Window handlers ───────────────────────────────────────────────────────────
/**
 * @brief Window load handler: resolve prayer content and enter appropriate state.
 *
 * If text is cached → READY: build scroll and text layers.
 * If text is NULL and no Bluetooth → ERROR.
 * If text is NULL and Bluetooth is up → LOADING: start animation and request.
 *
 * @param window The reader window being loaded.
 */
static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);

  /* Reset state for this load */
  s_state        = READER_STATE_LOADING;
  s_error_code   = 0;
  s_retry_count  = 0;
  s_anim_timer   = NULL;
  s_anim_layer   = NULL;
  s_error_layer  = NULL;
  s_scroll_layer = NULL;
  s_text_layer   = NULL;
  s_scroll_progress_layer = NULL;
#ifdef PBL_ROUND
  s_scroll_arrow_up   = NULL;
  s_scroll_arrow_down = NULL;
#endif

  const char *title = prv_resolve_title();
  const char *text  = prv_resolve_text();

  // The bead ring/column reflects g_state.seq_index, which only means anything when the
  // Reader was opened from an active Rosary (TRACKER mode). PRAYER/EXTRA (Prayer Drawer
  // lookups, not tied to any rosary position) and READINGS (no rosary context at all)
  // would otherwise show a stale/unrelated bead position.
  bool show_ring = (s_mode == READER_MODE_TRACKER);
  s_layout = window_base_load(window, show_ring, title);

  if (text != NULL) {
    /* Text is already cached — go straight to READY */
    s_state = READER_STATE_READY;
    prv_build_scroll_layers(root, text);
  } else if (!bluetooth_connection_service_peek()) {
    /* No Bluetooth — show error immediately */
    prv_show_error(root, 0 /* PRAYER_ERR_NO_CONNECTION */);
  } else {
    /* Start loading: animate and request */
    s_state = READER_STATE_LOADING;
    prv_start_loading_anim(root);
    if (s_mode == READER_MODE_READINGS) {
      // The ReadingsRequest was already sent by window_menu.c before this window was even
      // pushed (it needs the requested date, which isn't available here) — sending a
      // PrayerRequest here as well would be wrong: the phone doesn't have any fixed prayer
      // mapped to a "readings" id, and a resulting PrayerError would incorrectly land on
      // reader_window_prayer_failed() and pre-empt the real readings response. Just start a
      // one-shot timeout instead.
      s_retry_timer = app_timer_register(PHONE_TIMEOUT_MS, prv_phone_timeout_callback, NULL);
#if TESTING
    } else if (s_mode == READER_MODE_PING) {
      app_request_ping();
      s_retry_timer = app_timer_register(PHONE_TIMEOUT_MS, prv_phone_timeout_callback, NULL);
#endif
    } else {
      app_request_prayer(prv_current_prayer_id());
    }
  }

  window_set_click_config_provider(window, reader_click_config);
  prv_apply_theme();
}

/**
 * @brief Window unload handler: release cold strings and destroy all layers.
 * @param window The reader window being unloaded.
 */
static void window_unload(Window *window) {
  /* Stop any in-progress animation or retry timer */
  prv_stop_loading_anim();
  if (s_retry_timer) {
    app_timer_cancel(s_retry_timer);
    s_retry_timer = NULL;
  }

  lang_pack_release_cold();
  window_base_unload();
  prv_free_display_text();

  if (s_error_layer) {
    text_layer_destroy(s_error_layer);
    s_error_layer = NULL;
  }
  if (s_text_layer) {
    text_layer_destroy(s_text_layer);
    s_text_layer = NULL;
  }
  if (s_scroll_layer) {
    scroll_layer_destroy(s_scroll_layer);
    s_scroll_layer = NULL;
  }
  if (s_scroll_progress_layer) {
    layer_destroy(s_scroll_progress_layer);
    s_scroll_progress_layer = NULL;
  }
#ifdef PBL_ROUND
  if (s_scroll_arrow_up)   { layer_destroy(s_scroll_arrow_up);   s_scroll_arrow_up   = NULL; }
  if (s_scroll_arrow_down) { layer_destroy(s_scroll_arrow_down); s_scroll_arrow_down = NULL; }
#endif
}

// ── Public API ────────────────────────────────────────────────────────────────
/**
 * @brief Create the reader window and register its handlers.
 * @details Creates the Pebble Window with load and unload handlers.  Does not push
 *          the window; caller must call reader_window_prepare*() then push via
 *          reader_window_get().
 * @return void
 */
void reader_window_create(void) {
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){
    .load   = window_load,
    .unload = window_unload,
  });
}

/**
 * @brief Destroy the reader window and free its resources.
 * @details Destroys the Pebble Window if it exists and sets the pointer to NULL.
 *          Safe to call even if the window was never created.
 * @return void
 */
void reader_window_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}

/**
 * @brief Return the reader Window pointer.
 * @return Pointer to the reader Window, or NULL if not created.
 */
Window *reader_window_get(void) {
  return s_window;
}

/**
 * @brief Set up the reader to display a fixed-sequence prayer.
 * @details When from_tracker is true, sets mode to READER_MODE_TRACKER and resolves the
 *          prayer type from the current g_state step (auto-advance uses PRAYER_COUNT as a
 *          sentinel to re-resolve on load).  When false, sets READER_MODE_PRAYER and stores
 *          the explicit prayer_type.  Must be called before pushing the window.
 * @param from_tracker  true if opened from the tracker (uses current g_state step).
 * @param prayer_type   PrayerType to display; ignored when from_tracker is true.
 * @return void
 */
void reader_window_prepare(bool from_tracker, PrayerType prayer_type) {
  if (from_tracker) {
    s_mode = READER_MODE_TRACKER;
    RosaryStep step;
    rosary_get_step(g_state.seq_index, &step);
    s_prayer_type = step.prayer_type;
  } else {
    s_mode = READER_MODE_PRAYER;
    s_prayer_type = prayer_type;
  }
}

/**
 * @brief Set up the reader to display an extra prayer by index.
 * @details Sets mode to READER_MODE_EXTRA and stores the index.
 *          Must be called before pushing the window.
 * @param extra_index Zero-based index within extra_prayers.
 * @return void
 */
void reader_window_prepare_extra(int extra_index) {
  s_mode        = READER_MODE_EXTRA;
  s_extra_index = extra_index;
}

/**
 * @brief Set up the reader to display the most recently received daily readings.
 * @details Sets mode to READER_MODE_READINGS.  Must be called before pushing the window.
 * @return void
 */
void reader_window_prepare_readings(void) {
  s_mode = READER_MODE_READINGS;
}

/**
 * @brief Set up the reader to display the first-run Traditional/Complete explainer.
 * @details Sets mode to READER_MODE_EXPLAINER.  Text is static (compiled in, no fetch),
 *          so the window goes straight to READY on load like any other cached text.
 *          Must be called before pushing the window.
 * @return void
 */
void reader_window_prepare_explainer(void) {
  s_mode = READER_MODE_EXPLAINER;
}

#if TESTING
/**
 * @brief Set up the reader to run a diagnostic ping round-trip to the phone.
 * @details Sets mode to READER_MODE_PING and clears any previous reply text.
 *          Must be called before pushing the window.
 * @return void
 */
void reader_window_prepare_ping(void) {
  s_mode          = READER_MODE_PING;
  s_ping_received = false;
  s_ping_text[0]  = '\0';
}
#endif /* TESTING */

/**
 * @brief Called by main.c when MESSAGE_KEY_PrayerResponse arrives.
 *
 * If the window is visible and in the LOADING state, cancels the animation
 * and retry timers, builds the scroll and text layers, and transitions to
 * READER_STATE_READY.  Also re-resolves and re-applies the title: for
 * READER_MODE_READINGS the title at window-load time is just the "Loading..."
 * placeholder set synchronously before the request even goes out — the real title
 * (and whether it needs to marquee-scroll) is only known once this fires.
 */
void reader_window_prayer_received(void) {
  if (!s_window || !window_is_loaded(s_window)) return;
  if (s_state != READER_STATE_LOADING) return;

  const char *text = prv_resolve_text();
  if (!text) return;  /* cache not yet updated — shouldn't happen but guard */

  /* Stop loading animation */
  prv_stop_loading_anim();
  if (s_retry_timer) {
    app_timer_cancel(s_retry_timer);
    s_retry_timer = NULL;
  }

  s_state = READER_STATE_READY;
  window_base_set_title(prv_resolve_title());
  Layer *root = window_get_root_layer(s_window);
  prv_build_scroll_layers(root, text);
  prv_apply_theme();
}

/**
 * @brief Called by main.c when MESSAGE_KEY_PrayerError arrives.
 *
 * If in LOADING state and retry count < READER_MAX_RETRIES, schedules a
 * retry after READER_RETRY_MS.  Otherwise transitions to READER_STATE_ERROR.
 *
 * @param error_code PRAYER_ERR_* value indicating the failure reason.
 */
void reader_window_prayer_failed(int error_code) {
  if (!s_window || !window_is_loaded(s_window)) return;
  if (s_state != READER_STATE_LOADING) return;

  if (s_retry_count < READER_MAX_RETRIES) {
    s_retry_count++;
    APP_LOG(APP_LOG_LEVEL_WARNING, "reader: prayer fetch failed, retry %d/%d",
            s_retry_count, READER_MAX_RETRIES);
    s_retry_timer = app_timer_register(READER_RETRY_MS, prv_retry_timer_callback, NULL);
  } else {
    APP_LOG(APP_LOG_LEVEL_ERROR, "reader: prayer fetch failed after %d retries", READER_MAX_RETRIES);
    prv_stop_loading_anim();
    if (s_retry_timer) {
      app_timer_cancel(s_retry_timer);
      s_retry_timer = NULL;
    }
    Layer *root = window_get_root_layer(s_window);
    prv_show_error(root, error_code);
    prv_apply_theme();
  }
}

#if TESTING
/**
 * @brief Called by main.c when MESSAGE_KEY_PingResponse arrives.
 * @details No-ops unless the reader is visible, LOADING, and in READER_MODE_PING. Mirrors
 *          reader_window_prayer_received(): cancels the pending timeout timer, stores the
 *          reply text, and transitions to READY.
 * @param text The reply text sent by pkjs.
 * @return void
 */
void reader_window_ping_received(const char *text) {
  if (!s_window || !window_is_loaded(s_window)) return;
  if (s_state != READER_STATE_LOADING || s_mode != READER_MODE_PING) return;

  strncpy(s_ping_text, text ? text : "", sizeof(s_ping_text) - 1);
  s_ping_text[sizeof(s_ping_text) - 1] = '\0';
  s_ping_received = true;

  prv_stop_loading_anim();
  if (s_retry_timer) {
    app_timer_cancel(s_retry_timer);
    s_retry_timer = NULL;
  }

  s_state = READER_STATE_READY;
  Layer *root = window_get_root_layer(s_window);
  prv_build_scroll_layers(root, s_ping_text);
  prv_apply_theme();
}
#endif /* TESTING */

/**
 * @brief Called by main.c when the watch's own AppMessage send of a ReadingsRequest (or,
 *        in TESTING builds, a PingRequest) fails.
 * @details No-ops unless the reader is visible, LOADING, and in READER_MODE_READINGS (or
 *          READER_MODE_PING) — this is specifically about the watch's own outbound send
 *          failing before it ever reaches the phone (app_message_outbox_failed), not a
 *          PrayerError *response* from the phone (that's reader_window_prayer_failed()).
 *          Cancels the pending PHONE_TIMEOUT_MS timer (no need to wait it out — we already
 *          know this failed) and shows the error immediately.  Never retries: a failed send
 *          here means nothing reached the phone, so there is nothing for the phone to have
 *          acted on.
 * @return void
 */
void reader_window_request_send_failed(void) {
  if (!s_window || !window_is_loaded(s_window)) return;
  if (s_state != READER_STATE_LOADING) return;
  bool relevant_mode = (s_mode == READER_MODE_READINGS);
#if TESTING
  relevant_mode = relevant_mode || (s_mode == READER_MODE_PING);
#endif
  if (!relevant_mode) return;

  APP_LOG(APP_LOG_LEVEL_ERROR, "reader: request failed to send to phone");
  if (s_retry_timer) {
    app_timer_cancel(s_retry_timer);
    s_retry_timer = NULL;
  }
  prv_stop_loading_anim();
  Layer *root = window_get_root_layer(s_window);
  prv_show_error(root, 3 /* local AppMessage send failure */);
  prv_apply_theme();
}

#endif /* !PBL_PLATFORM_APLITE */
