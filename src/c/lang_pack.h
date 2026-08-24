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
