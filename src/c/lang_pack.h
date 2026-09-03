#pragma once
#include <pebble.h>
#include "rosary_data.h"

// ════════════════════════════════════════════════════════════════════════════
//  lang_pack — Language Pack Abstraction Layer
// ════════════════════════════════════════════════════════════════════════════
//
//  Single point of access for all localised strings.  The rest of the app
//  (windows, tracker, reader, menu) never reads persist storage, never
//  touches the raw language pack bytes, and never knows whether the source
//  is a downloaded pack or the compile-time fallback strings.
//
//  Caller contract
//  ───────────────
//  • Strings returned by lang_get_* are valid until the next call to
//    lang_pack_unload_cold() or until app exit.  Callers must NOT free them.
//  • "Hot" strings (ui, prayer titles, mystery names, Our Father, Hail Mary,
//    Glory Be) are always resident after lang_pack_init().
//  • "Cold" strings (litany, hail holy queen, closing dialogue, mystery
//    intros, extra prayers) are loaded on demand and freed when the caller
//    calls lang_pack_release_cold().  Only one cold string is live at a time.
//  • If no pack is cached and no fallback is compiled in, functions return
//    a safe empty string "".
//
//  Storage layout (uncompressed, Option A — see design.md)
//  ────────────────────────────────────────────────────────
//  Key 10  : LangPackHeader  (fixed 32-byte struct)
//  Key 11… : raw string blob, 248 bytes per key, sequential
//             Blob = null-terminated strings in extraction order,
//             preceded by a uint16_t offset table (one entry per string).
//
// ════════════════════════════════════════════════════════════════════════════

// ── Pack availability ────────────────────────────────────────────────────────

/** True if a valid language pack is cached in persistent storage. */
bool lang_pack_is_available(void);

/**
 * Call once at app init.  Loads all hot strings into RAM.
 * If no pack is available, falls back to USE_HARDCODED_STRINGS if compiled,
 * otherwise hot strings return "".
 */
void lang_pack_init(void);

/** Release hot-string RAM.  Call at app deinit. */
void lang_pack_deinit(void);

// ── Pack ingestion (called by AppMessage receiver) ───────────────────────────

/**
 * Persist storage keys for the language pack.
 * Key 10 = header, key 11 = data blob (written in one shot).
 */
#define LANG_PACK_KEY_HEADER    10
#define LANG_PACK_KEY_DATA_BASE 11
#define LANG_PACK_KEY_DATA_MAX  60   /* inclusive — 50 data keys max */
#define LANG_PACK_CHUNK_SIZE    248  /* bytes per chunk — kept for compat */

/** Binary header written to LANG_PACK_KEY_HEADER (exactly 32 bytes). */
typedef struct __attribute__((packed)) {
  uint8_t  version;           /* pack format version, currently 1          */
  uint8_t  num_strings;       /* total strings in blob (currently 85)      */
  uint16_t total_data_bytes;  /* byte length of the full data blob         */
  uint32_t crc32;             /* reserved / unused in new protocol         */
  char     language_code[10]; /* null-terminated, e.g. "en-us"             */
  uint8_t  _pad[14];          /* reserved, zeroed                          */
} LangPackHeader;             /* = 32 bytes */

/**
 * Called by main.c when MetaResponse arrives.
 * Stores the metadata blob in persistent storage and reloads hot strings.
 * Replaces the old write_chunk/commit flow.
 * @param data Pointer to the raw metadata blob bytes.
 * @param len  Byte length of the blob.
 * @return true on success, false on failure (malloc or persist error).
 */
bool lang_meta_received(const uint8_t *data, uint16_t len);

// ── Prayer ID encoding ────────────────────────────────────────────────────────

/**
 * Encode a prayer ID for a fixed-sequence prayer request.
 * @param type PrayerType (0–9).
 * @return int32_t prayer_id = (int32_t)type
 */
int32_t lang_prayer_id_fixed(PrayerType type);

/**
 * Encode a prayer ID for a mystery introduction request.
 * @param family       MysteryType (0–3).
 * @param mystery_index Mystery index within the family (0–4).
 * @return int32_t prayer_id = 100 + family * 10 + mystery_index
 */
int32_t lang_prayer_id_mystery(MysteryType family, int mystery_index);

/**
 * Encode a prayer ID for an extra prayer request.
 * @param extra_index Zero-based index within extra_prayers.
 * @return int32_t prayer_id = 200 + extra_index
 */
int32_t lang_prayer_id_extra(int extra_index);

/**
 * Encode the prayer ID used for the daily readings text.
 * @return int32_t prayer_id = 300
 */
int32_t lang_prayer_id_readings(void);

// ── Daily readings cache ──────────────────────────────────────────────────────

/**
 * Store incoming daily readings title and text.
 * Called by main.c when MESSAGE_KEY_ReadingsTitle/Text arrive.
 * Text is stored in the cold buffer under lang_prayer_id_readings().
 * On aplite the text is capped at 256 bytes to protect the heap.
 */
void lang_readings_received(const char *title, const char *text);

/** Return the most recently received readings title, or "" if none. */
const char *lang_readings_title(void);

/**
 * Return the most recently received readings text, or NULL if not yet received.
 * The pointer is valid until lang_pack_release_cold() is called.
 */
const char *lang_readings_text(void);

// ── Prayer cache (download path) ──────────────────────────────────────────────

/**
 * Called by main.c when MESSAGE_KEY_PrayerResponse arrives.
 * Stores the received title and text in the appropriate cache slot.
 * @param prayer_id The prayer_id that was requested.
 * @param title     Localised prayer title, or NULL to keep the built-in title.
 * @param text      Null-terminated prayer text received from the phone.
 */
void lang_prayer_cache_received(int32_t prayer_id, const char *title, const char *text);

/**
 * Called by main.c when MESSAGE_KEY_PrayerError arrives.
 * Marks the pending prayer as failed and clears in-flight state.
 * @param prayer_id The prayer_id that failed.
 */
void lang_prayer_cache_failed(int32_t prayer_id);

/**
 * Set the pending prayer ID before sending a request to the phone.
 * Called by window_reader.c before it sends the AppMessage request.
 * @param prayer_id The prayer_id about to be requested.
 */
void lang_prayer_set_pending(int32_t prayer_id);

/**
 * Return true if a prayer fetch is currently in flight (request sent,
 * no response or error received yet).
 * @return true if fetch is in flight.
 */
bool lang_prayer_fetch_in_flight(void);

// ── UI string indices (pass to lang_ui()) ────────────────────────────────────
// Must match the JS serialiser order and IDX_UI_* in lang_pack.c.

#define LANG_UI_INTRODUCTION       0
#define LANG_UI_CONCLUSION         1
#define LANG_UI_PAUSE_REFLECTION   2
#define LANG_UI_RESUME             3
#define LANG_UI_TODAY_MYSTERY      4
#define LANG_UI_ROSARY             5
#define LANG_UI_PRAYER_DRAWER      6
#define LANG_UI_ALL_ROSARY_PRAYERS 7

// ── Chrome strings (v1.3.0+) ──────────────────────────────────────────────────
// Menu/tracker/readings-menu chrome the watch batch-fetches from the phone once per
// non-builtin language (see ChromeRequest/ChromeResponse below and
// buildChromeResponse() in src/pkjs/index.js). Indices 0–32 below cover content that
// already has a home elsewhere in the pack (ui.*/days/mystery family/short/fixed prayer
// titles) but never had a fetch mechanism to serve it before this — see lang_ui(),
// lang_mystery_family_name/short(), and lang_prayer_title() in lang_pack.c, which all
// now check this cache first. Indices 33+ are genuinely new pack fields with no other
// home, exposed only via lang_chrome_*() below.
// 45-72: Settings menu strings (v1.3.0 follow-up) — deliberately deferred when chrome
// strings first shipped, added once real testing showed the Settings menu was the one
// remaining untranslated surface. See CHROME_SETTINGS_STR_BASE and
// lang_chrome_settings_str() below.
#define CHROME_COUNT 73
// 0-7:  same order/meaning as LANG_UI_* above
// 8-14: ui.days[0..6]
// 15-18: mystery family name, MysteryType order (joyful,sorrowful,glorious,luminous)
// 19-22: mystery family short, same order
// 23-32: fixed prayer titles, PrayerType order with ANNOUNCE_MYSTERY skipped (see
//        CHROME_PRAYER_TITLE_BASE below and its use in lang_prayer_title())
#define CHROME_PRAYER_TITLE_BASE   23
#define CHROME_DAILY_READINGS      33
#define CHROME_SETTINGS            34
#define CHROME_JUMP_TO             35
#define CHROME_ROSARY_COMPLETE     36
#define CHROME_PRAYING             37
#define CHROME_CHOOSE_DAY          38
#define CHROME_TODAY               39
#define CHROME_READING_LABEL_BASE  40  /* +0..4: 1st Reading, Psalm, 2nd Reading, Gospel Accl., Gospel */

// 45-72: Settings menu strings, indexed via CS_* local constants + lang_chrome_settings_str().
// "Praying" (the category label) reuses CHROME_PRAYING above rather than a new field —
// same word, same meaning. CW/CCW (bead direction, round-only) stays untranslated: a
// niche cosmetic setting, not worth a schema field.
#define CHROME_SETTINGS_STR_BASE 45
#define CS_APPEARANCE        0   /* category label */
#define CS_ABOUT             1   /* category label */
#define CS_APPEARANCE_SUB    2   /* "Language, theme, size" */
#define CS_PRAYING_SUB       3   /* "Advance, vibration..." */
#define CS_VERSION_LABEL     4   /* "Version" (word only; APP_VERSION appended in C) */
#define CS_LANGUAGE_ROW      5
#define CS_THEME_ROW         6
#define CS_TEXT_SIZE_ROW     7
#define CS_BEADS_ROW         8
#define CS_THEME_DARK        9
#define CS_THEME_LIGHT       10
#define CS_THEME_COLOR       11
#define CS_FONT_SMALL        12
#define CS_FONT_MEDIUM       13
#define CS_FONT_LARGE        14
#define CS_AUTO_ADVANCE_ROW  15
#define CS_VALUE_OFF         16
#define CS_VALUE_ON          17
#define CS_AUTO_NEXT         18
#define CS_AUTO_NEXT_OPEN    19
#define CS_FATIMA_ROW        20
#define CS_VIBRATION_ROW     21
#define CS_VIB_LOW           22
#define CS_VIB_HIGH          23
#define CS_ROSARY_MODE_ROW   24
#define CS_MODE_TRADITIONAL  25
#define CS_MODE_COMPLETE     26
#define CS_DARK_PRAYING_ROW  27
#define CS_COUNT             28

/**
 * Return a localised Settings-menu string by CS_* index (always resident, falls back to
 * the compiled-in English word/phrase). Kept as one indexed accessor rather than 28
 * named wrappers, matching lang_ui()'s pattern.
 */
const char *lang_chrome_settings_str(int idx);

/**
 * Called by main.c when MESSAGE_KEY_ChromeResponse arrives: parses the "\x1f"-delimited
 * string in place (CHROME_COUNT fields) and caches it for the currently selected
 * language. A malformed/short response (wrong field count) is treated as failed — every
 * accessor falls back to the compiled-in English string until a valid response arrives.
 * On success, also persists the raw string to flash (see lang_chrome_load_from_persist())
 * so the next app launch doesn't need a live round-trip to show the right language.
 * No-op on aplite (no Reader, no non-builtin language support there).
 */
void lang_chrome_received(const char *raw);

/**
 * Load a previously-persisted chrome-strings blob for the CURRENT language, if one
 * exists, so the very first menu build already shows translated text instead of a
 * flash of the compiled-in English fallback. Called once from lang_pack_init(), before
 * any window is built. No-ops silently (leaving the cache empty) if nothing is
 * persisted, it's for a different language, or the data is malformed — the live
 * ChromeRequest/Response round trip (app_request_chrome(), called shortly after) still
 * runs regardless, both to cover that gap and to catch any pack updates. No-op on
 * aplite.
 */
void lang_chrome_load_from_persist(void);

/**
 * Drop the cached chrome strings (called by lang_set_current() on every language
 * change — the cache is also self-invalidating via a stored language-code comparison,
 * this just frees the memory promptly). No-op on aplite.
 */
void lang_chrome_cache_invalidate(void);

/** True once a valid ChromeResponse for the *current* language is cached. Used by
 *  main.c to decide whether to retry a ChromeRequest that may have gone unanswered
 *  (e.g. sent before the phone's JS was fully up). Always false on aplite. */
bool lang_chrome_is_loaded(void);

/** Accessors for the CHROME_DAILY_READINGS..CHROME_TODAY fields (no other home in the
 *  pack schema). Always resident (falls back to compiled-in English). */
const char *lang_chrome_daily_readings(void);
const char *lang_chrome_settings(void);
const char *lang_chrome_jump_to(void);
const char *lang_chrome_rosary_complete(void);
const char *lang_chrome_praying(void);
const char *lang_chrome_choose_day(void);
const char *lang_chrome_today(void);

/**
 * Return the localised label for a Daily Readings section (1st Reading, Psalm,
 * 2nd Reading, Gospel Acclamation, Gospel), matching READINGS_SECTION_COUNT's order in
 * src/c/window_menu.c.
 * @param section Protocol section id, 0..4.
 * @return Label string, or "" if section is out of range.
 */
const char *lang_chrome_reading_label(int section);

// ── UI strings ───────────────────────────────────────────────────────────────

/** Returns localised UI string by index.  Always resident (hot). */
const char *lang_ui(int idx);

/* Convenience wrappers: */
static inline const char *lang_ui_rosary(void)            { return lang_ui(LANG_UI_ROSARY); }
static inline const char *lang_ui_introduction(void)      { return lang_ui(LANG_UI_INTRODUCTION); }
static inline const char *lang_ui_conclusion(void)        { return lang_ui(LANG_UI_CONCLUSION); }
static inline const char *lang_ui_pause_reflection(void)  { return lang_ui(LANG_UI_PAUSE_REFLECTION); }
static inline const char *lang_ui_resume(void)            { return lang_ui(LANG_UI_RESUME); }
static inline const char *lang_ui_today_mystery(void)     { return lang_ui(LANG_UI_TODAY_MYSTERY); }
static inline const char *lang_ui_prayer_drawer(void)     { return lang_ui(LANG_UI_PRAYER_DRAWER); }
static inline const char *lang_ui_all_rosary_prayers(void){ return lang_ui(LANG_UI_ALL_ROSARY_PRAYERS); }

/** Returns localised 3-char day abbreviation (0=Sun … 6=Sat).  Hot. */
const char *lang_ui_day(int wday);

// ── Mystery names ────────────────────────────────────────────────────────────

/** Full family name, e.g. "Joyful Mysteries".  Hot. */
const char *lang_mystery_family_name(MysteryType family);

/** Short family name, e.g. "Joyful".  Hot. */
const char *lang_mystery_family_short(MysteryType family);

/** Individual mystery name, e.g. "The Annunciation".  Hot. */
const char *lang_mystery_name(MysteryType family, int index);

/**
 * Mystery scripture introduction.  COLD — uses s_cold_buf.
 * In the download path, returns NULL when not yet cached (fetch needed).
 * In the hardcoded path, always returns a valid string.
 * Call lang_pack_release_cold() when the Reader window closes.
 */
const char *lang_mystery_intro(MysteryType family, int index);

// ── Prayer list ───────────────────────────────────────────────────────────────

/**
 * Total number of prayers available in the current pack, including
 * extra_prayers appended after the fixed sequence prayers.
 */
int lang_prayer_count(void);

/**
 * Return localised prayer title for the given prayer type.  Hot.
 * For extra_prayers (index >= PRAYER_COUNT), uses lang_extra_prayer_title().
 */
const char *lang_prayer_title(PrayerType type);

/**
 * Return localised prayer title for an extra_prayer by 0-based index
 * within extra_prayers (not the overall prayer index).  Hot.
 */
const char *lang_extra_prayer_title(int extra_index);

/**
 * Total number of extra_prayers in the current pack.
 */
int lang_extra_prayer_count(void);

// ── Prayer text ───────────────────────────────────────────────────────────────

/**
 * Return full prayer text for a fixed sequence prayer.
 *
 * HOT prayers (always resident after first receive, never call release):
 *   PRAYER_OUR_FATHER, PRAYER_HAIL_MARY, PRAYER_GLORY_BE, PRAYER_FATIMA
 *
 * COLD prayers (loaded on demand — call lang_pack_release_cold() after use):
 *   all others
 *
 * In the download path, returns NULL when text is not yet cached
 * (caller must send a request via app_request_prayer()).
 * In the hardcoded path, always returns a valid string.
 *
 * PRAYER_ANNOUNCE_MYSTERY is not valid here — use lang_mystery_intro().
 */
const char *lang_prayer_text(PrayerType type);

/**
 * Return full text for an extra_prayer by 0-based index.  COLD.
 * In the download path, returns NULL when not yet cached (fetch needed).
 * In the hardcoded path, always returns "" (no extra prayers).
 */
const char *lang_extra_prayer_text(int extra_index);

/**
 * Release any cold string buffer currently held in RAM.
 * Also resets the pending prayer ID to -1 and clears fetch-in-flight state.
 * Safe to call even if no cold string is loaded.
 * Call when the Reader window closes (from_tracker or from_drawer).
 */
void lang_pack_release_cold(void);

// ── Prayer drawer list ────────────────────────────────────────────────────────

/**
 * Descriptor for one entry in the Prayer Drawer list.
 * The drawer shows all fixed prayers (except PRAYER_ANNOUNCE_MYSTERY)
 * followed by extra_prayers, in alphabetical order.
 */
typedef struct {
  const char *title;       /* localised title, always resident */
  bool        is_extra;    /* true = extra_prayer, false = fixed sequence */
  int         index;       /* PrayerType if !is_extra; extra_index if is_extra */
} PrayerDrawerEntry;

/**
 * Populate entries[] with all drawer entries, sorted by title.
 * entries must point to a caller-allocated array of at least
 * PRAYER_COUNT + lang_extra_prayer_count() elements.
 * Returns the number of entries written.
 */
int lang_build_prayer_drawer(PrayerDrawerEntry *entries, int max_entries);

// ── Language list (for Settings menu) ────────────────────────────────────────

/**
 * Maximum number of languages the watch can know about.
 * The list is delivered by the phone as a pipe-delimited string.
 */
#define LANG_LIST_MAX 8

typedef struct {
  char code[12];   /* e.g. "en-us"            */
  char name[32];   /* e.g. "English (American)" */
} LangListEntry;

/**
 * Parse a pipe-delimited language list string from the phone and store it.
 * Format: "en-us|English (American)|la|Latin|es|Español"
 * Stores into persistent storage (key LANG_LIST_PERSIST_KEY).
 */
#define LANG_LIST_PERSIST_KEY 6
void lang_list_update(const char *pipe_delimited);

/** Number of languages in the stored list. */
int lang_list_count(void);

/** Return the nth entry (0-based).  Returns NULL if out of range. */
const LangListEntry *lang_list_get(int index);

/**
 * Return the index of the currently active language code in the list,
 * or 0 if not found.
 */
int lang_list_find_current(void);

/**
 * Persistent storage key holding the currently selected language code
 * (null-terminated string, e.g. "la").  Absent = "en-us".
 */
#define LANG_CURRENT_PERSIST_KEY 7

/**
 * Return the currently selected language code (e.g. "en-us", "la").
 * Always non-NULL; defaults to "en-us".
 */
const char *lang_current_code(void);

/**
 * Set the current language by code and persist the choice.  Invalidates the
 * downloaded-prayer cache so the next Reader open fetches in the new language.
 * A code of NULL/"" resets to "en-us".  No-op if the code is already current.
 * @return true if the language actually changed.
 */
bool lang_set_current(const char *code);

/**
 * Drop the downloaded-prayer overlay cache (no-op on aplite / download path).
 * Called by lang_set_current(); exposed for the shared implementation.
 */
void lang_dl_cache_invalidate(void);
