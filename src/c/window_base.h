#pragma once
#include <pebble.h>
#include "rosary_data.h"

// ── WindowBaseLayout ──────────────────────────────────────────────────────────
//
// Returned by window_base_load(). Describes the usable content area after the
// bead tracker (ring on round, column+strip on rect) and title bar have been
// placed. Callers create their own content layers using these values.

typedef struct {
  // Content area — place text layers, scroll layers, etc. here
  GRect content_rect;

  // Content width (may be narrower than content_rect.size.w on round due to
  // chord geometry). Use this for text measurement and ScrollLayer content size.
  int   content_w;

  // On round: scroll_h is the height of the scrollable area inside the ring.
  // On rect:  same as content_rect.size.h.
  int   scroll_h;
} WindowBaseLayout;

// ── window_base_load ──────────────────────────────────────────────────────────
//
// Call from window_load(). Creates and adds all structural layers:
//   - Round: full-screen ring layer (always)
//   - Rect:  rosary column (left), bead strip (right), title-bar background
//   - Both:  title TextLayer showing the provided title string
//
// Parameters:
//   window    — the window being loaded
//   show_ring — if true, the bead tracker ring/column/strip is drawn
//   title     — string to display in the title bar (must remain valid for the
//               window's lifetime; not copied)
//
// Returns a WindowBaseLayout describing where callers should place their layers.
WindowBaseLayout window_base_load(Window *window, bool show_ring, const char *title);

// ── window_base_unload ────────────────────────────────────────────────────────
//
// Call from window_unload(). Destroys all layers created by window_base_load().
void window_base_unload(void);

// ── window_base_refresh ───────────────────────────────────────────────────────
//
// Marks all structural layers dirty. Call after g_state.seq_index changes
// (e.g. on bead advance) so the ring/column/strip redraws.
void window_base_refresh(void);

// ── window_base_apply_theme ───────────────────────────────────────────────────
//
// Updates window background color and marks structural layers dirty.
// Call from window_appear() and whenever the theme changes.
void window_base_apply_theme(Window *window);

// Variant that accepts a pre-computed palette (e.g. theme_get_colors_neutral()).
// Use when the caller needs a color scheme that differs from the global theme.
#include "theme.h"
void window_base_apply_theme_colors(Window *window, ThemeColors tc);

// ── window_base_set_title ─────────────────────────────────────────────────────
//
// Updates the title text after load (e.g. when the current prayer changes).
// The string must remain valid as long as the window is visible.
void window_base_set_title(const char *title);

// ── window_base_raise_ring_to_front ───────────────────────────────────────────
//
// Re-stacks the ring/column layer (and, on rect screens, the right decade bead
// strip) above all their current siblings. Callers that add their own content
// layers to root *after* window_base_load() (e.g. a window that (re)builds its
// content layers on a later state transition, not only at load time) should
// call this afterward so the bead tracker always renders on top — content
// must never visually cover the ring/column or the decade strip. No-op for
// whichever layer doesn't exist (show_ring was false, or round has no strip).
void window_base_raise_ring_to_front(void);
