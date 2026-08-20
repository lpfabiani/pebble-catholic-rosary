#pragma once
#include <pebble.h>
#include "rosary_data.h"

// ── Theme palette ─────────────────────────────────────────────────────────────
//
// Centralises all colour decisions so windows never hard-code GColor* values.
// Call theme_get_colors() once in window_load / window_appear and use the
// returned struct for every text_layer_set_text_color() and fill call.
//
// On aplite (B&W) all themes collapse to black-on-white or white-on-black.

typedef struct {
  GColor background;        // window background (main text area)
  GColor primary;           // prayer name (largest text)
  GColor secondary;         // header / section label
  GColor accent;            // bead counter ("4 / 10")
  GColor dim;               // subtitle / hint text
  GColor scrollbar_track;
  GColor scrollbar_thumb;
  // ── Bead column / strip ──────────────────────────────────────────────────
  GColor title_bg;          // header bar background (used also for bead background)
  GColor bead_border;       // bead border color, specially important for future beads
  GColor bead_active;       // active (current) bead fill
  GColor bead_done;         // completed bead fill
} ThemeColors;

// ── Mystery-specific bead colors (color theme only) ──────────────────────────
//
// Call theme_get_mystery_colors() to get bead_active / bead_done
// for the currently active mystery in THEME_COLOR mode.
// On Dark/Light and B&W platforms, mystery colors are not used.

// g_state is defined in main.c; theme.h needs it for THEME_COLOR mystery lookup.
extern RosaryState g_state;

#ifdef PBL_COLOR
typedef struct {
  GColor bg;     // column background
  GColor active; // current bead fill
  GColor done;   // completed bead fill (always white in color mode)
  GColor future; // future bead stroke
} MysteryBeadColors;

static inline MysteryBeadColors theme_mystery_bead_colors(MysteryType mystery) {
  MysteryBeadColors m;
  switch (mystery) {
    case MYSTERY_JOYFUL:
      m.bg     = GColorDukeBlue;
      m.active = GColorWhite;
      m.done   = GColorLightGray;
      m.future = GColorWhite;
      break;
    case MYSTERY_SORROWFUL:
      m.bg     = GColorImperialPurple;
      m.active = GColorWhite;
      m.done   = GColorLightGray;
      m.future = GColorWhite;
      break;
    case MYSTERY_GLORIOUS:
      m.bg     = GColorChromeYellow;
      m.active = GColorWhite;
      m.done   = GColorLightGray;
      m.future = GColorBlack;
      break;
    case MYSTERY_LUMINOUS:
    default:
      m.bg     = GColorPictonBlue;
      m.active = GColorWhite;
      m.done   = GColorOxfordBlue;  // GColorLightGray was too close to PictonBlue to tell apart
      m.future = GColorBlack;
      break;
  }
  return m;
}
#endif /* PBL_COLOR */

static inline ThemeColors theme_get_colors(void) {
  ThemeColors c;

#ifdef PBL_COLOR
  switch (g_settings.theme) {
    case THEME_LIGHT:
      c.background      = GColorWhite;
      c.primary         = GColorBlack;
      c.secondary       = GColorDarkGray;
      c.accent          = GColorBlack;
      c.dim             = GColorDarkGray;
      c.scrollbar_track = GColorLightGray;
      c.scrollbar_thumb = GColorBlack;
      // Light: inverted columns — black bg, white beads
      c.title_bg        = GColorBlack;
      c.bead_active     = GColorWhite;
      c.bead_done       = GColorDarkGray;
      c.bead_border     = GColorWhite;
      break;

    case THEME_COLOR: {
      // Color: main area white-on-black, bead columns mystery-specific
      MysteryBeadColors mb = theme_mystery_bead_colors(g_state.mystery);
      c.background      = GColorWhite;
      c.primary         = GColorBlack;
      c.secondary       = mb.bg ;
      c.accent          = GColorBlue;
      c.dim             = GColorDarkGray;
      c.scrollbar_track = mb.bg ;
      c.scrollbar_thumb = mb.bg ;
      c.title_bg        = mb.bg;
      c.bead_active     = mb.active;
      c.bead_done       = mb.done;
      c.bead_border     = mb.future;
      break;
    }

    case THEME_DARK:
    default:
      c.background      = GColorBlack;
      c.primary         = GColorWhite;
      c.secondary       = GColorLightGray;
      c.accent          = GColorWhite;
      c.dim             = GColorLightGray;
      c.scrollbar_track = GColorDarkGray;
      c.scrollbar_thumb = GColorWhite;
      // Dark: inverted columns — white bg, black beads
      c.title_bg        = GColorWhite;
      c.bead_active     = GColorBlack;
      c.bead_done       = GColorDarkGray;
      c.bead_border     = GColorBlack;
      break;
  }
#else
  // Aplite / diorite: two themes (Dark and Light only, no Color)
  if (g_settings.theme == THEME_LIGHT) {
    c.background      = GColorWhite;
    c.primary         = GColorBlack;
    c.secondary       = GColorBlack;
    c.accent          = GColorBlack;
    c.dim             = GColorDarkGray;
    c.scrollbar_track = GColorLightGray;
    c.scrollbar_thumb = GColorBlack;
    // Light: inverted columns — black bg, white beads
    c.title_bg        = GColorBlack;
    c.bead_active     = GColorWhite;
    c.bead_done       = GColorDarkGray;
    c.bead_border     = GColorWhite;
  } else {
    // THEME_DARK (default)
    c.background      = GColorBlack;
    c.primary         = GColorWhite;
    c.secondary       = GColorWhite;
    c.accent          = GColorWhite;
    c.dim             = GColorDarkGray;
    c.scrollbar_track = GColorBlack;
    c.scrollbar_thumb = GColorWhite;
    // Dark: inverted columns — white bg, black beads
    c.title_bg        = GColorWhite;
    c.bead_active     = GColorBlack;
    c.bead_done       = GColorDarkGray;
    c.bead_border     = GColorBlack;
  }
#endif

  return c;
}

/**
 * Returns theme colors for contexts without a mystery (e.g. Daily Readings reader).
 * On THEME_COLOR, substitutes a neutral teal palette instead of mystery-specific colors.
 * On THEME_DARK/LIGHT and B&W platforms, identical to theme_get_colors().
 */
static inline ThemeColors theme_get_colors_neutral(void) {
#ifdef PBL_COLOR
  if (g_settings.theme == THEME_COLOR) {
    ThemeColors c;
    c.background      = GColorWhite;
    c.primary         = GColorBlack;
    c.secondary       = GColorTiffanyBlue;
    c.accent          = GColorBlue;
    c.dim             = GColorDarkGray;
    c.scrollbar_track = GColorTiffanyBlue;
    c.scrollbar_thumb = GColorTiffanyBlue;
    c.title_bg        = GColorTiffanyBlue;
    c.bead_active     = GColorWhite;
    c.bead_done       = GColorLightGray;
    c.bead_border     = GColorBlack;
    return c;
  }
#endif
  return theme_get_colors();
}
