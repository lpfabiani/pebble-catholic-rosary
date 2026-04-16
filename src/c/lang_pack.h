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
 * Key 10 = header, keys 11–57 = data (47 × 248 = 11,648 bytes max).
 */
#define LANG_PACK_KEY_HEADER    10
#define LANG_PACK_KEY_DATA_BASE 11
#define LANG_PACK_KEY_DATA_MAX  60   /* inclusive — 50 data keys max */
#define LANG_PACK_CHUNK_SIZE    248  /* bytes per chunk — must match JS CHUNK_SIZE */

/** Binary header written to LANG_PACK_KEY_HEADER (exactly 32 bytes). */
typedef struct __attribute__((packed)) {
  uint8_t  version;           /* pack format version, currently 1          */
  uint8_t  num_strings;       /* total strings in blob (currently 83)      */
  uint16_t total_data_bytes;  /* byte length of the full data blob         */
  uint32_t crc32;             /* CRC32 over the data blob (keys 11…)       */
  char     language_code[10]; /* null-terminated, e.g. "en-us"             */
  uint8_t  _pad[14];          /* reserved, zeroed                          */
} LangPackHeader;             /* = 32 bytes */

/**
 * Write one 248-byte chunk into persistent storage.
 * chunk_index is 0-based (stored at key LANG_PACK_KEY_DATA_BASE + chunk_index).
 * Returns false if the key is out of range.
 */
/** Erase all data keys and the header — call before starting a new transfer. */
void lang_pack_erase_data(void);

bool lang_pack_write_chunk(uint8_t chunk_index, const uint8_t *data, uint16_t len);

/**
 * Write the pack header.  Call after all chunks are written.
 */
void lang_pack_write_header(const LangPackHeader *header);

/**
 * Validate CRC32 of stored data against header.
 * Returns true if valid.  Call before lang_pack_commit().
 */
bool lang_pack_validate_crc(void);

/**
 * Commit a newly received pack: reinitialise hot strings from new data.
 * Call only after lang_pack_validate_crc() returns true.
 */
void lang_pack_commit(void);

// ── UI strings ───────────────────────────────────────────────────────────────

/** Returns localised UI string.  Always resident (hot). */
const char *lang_ui(const char *key);

/* Convenience wrappers for the fixed UI keys: */
static inline const char *lang_ui_rosary(void)            { return lang_ui("rosary"); }
static inline const char *lang_ui_introduction(void)      { return lang_ui("introduction"); }
static inline const char *lang_ui_conclusion(void)        { return lang_ui("conclusion"); }
static inline const char *lang_ui_pause_reflection(void)  { return lang_ui("pause_reflection"); }
static inline const char *lang_ui_resume(void)            { return lang_ui("resume"); }
static inline const char *lang_ui_today_mystery(void)     { return lang_ui("today_mystery"); }
static inline const char *lang_ui_prayer_drawer(void)     { return lang_ui("prayer_drawer"); }
static inline const char *lang_ui_all_rosary_prayers(void){ return lang_ui("all_rosary_prayers"); }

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
 * Mystery scripture introduction.  COLD — call lang_pack_release_cold()
 * when the Reader window closes.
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
 * HOT prayers (always resident, never call release):
 *   PRAYER_OUR_FATHER, PRAYER_HAIL_MARY, PRAYER_GLORY_BE
 *
 * COLD prayers (loaded on demand — call lang_pack_release_cold() after use):
 *   all others
 *
 * PRAYER_ANNOUNCE_MYSTERY is not valid here — use lang_mystery_intro().
 */
const char *lang_prayer_text(PrayerType type);

/**
 * Return full text for an extra_prayer by 0-based index.  COLD.
 */
const char *lang_extra_prayer_text(int extra_index);

/**
 * Release any cold string currently held in RAM.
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
