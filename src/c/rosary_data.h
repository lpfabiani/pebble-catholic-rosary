#pragma once
#include <pebble.h>

// ── Enums ────────────────────────────────────────────────────────────────────

typedef enum {
  PRAYER_SIGN_OF_CROSS = 0,
  PRAYER_OPENING_INVOCATION,
  PRAYER_GLORY_BE,
  PRAYER_ANNOUNCE_MYSTERY,
  PRAYER_OUR_FATHER,
  PRAYER_HAIL_MARY,
  PRAYER_FATIMA,
  PRAYER_HAIL_HOLY_QUEEN,
  PRAYER_CLOSING_DIALOGUE,
  PRAYER_LITANY_OF_LORETO,
  PRAYER_COUNT
} PrayerType;

typedef enum {
  MYSTERY_JOYFUL = 0,
  MYSTERY_SORROWFUL,
  MYSTERY_GLORIOUS,
  MYSTERY_LUMINOUS,
  MYSTERY_COUNT
} MysteryType;

// ── Rosary Sequence Step ─────────────────────────────────────────────────────

#define NO_MYSTERY 0xFF

typedef struct {
  PrayerType prayer_type;
  uint8_t    global_step;     // 1–7
  uint8_t    local_step;      // 0-based within section
  uint8_t    local_total;     // total steps in this section
  uint8_t    hail_mary_count; // 1–10 for HAIL_MARY, 0 otherwise
  uint8_t    mystery_index;   // 0–4, or NO_MYSTERY for intro/conclusion
} RosaryStep;

#define ROSARY_SEQ_LEN 77

// ── App State ─────────────────────────────────────────────────────────────────

typedef struct {
  MysteryType   mystery;
  uint16_t      seq_index;
} RosaryState;

// ── Auto-Advance Mode ─────────────────────────────────────────────────────────

typedef enum {
  AUTO_ADVANCE_OFF = 0,       // just close Reader, stay on same Tracker bead
  AUTO_ADVANCE_NEXT,          // close Reader and advance to next bead
  AUTO_ADVANCE_NEXT_AND_OPEN, // advance and immediately open next prayer text
  AUTO_ADVANCE_COUNT
} AutoAdvanceMode;

// ── Color Theme ───────────────────────────────────────────────────────────────

typedef enum {
  THEME_DARK = 0,
  THEME_LIGHT,
#ifdef PBL_COLOR
  THEME_COLOR,  // mystery-specific colors (color platforms only)
#endif
  THEME_COUNT
} ColorTheme;

// ── Bead Direction (round platforms only) ────────────────────────────────────

typedef enum {
  BEAD_DIR_CCW = 0,  // counter-clockwise (default)
  BEAD_DIR_CW  = 1,  // clockwise
  BEAD_DIR_COUNT
} BeadDirection;

// ── App Settings (phone-configurable) ────────────────────────────────────────

typedef struct {
  AutoAdvanceMode auto_advance;
  ColorTheme      theme;
  bool            fatima_included;
  bool            vibration_enabled;
  BeadDirection   bead_direction;   // round platforms only; ignored on rect
} AppSettings;

// ── Persistent Storage Keys ──────────────────────────────────────────────────

#define PERSIST_KEY_HAS_STATE  1
#define PERSIST_KEY_MYSTERY    2
#define PERSIST_KEY_SEQ_INDEX  3
#define PERSIST_KEY_SETTINGS   5

// ── Data Tables (defined in rosary_data.c) ───────────────────────────────────

extern const RosaryStep g_sequence[ROSARY_SEQ_LEN];

extern const char * const g_prayer_short_names[PRAYER_COUNT];

// ── Global Settings Instance (defined in main.c) ─────────────────────────────
extern AppSettings g_settings;

// ── Helpers ──────────────────────────────────────────────────────────────────

MysteryType get_smart_mystery(void);
const char *get_day_mystery_label(void);  // e.g. "Monday: Joyful"
