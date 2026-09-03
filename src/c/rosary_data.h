#pragma once
#include <pebble.h>

// ── Diagnostics build flag ───────────────────────────────────────────────────
// Set to 1 to compile in the diagnostic tooling used while debugging watch<->phone
// communication (Settings → "Test Phone Connection" ping round-trip, plus its pkjs
// counterpart — see TESTING in src/pkjs/index.js and src/pkjs/config.js, which must be
// flipped together with this). Off by default: the underlying Daily Readings bug is fixed,
// so normal builds ship without the diagnostic UI.
#ifndef TESTING
#define TESTING 0
#endif

// ── Dark Praying feature flag ────────────────────────────────────────────────
// Gates the "Dark Praying" setting (suppress the backlight while advancing beads in the
// Tracker in Traditional mode).  Isolated behind a flag because it relies on
// light_enable(false) overriding the firmware's backlight-on-button behavior, which is
// not guaranteed on all firmware — flip to 0 (together with FEATURE_DARK_PRAYING in
// src/pkjs/config.js) to remove the setting everywhere if hardware testing shows it
// doesn't work.
#ifndef FEATURE_DARK_PRAYING
#define FEATURE_DARK_PRAYING 1
#endif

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
  PRAYER_APOSTLES_CREED,
  PRAYER_COUNT
} PrayerType;

typedef enum {
  MYSTERY_JOYFUL = 0,
  MYSTERY_SORROWFUL,
  MYSTERY_GLORIOUS,
  MYSTERY_LUMINOUS,
  MYSTERY_COUNT
} MysteryType;

// ── Chapter types ────────────────────────────────────────────────────────────

#define CHAPTER_TYPE_INTRO            0
#define CHAPTER_TYPE_DECADE           1
#define CHAPTER_TYPE_CONCLUSION       2
#define CHAPTER_TYPE_COUNT            3

// 7 chapters: intro + 5 decades + conclusion
#define ROSARY_NUM_CHAPTERS 7

// ── Bead type values (has_a_bead field) ──────────────────────────────────────

#define BEAD_NONE   0  // no physical bead — step shown in Complete mode only
#define BEAD_CROSS  1  // cross pendant
#define BEAD_SMALL  2  // small bead
#define BEAD_BIG    3  // large/decade bead

// ── Step definition (used in chapter arrays) ─────────────────────────────────

typedef struct {
  uint8_t prayer;      // PrayerType value
  uint8_t has_a_bead;  // BEAD_* constant
} RosaryStepDef;

// ── Rosary sequence data (defined in rosary_data.c) ──────────────────────────

// g_rosary_chapters[i]: chapter type (CHAPTER_TYPE_*) for chapter i
extern const uint8_t g_rosary_chapters[ROSARY_NUM_CHAPTERS];

// g_chapter_structure[t]: step definition array for chapter type t
extern const RosaryStepDef * const g_chapter_structure[CHAPTER_TYPE_COUNT];

// Length (number of steps) of each chapter type
extern const uint8_t g_chapter_structure_len[CHAPTER_TYPE_COUNT];

// Max sequence length. Use rosary_seq_len() at runtime for the active mode.
#define ROSARY_SEQ_LEN 81

// ── Derived step info ────────────────────────────────────────────────────────

typedef struct {
  PrayerType prayer_type;
  uint8_t    chapter_index;   // 0–6 (which of the 7 chapters)
  uint8_t    local_step;      // 0-based within chapter
  uint8_t    local_total;     // total prayers in this chapter type
  uint8_t    mystery_index;   // 0–4 for decades, 0xFF for intro/conclusion
  uint8_t    hail_mary_count; // 1–N for HAIL_MARY (Nth in chapter), 0 otherwise
  uint8_t    hail_mary_total; // total Hail Marys in this chapter type, 0 if not HAIL_MARY
  uint8_t    bead_type;       // BEAD_* for this step
  uint8_t    next_bead_type;  // BEAD_* for the next step (BEAD_NONE if last step)
} RosaryStep;

#define NO_MYSTERY 0xFF

// Fill a RosaryStep from a flat seq_index (0..rosary_seq_len()-1)
void rosary_get_step(uint16_t seq_index, RosaryStep *out);

// Return the active sequence length for the current rosary_mode setting
uint16_t rosary_seq_len(void);

// ── App State ─────────────────────────────────────────────────────────────────

typedef struct {
  MysteryType   mystery;
  uint16_t      seq_index;
} RosaryState;

// ── Rosary Mode ───────────────────────────────────────────────────────────────

typedef enum {
  ROSARY_MODE_TRADITIONAL = 0, // Sign of Cross + Apostles' Creed on same step (cross bead)
  ROSARY_MODE_COMPLETE,        // Apostles' Creed gets its own bead after Sign of Cross
  ROSARY_MODE_COUNT
} RosaryMode;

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

// ── Vibration Level ──────────────────────────────────────────────────────────

typedef enum {
  VIB_OFF = 0,   // no vibration
  VIB_LOW,       // subtle short taps
  VIB_HIGH,      // default; the original short/double pulses
  VIB_LEVEL_COUNT
} VibrationLevel;

// ── Prayer Text Font Size (Reader window) ────────────────────────────────────

typedef enum {
  FONT_SIZE_SMALL = 0,
  FONT_SIZE_MEDIUM,   // default; matches the original hardcoded GOTHIC_18
  FONT_SIZE_LARGE,
  FONT_SIZE_COUNT
} PrayerFontSize;

// ── App Settings (phone-configurable) ────────────────────────────────────────

typedef struct {
  AutoAdvanceMode auto_advance;
  ColorTheme      theme;
  RosaryMode      rosary_mode;
  bool            fatima_included;
  bool            vibration_enabled; // legacy on/off; superseded by vibration_level but
                                     // kept in place so old persisted blobs still map,
                                     // and kept in sync for downgrade safety
  BeadDirection   bead_direction;   // round platforms only; ignored on rect
  PrayerFontSize  font_size;        // fields from here on are appended in release order:
                                     // old persisted blobs are shorter, and
                                     // persist_read_data leaves missing tail fields at
                                     // their g_settings initializer defaults
  VibrationLevel  vibration_level;  // v1.2.0+: Off / Low / High
#if FEATURE_DARK_PRAYING
  bool            dark_praying;     // v1.2.0+: keep backlight off in Tracker
                                     // (Traditional mode only)
#endif
} AppSettings;

// ── Persistent Storage Keys ──────────────────────────────────────────────────

#define PERSIST_KEY_HAS_STATE  1
#define PERSIST_KEY_MYSTERY    2
#define PERSIST_KEY_SEQ_INDEX  3
#define PERSIST_KEY_SETTINGS   5
#define PERSIST_KEY_SEEN_MODE_EXPLAINER 8
// Keys 10-60: reserved by lang_pack.h's LANG_PACK_KEY_HEADER/_DATA_BASE/_DATA_MAX (the
// dormant full-pack-download path — not currently compiled, kept reserved regardless).
// Keys 65-73: chrome-strings persistence — see CHROME_PERSIST_KEY_META/_DATA_BASE in
// lang_pack.c (not exposed in a header; only lang_pack.c touches them).

// ── Data Tables (defined in rosary_data.c) ───────────────────────────────────

extern const char * const g_prayer_short_names[PRAYER_COUNT];

// ── Global Settings Instance (defined in main.c) ─────────────────────────────
extern AppSettings g_settings;

// ── Helpers ──────────────────────────────────────────────────────────────────

MysteryType get_smart_mystery(void);
const char *get_day_mystery_label(void);  // e.g. "Monday: Joyful"
