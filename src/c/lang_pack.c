#include "lang_pack.h"
#include <pebble.h>
#include <string.h>
#include <stdlib.h>

#define USE_HARDCODED_STRINGS  /* comment this out to use phone download */

// ════════════════════════════════════════════════════════════════════════════
//  lang_pack.c  —  Language Pack Abstraction Layer  (Option A: uncompressed)
//
//  Storage layout
//  ──────────────
//  Key 10 : LangPackHeader (32 bytes)
//  Keys 11…57 : raw data blob, LANG_PACK_CHUNK_SIZE bytes per key
//
//  Data blob layout
//  ────────────────
//  [offset_table: num_strings × sizeof(uint16_t)]
//  [string_data : null-terminated strings, sequential]
//
//  String extraction order (must match JS serialiser exactly):
//    0   ui.introduction
//    1   ui.conclusion
//    2   ui.pause_reflection
//    3   ui.resume
//    4   ui.today_mystery
//    5   ui.rosary
//    6   ui.prayer_drawer
//    7   ui.all_rosary_prayers
//    8…14  ui.days[0..6]
//    15  mysteries.joyful.name
//    16  mysteries.joyful.short
//    17  mysteries.joyful.mysteries[0].name
//    18  mysteries.joyful.mysteries[0].intro
//    19  mysteries.joyful.mysteries[1].name
//    20  mysteries.joyful.mysteries[1].intro
//    … (10 strings per family × 4 families = 40)
//    55  prayers.sign_of_cross.title
//    56  prayers.sign_of_cross.text
//    57  prayers.opening_invocation.title
//    58  prayers.opening_invocation.text
//    59  prayers.glory_be.title
//    60  prayers.glory_be.text
//    61  prayers.our_father.title
//    62  prayers.our_father.text
//    63  prayers.hail_mary.title
//    64  prayers.hail_mary.text
//    65  prayers.fatima.title
//    66  prayers.fatima.text
//    67  prayers.hail_holy_queen.title
//    68  prayers.hail_holy_queen.text
//    69  prayers.closing_dialogue.title
//    70  prayers.closing_dialogue.text
//    71  prayers.litany_of_loreto.title
//    72  prayers.litany_of_loreto.text
//    73  prayers.apostles_creed.title
//    74  prayers.apostles_creed.text
//    75+ extra_prayers[0].title/text … up to LANG_PACK_MAX_EXTRA_PRAYERS extra prayers
//
// ════════════════════════════════════════════════════════════════════════════

// ── Shared: blob prayer index enum and prayer-type map (used by both paths) ───

/** Ordering of fixed prayers within the data blob (matches JS serialiser). */
typedef enum {
  BLOB_PRAYER_SIGN_OF_CROSS = 0, /**< Sign of the Cross */
  BLOB_PRAYER_OPENING_INVOCATION, /**< O God, Come to My Aid */
  BLOB_PRAYER_GLORY_BE,           /**< Glory Be */
  BLOB_PRAYER_OUR_FATHER,         /**< Our Father */
  BLOB_PRAYER_HAIL_MARY,          /**< Hail Mary */
  BLOB_PRAYER_FATIMA,             /**< Fatima Prayer */
  BLOB_PRAYER_HAIL_HOLY_QUEEN,    /**< Hail Holy Queen */
  BLOB_PRAYER_CLOSING_DIALOGUE,   /**< Closing Dialogue */
  BLOB_PRAYER_LITANY_OF_LORETO,   /**< Litany of Loreto */
  BLOB_PRAYER_APOSTLES_CREED,     /**< Apostles' Creed */
  BLOB_PRAYER_COUNT               /**< Sentinel — number of fixed blob prayers */
} BlobPrayerIndex;

/** Maps PrayerType → BlobPrayerIndex; -1 means the prayer has no blob entry. */
static const int8_t s_prayer_to_blob[PRAYER_COUNT] = {
  [PRAYER_SIGN_OF_CROSS]      = BLOB_PRAYER_SIGN_OF_CROSS,
  [PRAYER_OPENING_INVOCATION] = BLOB_PRAYER_OPENING_INVOCATION,
  [PRAYER_GLORY_BE]           = BLOB_PRAYER_GLORY_BE,
  [PRAYER_ANNOUNCE_MYSTERY]   = -1,  /**< not stored; use lang_mystery_intro() */
  [PRAYER_OUR_FATHER]         = BLOB_PRAYER_OUR_FATHER,
  [PRAYER_HAIL_MARY]          = BLOB_PRAYER_HAIL_MARY,
  [PRAYER_FATIMA]             = BLOB_PRAYER_FATIMA,
  [PRAYER_HAIL_HOLY_QUEEN]    = BLOB_PRAYER_HAIL_HOLY_QUEEN,
  [PRAYER_CLOSING_DIALOGUE]   = BLOB_PRAYER_CLOSING_DIALOGUE,
  [PRAYER_LITANY_OF_LORETO]   = BLOB_PRAYER_LITANY_OF_LORETO,
  [PRAYER_APOSTLES_CREED]     = BLOB_PRAYER_APOSTLES_CREED,
};

// ════════════════════════════════════════════════════════════════════════════
//  USE_HARDCODED_STRINGS — compile-time fallback (English American)
//
//  Define USE_HARDCODED_STRINGS (e.g. in wscript or at top of file) to embed
//  all prayer texts directly in the binary.  The phone download path is
//  compiled out; no persistent storage is needed.
//
//  Leave undefined to use the phone-download path (AppMessage chunk transfer).
// ════════════════════════════════════════════════════════════════════════════

#ifdef USE_HARDCODED_STRINGS

// ── Hardcoded English American strings ───────────────────────────────────────

/** Localised UI label strings, indexed by LANG_UI_* constants. */
static const char * const s_hc_ui[] = {
  /* 0 introduction      */ "Introduction",
  /* 1 conclusion        */ "Conclusion",
  /* 2 pause_reflection  */ "Pause for reflection",
  /* 3 resume            */ "Resume",
  /* 4 today_mystery     */ "Today's Mystery",
  /* 5 rosary            */ "Rosary",
  /* 6 prayer_drawer     */ "Prayers",
  /* 7 all_rosary_prayers*/ "All Rosary Prayers",
};

/** Localised day name strings, indexed 0 (Sunday) through 6 (Saturday). */
static const char * const s_hc_days[] = {
  "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
};

/**
 * Mystery strings per family: [family][0]=name, [1]=short, [2+i*2]=mystery_name,
 * [3+i*2]=mystery_intro for i in 0..4.
 * On B&W platforms intro texts are stripped to stay within 24 KB flash.
 */
#if defined(PBL_PLATFORM_APLITE)
#define _MI(s) ""   /* mystery intro: empty on B&W */
#else
#define _MI(s) s
#endif
static const char * const s_hc_mysteries[4][12] = {
  /* JOYFUL */
  {
    "Joyful Mysteries", "Joyful",
    "The Annunciation",
    _MI("In the sixth month the angel Gabriel was sent from God to a city of Galilee named Nazareth, to a virgin betrothed to a man whose name was Joseph, of the house of David; and the virgin's name was Mary. And he came to her and said, \"Hail, full of grace, the Lord is with you!\"\n\u2014 Lk 1:26-28"),
    "The Visitation",
    _MI("When Elizabeth heard the greeting of Mary, the babe leaped in her womb; and Elizabeth was filled with the Holy Spirit and she exclaimed, \"Blessed are you among women, and blessed is the fruit of your womb!\"\n\u2014 Lk 1:41-42"),
    "The Nativity",
    _MI("While they were there, the time came for her to be delivered. And she gave birth to her first-born son and wrapped him in swaddling cloths, and laid him in a manger, because there was no place for them in the inn.\n\u2014 Lk 2:6-7"),
    "The Presentation in the Temple",
    _MI("When the time came for their purification according to the law of Moses, they brought him up to Jerusalem to present him to the Lord. And Simeon took him up in his arms and blessed God and said, \"Lord, now let your servant depart in peace, according to your word; for my eyes have seen your salvation.\"\n\u2014 Lk 2:22,28-30"),
    "The Finding of Jesus in the Temple",
    _MI("After three days they found him in the temple, sitting among the teachers, listening to them and asking them questions; and all who heard him were amazed at his understanding and his answers.\n\u2014 Lk 2:46-47"),
  },
  /* SORROWFUL */
  {
    "Sorrowful Mysteries", "Sorrowful",
    "The Agony in the Garden",
    _MI("Father, if you are willing, remove this cup from me; nevertheless not my will, but yours, be done. And there appeared to him an angel from heaven, strengthening him. And being in an agony he prayed more earnestly; and his sweat became like great drops of blood falling down upon the ground.\n\u2014 Lk 22:42-44"),
    "The Scourging at the Pillar",
    _MI("Then Pilate took Jesus and scourged him.\n\u2014 Jn 19:1\n\nHe was wounded for our transgressions, he was bruised for our iniquities; upon him was the chastisement that made us whole, and with his stripes we are healed.\n\u2014 Is 53:5"),
    "The Crowning with Thorns",
    _MI("And they stripped him and put a scarlet robe upon him, and plaiting a crown of thorns they put it on his head, and put a reed in his right hand. And kneeling before him they mocked him, saying, \"Hail, King of the Jews!\"\n\u2014 Mt 27:28-29"),
    "The Carrying of the Cross",
    _MI("And he went out, bearing his own cross, to the place called the place of a skull, which is called in Hebrew Golgotha.\n\u2014 Jn 19:17\n\nIf any man would come after me, let him deny himself and take up his cross daily and follow me.\n\u2014 Lk 9:23"),
    "The Crucifixion",
    _MI("After this, Jesus, knowing that all was now finished, said (to fulfill the Scripture), \"I thirst.\" A jar full of sour wine stood there; so they put a sponge full of the sour wine on hyssop and held it to his mouth. When Jesus had received the wine, he said, \"It is finished\"; and he bowed his head and gave up his spirit.\n\u2014 Jn 19:28-30"),
  },
  /* GLORIOUS */
  {
    "Glorious Mysteries", "Glorious",
    "The Resurrection",
    _MI("And entering the tomb, they saw a young man sitting on the right side, dressed in a white robe; and they were amazed. And he said to them, \"Do not be amazed; you seek Jesus of Nazareth, who was crucified. He has risen, he is not here; see the place where they laid him.\"\n\u2014 Mk 16:5-6"),
    "The Ascension",
    _MI("And when he had said this, as they were looking on, he was lifted up, and a cloud took him out of their sight. And while they were gazing into heaven as he went, behold, two men stood by them in white robes, and said, \"Men of Galilee, why do you stand looking into heaven? This Jesus, who was taken up from you into heaven, will come in the same way as you saw him go into heaven.\"\n\u2014 Acts 1:9-11"),
    "The Descent of the Holy Spirit",
    _MI("When the day of Pentecost had come, they were all together in one place. And suddenly a sound came from heaven like the rush of a mighty wind, and it filled all the house where they were sitting. And there appeared to them tongues as of fire, distributed and resting on each one of them. And they were all filled with the Holy Spirit.\n\u2014 Acts 2:1-4"),
    "The Assumption of Mary",
    _MI("And a great portent appeared in heaven, a woman clothed with the sun, with the moon under her feet, and on her head a crown of twelve stars.\n\u2014 Rev 12:1\n\nFor he has regarded the low estate of his handmaiden. For behold, henceforth all generations will call me blessed.\n\u2014 Lk 1:48"),
    "The Coronation of Mary",
    _MI("And a great portent appeared in heaven, a woman clothed with the sun, with the moon under her feet, and on her head a crown of twelve stars.\n\u2014 Rev 12:1\n\nFor you are the glory of Jerusalem, the great boast of Israel, the great pride of our nation!\n\u2014 Jdt 15:9"),
  },
  /* LUMINOUS */
  {
    "Luminous Mysteries", "Luminous",
    "The Baptism of Jesus",
    _MI("And when Jesus was baptized, he went up immediately from the water, and behold, the heavens were opened and he saw the Spirit of God descending like a dove, and alighting on him; and lo, a voice from heaven, saying, \"This is my beloved Son, with whom I am well pleased.\"\n\u2014 Mt 3:16-17"),
    "The Wedding at Cana",
    _MI("When the wine failed, the mother of Jesus said to him, \"They have no wine.\" And Jesus said to her, \"O woman, what have you to do with me? My hour has not yet come.\" His mother said to the servants, \"Do whatever he tells you.\"\n\u2014 Jn 2:3-5"),
    "The Proclamation of the Kingdom",
    _MI("The time is fulfilled, and the kingdom of God is at hand; repent, and believe in the gospel.\n\u2014 Mk 1:15\n\nBlessed are the poor in spirit, for theirs is the kingdom of heaven.\n\u2014 Mt 5:3"),
    "The Transfiguration",
    _MI("And after six days Jesus took with him Peter and James and John his brother, and led them up a high mountain apart. And he was transfigured before them, and his face shone like the sun, and his garments became white as light. A bright cloud overshadowed them, and a voice from the cloud said, \"This is my beloved Son, with whom I am well pleased; listen to him.\"\n\u2014 Mt 17:1-2,5"),
    "The Institution of the Eucharist",
    _MI("And he took bread, and when he had given thanks he broke it and gave it to them, saying, \"This is my body which is given for you. Do this in remembrance of me.\" And likewise the cup after supper, saying, \"This cup which is poured out for you is the new covenant in my blood.\"\n\u2014 Lk 22:19-20"),
  },
};
#undef _MI

/**
 * Prayer strings per BLOB_PRAYER_* index: [bp][0]=title, [bp][1]=text.
 * Stripped only on aplite, which has no Reader window at all (window_reader.c is
 * compiled out via #if !defined(PBL_PLATFORM_APLITE)) — matches _MI() above.  Diorite
 * *does* have a working Reader, so it needs real text; previously this also matched
 * PBL_PLATFORM_DIORITE, leaving every fixed prayer blank on that platform.
 */
#if defined(PBL_PLATFORM_APLITE)
#define _PT(s) ""   /* prayer text: empty on aplite (no Reader to show it) */
#else
#define _PT(s) s
#endif
static const char * const s_hc_prayers[BLOB_PRAYER_COUNT][2] = {
  { "Sign of the Cross",
    _PT("In the name of the Father, and of the Son, and of the Holy Spirit. Amen.") },
  { "O God, Come to My Aid",
    _PT("O God, come to my aid; O Lord, make haste to help me.\nGlory be to the Father, and to the Son, and to the Holy Spirit, as it was in the beginning, is now, and ever shall be, world without end. Amen.") },
  { "Glory Be",
    _PT("Glory be to the Father, and to the Son, and to the Holy Spirit.\n\nAs it was in the beginning, is now, and ever shall be, world without end. Amen.") },
  { "Our Father",
    _PT("Our Father, who art in heaven, hallowed be thy name; thy kingdom come; thy will be done on earth as it is in heaven.\n\nGive us this day our daily bread; and forgive us our trespasses as we forgive those who trespass against us; and lead us not into temptation, but deliver us from evil. Amen.") },
  { "Hail Mary",
    _PT("Hail, Mary, full of grace, the Lord is with you; blessed are you among women, and blessed is the fruit of your womb, Jesus.\n\nHoly Mary, Mother of God, pray for us sinners now and at the hour of our death. Amen.") },
  { "Fatima Prayer",
    _PT("O my Jesus, forgive us our sins, save us from the fires of hell, and lead all souls to heaven, especially those most in need of Thy mercy.") },
  { "Hail Holy Queen",
    _PT("Hail, holy Queen, mother of mercy, our life, our sweetness, and our hope. To you we cry, poor banished children of Eve; to you we send up our sighs, mourning and weeping in this valley of tears. Turn, then, most gracious advocate, your eyes of mercy toward us; and after this, our exile, show unto us the blessed fruit of your womb, Jesus. O clement, O loving, O sweet Virgin Mary. Pray for us, O holy Mother of God. That we may be made worthy of the promises of Christ.") },
  { "Closing Dialogue",
    _PT("V. Pray for us, O holy Mother of God.\nR. That we may be made worthy of the promises of Christ.\n\nLet us pray: O God, whose Only Begotten Son, by his life, Death, and Resurrection, has purchased for us the rewards of eternal life, grant, we beseech thee, that while meditating on these mysteries of the most holy Rosary of the Blessed Virgin Mary, we may imitate what they contain and obtain what they promise, through the same Christ our Lord. Amen.") },
  { "Litany of Loreto",
    _PT("Lord, have mercy.\nChrist, have mercy.\nLord, have mercy.\n"
    "God the Father of heaven, have mercy on us.\n"
    "God the Son, Redeemer of the world, have mercy on us.\n"
    "God the Holy Spirit, have mercy on us.\n"
    "Holy Trinity, one God, have mercy on us.\n"
    "Holy Mary, pray for us.\nHoly Mother of God, pray for us.\nHoly Virgin of virgins, pray for us.\n"
    "Mother of Christ, pray for us.\nMother of divine grace, pray for us.\nMother most pure, pray for us.\n"
    "Mother most chaste, pray for us.\nMother inviolate, pray for us.\nMother undefiled, pray for us.\n"
    "Mother most amiable, pray for us.\nMother most admirable, pray for us.\n"
    "Mother of good counsel, pray for us.\nMother of our Creator, pray for us.\nMother of our Savior, pray for us.\n"
    "Virgin most prudent, pray for us.\nVirgin most venerable, pray for us.\nVirgin most renowned, pray for us.\n"
    "Virgin most powerful, pray for us.\nVirgin most merciful, pray for us.\nVirgin most faithful, pray for us.\n"
    "Mirror of justice, pray for us.\nSeat of wisdom, pray for us.\nCause of our joy, pray for us.\n"
    "Spiritual vessel, pray for us.\nVessel of honor, pray for us.\nSingular vessel of devotion, pray for us.\n"
    "Mystical rose, pray for us.\nTower of David, pray for us.\nTower of ivory, pray for us.\n"
    "House of gold, pray for us.\nArk of the covenant, pray for us.\nGate of heaven, pray for us.\n"
    "Morning star, pray for us.\nHealth of the sick, pray for us.\nRefuge of sinners, pray for us.\n"
    "Comforter of the afflicted, pray for us.\nHelp of Christians, pray for us.\n"
    "Queen of angels, pray for us.\nQueen of patriarchs, pray for us.\nQueen of prophets, pray for us.\n"
    "Queen of apostles, pray for us.\nQueen of martyrs, pray for us.\nQueen of confessors, pray for us.\n"
    "Queen of virgins, pray for us.\nQueen of all saints, pray for us.\n"
    "Queen conceived without original sin, pray for us.\nQueen assumed into heaven, pray for us.\n"
    "Queen of the most holy Rosary, pray for us.\nQueen of peace, pray for us.\n"
    "Lamb of God, who takest away the sins of the world, spare us, O Lord.\n"
    "Lamb of God, who takest away the sins of the world, graciously hear us, O Lord.\n"
    "Lamb of God, who takest away the sins of the world, have mercy on us.\n"
    "V. Pray for us, O holy Mother of God.\n"
    "R. That we may be made worthy of the promises of Christ.\n"
    "Grant, O Lord God, we beseech Thee, that we Thy servants may rejoice in continual health of mind and body; and, through the glorious intercession of Blessed Mary ever Virgin, may be freed from present sorrow, and enjoy eternal gladness. Through Christ our Lord. Amen.") },
  { "Apostles' Creed",
    _PT("I believe in God, the Father almighty, Creator of heaven and earth, and in Jesus Christ, His only Son, our Lord, who was conceived by the Holy Spirit, born of the Virgin Mary, suffered under Pontius Pilate, was crucified, died and was buried; He descended into hell; on the third day He rose again from the dead; He ascended into heaven, and is seated at the right hand of God the Father almighty; from there He will come to judge the living and the dead. I believe in the Holy Spirit, the holy catholic Church, the communion of saints, the forgiveness of sins, the resurrection of the body, and life everlasting. Amen.") },
};
#undef _PT

// ── Hardcoded API implementations ─────────────────────────────────────────────

/** @brief Returns true; the hardcoded pack is always available. @return true */
bool lang_pack_is_available(void)       { return true; }
/**
 * @brief Initialise the language system; loads the lang list from persist if present.
 * @details Reads the pipe-delimited language list from LANG_LIST_PERSIST_KEY so the
 *          settings menu can show available languages before the phone reconnects.
 *          In the hardcoded path no blob loading is needed; strings are compile-time.
 * @return void
 */
void lang_pack_init(void) {
  /* Still load the lang list from persist so the settings menu can show
     available languages sent by the phone. */
  if (persist_exists(LANG_LIST_PERSIST_KEY)) {
    char buf[256];
    int32_t n = persist_read_string(LANG_LIST_PERSIST_KEY, buf, sizeof(buf));
    if (n > 0) lang_list_update(buf);
  }
  // Restore any persisted chrome (menu/tracker) strings for the current language before
  // the first window is built — see lang_chrome_load_from_persist()'s doc comment.
  lang_chrome_load_from_persist();
}
void lang_pack_deinit(void)             { }
void lang_pack_release_cold(void)       { }

/** @brief No-op in hardcoded path; always returns false (no blob needed). @return false */
bool lang_meta_received(const uint8_t *d, uint16_t l) { (void)d;(void)l; return false; }
/** @brief Prayer ID encoding — same formula works in both paths. */
int32_t lang_prayer_id_fixed(PrayerType type)                          { return (int32_t)type; }
/** @brief Prayer ID encoding for mystery intro. */
int32_t lang_prayer_id_mystery(MysteryType family, int mystery_index)  { return (int32_t)(100 + (int)family * 10 + mystery_index); }
/** @brief Prayer ID encoding for extra prayer. */
int32_t lang_prayer_id_extra(int extra_index)                          { return (int32_t)(200 + extra_index); }
/** @brief Prayer ID encoding for daily readings. */
int32_t lang_prayer_id_readings(void)                                  { return 300; }

// ── Downloaded-prayer overlay cache (hardcoded path, non-aplite) ─────────────
// The hardcoded strings are English (American) only.  When the user selects a
// different language (lang_current_code() != "en-us"), prayer TEXTS and TITLES are
// fetched on demand from the phone's JSON language packs via PrayerRequest/
// PrayerResponse and held here — one prayer at a time, which is exactly the Reader's
// access pattern (menus, mystery names, and other UI strings stay English; the Reader
// already has loading/retry/error UI for the fetch wait).  Aplite has no Reader
// window, so it keeps the no-op stubs and never fetches.
#if !defined(PBL_PLATFORM_APLITE)

#define DL_TEXT_MAX 2048

/** Prayer ID currently being fetched, or -1. */
static int32_t s_dl_pending_id = -1;
/** Prayer ID held in the overlay cache, or -1. */
static int32_t s_dl_id = -1;
/** Language code the cached prayer was fetched in. */
static char    s_dl_lang[12] = "";
/** Localised title of the cached prayer ("" = use built-in title). */
static char    s_dl_title[64] = "";
/** Heap-allocated localised text of the cached prayer. */
static char   *s_dl_text = NULL;

/** @brief Drop the overlay cache (called on language change). */
void lang_dl_cache_invalidate(void) {
  s_dl_id = -1;
  s_dl_pending_id = -1;
  s_dl_title[0] = '\0';
  free(s_dl_text);
  s_dl_text = NULL;
}

/** @brief True when the current language is served by the compiled-in strings. */
static bool prv_lang_is_builtin(void) {
  return strcmp(lang_current_code(), "en-us") == 0;
}

/** @brief Cached localised text for id, or NULL (NULL tells the Reader to fetch). */
static const char *prv_dl_text_for(int32_t id) {
  if (s_dl_id == id && s_dl_text && strcmp(s_dl_lang, lang_current_code()) == 0) {
    return s_dl_text;
  }
  return NULL;
}

/** @brief Cached localised title for id, or NULL to use the built-in title. */
static const char *prv_dl_title_for(int32_t id) {
  if (s_dl_id == id && s_dl_title[0] && strcmp(s_dl_lang, lang_current_code()) == 0) {
    return s_dl_title;
  }
  return NULL;
}

/**
 * @brief Store a received prayer title+text in the overlay cache.
 * @details Replaces whatever was cached before (single-slot cache).  Text is capped at
 *          DL_TEXT_MAX.  Clears the pending marker.
 */
void lang_prayer_cache_received(int32_t id, const char *title, const char *text) {
  if (!text || !text[0]) { s_dl_pending_id = -1; return; }

  free(s_dl_text);
  size_t needed = strlen(text) + 1;
  if (needed > DL_TEXT_MAX) needed = DL_TEXT_MAX;
  s_dl_text = (char *)malloc(needed);
  if (!s_dl_text) { s_dl_id = -1; s_dl_pending_id = -1; return; }
  memcpy(s_dl_text, text, needed - 1);
  s_dl_text[needed - 1] = '\0';

  snprintf(s_dl_title, sizeof(s_dl_title), "%s", title ? title : "");
  snprintf(s_dl_lang, sizeof(s_dl_lang), "%s", lang_current_code());
  s_dl_id = id;
  s_dl_pending_id = -1;
}

/** @brief Mark the pending fetch as failed. */
void lang_prayer_cache_failed(int32_t id) {
  if (s_dl_pending_id == id) s_dl_pending_id = -1;
}

/** @brief Record that a fetch for id is in flight. */
void lang_prayer_set_pending(int32_t id) {
  s_dl_pending_id = id;
}

/** @brief True while a prayer fetch is in flight. @return bool */
bool lang_prayer_fetch_in_flight(void) {
  return s_dl_pending_id >= 0;
}

// ── Chrome strings overlay cache (v1.3.0+) ────────────────────────────────────
// Unlike the single-slot prayer overlay above (one item, fetched on open, matching the
// Reader's "open one thing and wait" flow), menus need MANY strings simultaneously and
// instantly — there's no natural "loading" state for a SimpleMenuLayer row. So this is a
// batch: one ChromeRequest per non-builtin language (see main.c's app_request_chrome(),
// called at startup and on every language change), one ChromeResponse carrying all
// CHROME_COUNT fields at once, held here until the language changes again.

#define CHROME_BUF_SIZE 1536

// ── Chrome strings persistence ────────────────────────────────────────────────
// Without this, every app launch starts with s_chrome_loaded=false and shows the
// compiled-in English fallback until the live ChromeRequest/Response round trip
// completes a moment later — a visible flash from English to the selected language on
// every single launch, not just the first. Persisting the last-good response (keyed by
// language, so switching to a language never fetched before still correctly shows
// nothing persisted) lets lang_pack_init() restore it synchronously before the first
// window is even built, eliminating the flash for every language that's been used
// before. persist_write_data() has a 256-byte-per-key ceiling (PERSIST_DATA_MAX_LENGTH),
// far below CHROME_BUF_SIZE, hence the chunking below — same constraint the dormant
// full-pack-download path (LANG_PACK_KEY_DATA_BASE) works around the same way.
#define CHROME_PERSIST_KEY_META      65
#define CHROME_PERSIST_KEY_DATA_BASE 66
#define CHROME_PERSIST_CHUNK_SIZE    200
#define CHROME_PERSIST_MAX_CHUNKS    8   /* 66..73; 200*8=1600B > CHROME_BUF_SIZE, headroom
                                             for longer chrome text in future languages */

typedef struct __attribute__((packed)) {
  char     lang[12];
  uint16_t len;
} ChromePersistMeta;

/** Raw response with '\x1f' delimiters replaced by '\0' in place. */
static char        s_chrome_buf[CHROME_BUF_SIZE];
/** Pointers into s_chrome_buf, one per CHROME_* index; NULL until successfully loaded. */
static const char *s_chrome_fields[CHROME_COUNT];
/** True once a well-formed (all CHROME_COUNT fields present) response has been parsed. */
static bool         s_chrome_loaded = false;
/** Language code the cached chrome strings were fetched in. */
static char         s_chrome_lang[12] = "";

/** @brief Cached chrome field idx, or NULL if not loaded / stale / out of range. */
static const char *prv_chrome(int idx) {
  if (!s_chrome_loaded) return NULL;
  if (idx < 0 || idx >= CHROME_COUNT) return NULL;
  if (strcmp(s_chrome_lang, lang_current_code()) != 0) return NULL;
  return s_chrome_fields[idx];
}

void lang_chrome_cache_invalidate(void) {
  s_chrome_loaded  = false;
  s_chrome_lang[0] = '\0';
}

/** @brief True once a valid ChromeResponse for the *current* language is cached. */
bool lang_chrome_is_loaded(void) {
  return s_chrome_loaded && strcmp(s_chrome_lang, lang_current_code()) == 0;
}

/**
 * @brief Split s_chrome_buf[0..len-1] (already containing raw '\x1f'-delimited text,
 *        null-terminated at len) into s_chrome_fields in place.
 * @details All-or-nothing: if the data doesn't split into exactly CHROME_COUNT fields
 *          (protocol mismatch, or corrupt/truncated persisted data), the cache is left
 *          invalidated and every accessor keeps falling back to the compiled-in English
 *          string rather than serving a truncated mix. Shared by lang_chrome_received()
 *          (buffer populated from a fresh AppMessage) and lang_chrome_load_from_persist()
 *          (buffer populated by reading persisted chunks directly into it).
 * @param len Length of the raw data now sitting in s_chrome_buf (excluding the
 *            terminating null at s_chrome_buf[len]).
 * @return true if parsed successfully and the cache is now valid.
 */
static bool prv_parse_chrome_buf(size_t len) {
  int n = 0;
  s_chrome_fields[n++] = s_chrome_buf;
  for (size_t i = 0; i < len && n < CHROME_COUNT; i++) {
    if (s_chrome_buf[i] == '\x1f') {
      s_chrome_buf[i] = '\0';
      s_chrome_fields[n++] = &s_chrome_buf[i + 1];
    }
  }
  if (n != CHROME_COUNT) return false;

  snprintf(s_chrome_lang, sizeof(s_chrome_lang), "%s", lang_current_code());
  s_chrome_loaded = true;
  return true;
}

/**
 * @brief Persist a validated raw ChromeResponse string to flash for next launch.
 * @param raw Original delimited string (untouched by prv_parse_chrome_buf(), which only
 *            mutates s_chrome_buf — a separate copy — so this is still intact here).
 * @param len Length of raw.
 * @return void
 */
static void prv_persist_chrome(const char *raw, size_t len) {
  if (len >= (size_t)(CHROME_PERSIST_CHUNK_SIZE * CHROME_PERSIST_MAX_CHUNKS)) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "prv_persist_chrome: %u bytes exceeds persist budget",
            (unsigned)len);
    return;
  }

  ChromePersistMeta meta;
  memset(&meta, 0, sizeof(meta));
  snprintf(meta.lang, sizeof(meta.lang), "%s", lang_current_code());
  meta.len = (uint16_t)len;
  persist_write_data(CHROME_PERSIST_KEY_META, &meta, sizeof(meta));

  size_t offset = 0;
  int chunk = 0;
  while (offset < len && chunk < CHROME_PERSIST_MAX_CHUNKS) {
    size_t n = len - offset;
    if (n > CHROME_PERSIST_CHUNK_SIZE) n = CHROME_PERSIST_CHUNK_SIZE;
    persist_write_data(CHROME_PERSIST_KEY_DATA_BASE + chunk, raw + offset, n);
    offset += n;
    chunk++;
  }
}

void lang_chrome_load_from_persist(void) {
  if (strcmp(lang_current_code(), "en-us") == 0) return;
  if (!persist_exists(CHROME_PERSIST_KEY_META)) return;

  ChromePersistMeta meta;
  memset(&meta, 0, sizeof(meta));
  if (persist_read_data(CHROME_PERSIST_KEY_META, &meta, sizeof(meta)) != (int)sizeof(meta)) {
    return;
  }
  if (strncmp(meta.lang, lang_current_code(), sizeof(meta.lang)) != 0) return;  // different language persisted
  if (meta.len == 0 || meta.len >= sizeof(s_chrome_buf)) return;

  size_t offset = 0;
  int chunk = 0;
  while (offset < meta.len && chunk < CHROME_PERSIST_MAX_CHUNKS) {
    size_t want = meta.len - offset;
    if (want > CHROME_PERSIST_CHUNK_SIZE) want = CHROME_PERSIST_CHUNK_SIZE;
    int32_t got = persist_read_data(CHROME_PERSIST_KEY_DATA_BASE + chunk,
                                     s_chrome_buf + offset, want);
    if (got != (int32_t)want) return;  // corrupt/short chunk — bail, leave cache empty
    offset += want;
    chunk++;
  }
  if (offset != meta.len) return;

  s_chrome_buf[meta.len] = '\0';
  if (prv_parse_chrome_buf(meta.len)) {
    APP_LOG(APP_LOG_LEVEL_INFO, "Restored persisted chrome strings for '%s'", meta.lang);
  }
}

/**
 * @brief Parse a "\x1f"-delimited ChromeResponse and, on success, persist it.
 * @param raw The ChromeResponse cstring.
 * @return void
 */
void lang_chrome_received(const char *raw) {
  if (!raw) return;
  size_t len = strlen(raw);
  if (len >= sizeof(s_chrome_buf)) len = sizeof(s_chrome_buf) - 1;
  memcpy(s_chrome_buf, raw, len);
  s_chrome_buf[len] = '\0';

  if (!prv_parse_chrome_buf(len)) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_chrome_received: expected %d fields", CHROME_COUNT);
    lang_chrome_cache_invalidate();
    return;
  }

  prv_persist_chrome(raw, len);
}

/** English fallback for the chrome-only fields (CHROME_DAILY_READINGS..+ reading labels)
 *  that have no other compiled-in table to fall back to. Order matches
 *  CHROME_DAILY_READINGS.. through CHROME_READING_LABEL_BASE+4 exactly. */
static const char *const s_hc_chrome_extra[12] = {
  "Daily Readings", "Settings", "Jump to", "Rosary complete\n\nGlory be to God",
  "Praying", "Choose Day", "Today",
  "1st Reading", "Psalm", "2nd Reading", "Gospel Accl.", "Gospel",
};

const char *lang_chrome_daily_readings(void) {
  const char *c = prv_chrome(CHROME_DAILY_READINGS);
  return c ? c : s_hc_chrome_extra[0];
}
const char *lang_chrome_settings(void) {
  const char *c = prv_chrome(CHROME_SETTINGS);
  return c ? c : s_hc_chrome_extra[1];
}
const char *lang_chrome_jump_to(void) {
  const char *c = prv_chrome(CHROME_JUMP_TO);
  return c ? c : s_hc_chrome_extra[2];
}
const char *lang_chrome_rosary_complete(void) {
  const char *c = prv_chrome(CHROME_ROSARY_COMPLETE);
  return c ? c : s_hc_chrome_extra[3];
}
const char *lang_chrome_praying(void) {
  const char *c = prv_chrome(CHROME_PRAYING);
  return c ? c : s_hc_chrome_extra[4];
}
const char *lang_chrome_choose_day(void) {
  const char *c = prv_chrome(CHROME_CHOOSE_DAY);
  return c ? c : s_hc_chrome_extra[5];
}
const char *lang_chrome_today(void) {
  const char *c = prv_chrome(CHROME_TODAY);
  return c ? c : s_hc_chrome_extra[6];
}
const char *lang_chrome_reading_label(int section) {
  if (section < 0 || section >= 5) return "";
  const char *c = prv_chrome(CHROME_READING_LABEL_BASE + section);
  return c ? c : s_hc_chrome_extra[7 + section];
}

/** English fallback for the Settings-menu strings (CS_* indices), added once real
 *  testing showed the Settings menu was the one surface still left untranslated after
 *  the rest of chrome shipped. Order matches CS_* exactly. */
static const char *const s_hc_settings_extra[CS_COUNT] = {
  "Appearance", "About", "Language, theme, size", "Advance, vibration...", "Version",
  "Language", "Theme", "Text Size", "Beads",
  "Dark", "Light", "Color",
  "Small", "Medium", "Large",
  "Auto-advance", "Off", "On", "Next", "Next+Open",
  "Fatima Prayer", "Vibration", "Low", "High",
  "Rosary Mode", "Traditional", "Complete", "Dark Praying",
};

const char *lang_chrome_settings_str(int idx) {
  if (idx < 0 || idx >= CS_COUNT) return "";
  const char *c = prv_chrome(CHROME_SETTINGS_STR_BASE + idx);
  return c ? c : s_hc_settings_extra[idx];
}

#else  /* aplite: no Reader, no fetching */

void lang_dl_cache_invalidate(void)                                       { }
void lang_prayer_cache_received(int32_t id, const char *ti, const char *t){ (void)id;(void)ti;(void)t; }
void lang_prayer_cache_failed(int32_t id)                                 { (void)id; }
void lang_prayer_set_pending(int32_t id)                                  { (void)id; }
bool lang_prayer_fetch_in_flight(void)                                    { return false; }

void lang_chrome_cache_invalidate(void)          { }
bool lang_chrome_is_loaded(void)                 { return false; }
void lang_chrome_received(const char *raw)       { (void)raw; }
void lang_chrome_load_from_persist(void)         { }
const char *lang_chrome_daily_readings(void)     { return "Daily Readings"; }
const char *lang_chrome_settings(void)           { return "Settings"; }
const char *lang_chrome_jump_to(void)            { return "Jump to"; }
const char *lang_chrome_rosary_complete(void)    { return "Rosary complete\n\nGlory be to God"; }
const char *lang_chrome_praying(void)            { return "Praying"; }
const char *lang_chrome_choose_day(void)         { return "Choose Day"; }
const char *lang_chrome_today(void)              { return "Today"; }
const char *lang_chrome_reading_label(int section) {
  static const char *const labels[5] =
    { "1st Reading", "Psalm", "2nd Reading", "Gospel Accl.", "Gospel" };
  return (section >= 0 && section < 5) ? labels[section] : "";
}
const char *lang_chrome_settings_str(int idx) {
  static const char *const labels[CS_COUNT] = {
    "Appearance", "About", "Language, theme, size", "Advance, vibration...", "Version",
    "Language", "Theme", "Text Size", "Beads",
    "Dark", "Light", "Color",
    "Small", "Medium", "Large",
    "Auto-advance", "Off", "On", "Next", "Next+Open",
    "Fatima Prayer", "Vibration", "Low", "High",
    "Rosary Mode", "Traditional", "Complete", "Dark Praying",
  };
  return (idx >= 0 && idx < CS_COUNT) ? labels[idx] : "";
}

#endif /* !PBL_PLATFORM_APLITE */

/**
 * @brief Return a localised UI string by integer index (hardcoded path).
 * @details Non-builtin language: indices 0-7 map 1:1 onto the chrome cache (same order
 *          as LANG_UI_*), serving the batch-fetched string once loaded. Falls back to
 *          the compile-time s_hc_ui[] array otherwise (including on aplite, and before
 *          the first chrome fetch completes on any platform).
 * @param idx LANG_UI_* index constant (0–7).
 * @return Pointer to the string, or "" if out of range.
 */
const char *lang_ui(int idx) {
  if (idx < 0 || idx >= (int)(sizeof(s_hc_ui) / sizeof(s_hc_ui[0]))) return "";
#if !defined(PBL_PLATFORM_APLITE)
  const char *c = prv_chrome(idx);
  if (c) return c;
#endif
  return s_hc_ui[idx];
}
/**
 * @brief Return the localised day name for a given weekday (hardcoded path).
 * @details Non-builtin language: served from the chrome cache (indices 8-14) once
 *          loaded; falls back to the compile-time s_hc_days[] array otherwise.
 * @param wday Weekday index 0–6 (0 = Sunday).
 * @return Pointer to the day name string, or "" if out of range.
 */
const char *lang_ui_day(int wday) {
  if (wday < 0 || wday > 6) return "";
#if !defined(PBL_PLATFORM_APLITE)
  const char *c = prv_chrome(8 + wday);
  if (c) return c;
#endif
  return s_hc_days[wday];
}

/**
 * @brief Return the full family name for a mystery (hardcoded path).
 * @details Non-builtin language: served from the chrome cache (indices 15-18, MysteryType
 *          order) once loaded — there is no per-family PrayerRequest id in the protocol,
 *          so before this batch mechanism existed there was nothing for the single-slot
 *          overlay to have captured. Falls back to the compiled-in English name otherwise.
 * @param f MysteryType (0–3). @return Family name string, or "" if f >= 4.
 */
const char *lang_mystery_family_name(MysteryType f) {
  if (f >= 4) return "";
#if !defined(PBL_PLATFORM_APLITE)
  const char *c = prv_chrome(15 + (int)f);
  if (c) return c;
#endif
  return s_hc_mysteries[f][0];
}
/** @brief Return the short family name for a mystery (hardcoded path).
 * @details Same chrome-cache mechanism as lang_mystery_family_name() (indices 19-22).
 * @param f MysteryType (0–3). @return Short name string, or "" if f >= 4. */
const char *lang_mystery_family_short(MysteryType f) {
  if (f >= 4) return "";
#if !defined(PBL_PLATFORM_APLITE)
  const char *c = prv_chrome(19 + (int)f);
  if (c) return c;
#endif
  return s_hc_mysteries[f][1];
}
/**
 * @brief Return the individual mystery name (hardcoded path).
 * @details Non-builtin language: the mystery's name arrives as the *title* half of the
 *          PrayerResponse for its intro (id = lang_prayer_id_mystery(f, m); the phone
 *          sends the mystery's localized name as PrayerTitle, its scripture intro as
 *          PrayerResponse — see handlePrayerRequest() in src/pkjs/index.js), so it's
 *          already captured by the same overlay slot lang_mystery_intro() reads, once
 *          that specific mystery's intro has been fetched (e.g. by opening its Announce
 *          Mystery prayer in the Reader). Falls back to the compiled-in English name
 *          otherwise, same pattern as lang_prayer_title().
 * @param f MysteryType (0–3). @param m Mystery index 0–4.
 * @return Mystery name string, or "" if f>=4 or m out of range.
 */
const char *lang_mystery_name(MysteryType f, int m) {
  if (f >= 4 || m < 0 || m >= 5) return "";
#if !defined(PBL_PLATFORM_APLITE)
  if (!prv_lang_is_builtin()) {
    const char *t = prv_dl_title_for(lang_prayer_id_mystery(f, m));
    if (t) return t;
  }
#endif
  return s_hc_mysteries[f][2+m*2];
}
/** @brief Return the mystery scripture intro text (hardcoded path).
 *  @details Indexes s_hc_mysteries[f][2+m*2+1]; on aplite always returns "" (_MI macro).
 *  @param f MysteryType (0–3). @param m Mystery index 0–4. @return Intro text string. */
const char *lang_mystery_intro(MysteryType f, int m) {
  if (f >= 4 || m < 0 || m >= 5) return "";
#if !defined(PBL_PLATFORM_APLITE)
  // Non-builtin language: serve the downloaded intro, or NULL so the Reader fetches it.
  if (!prv_lang_is_builtin()) return prv_dl_text_for(lang_prayer_id_mystery(f, m));
#endif
  return s_hc_mysteries[f][2+m*2+1];
}

/**
 * @brief Return the localised title for a prayer (hardcoded path).
 * @details Maps PrayerType → BlobPrayerIndex via s_prayer_to_blob[], then returns
 *          s_hc_prayers[bi][0].  PRAYER_ANNOUNCE_MYSTERY returns "Mystery".
 *          Non-builtin language: checked in order — (1) the chrome cache, which carries
 *          all 10 fixed-prayer titles at once (indices CHROME_PRAYER_TITLE_BASE.., in
 *          PrayerType order with ANNOUNCE_MYSTERY skipped), giving an instantly-complete
 *          Prayer Drawer/Tracker without needing each prayer opened first; (2) the
 *          single-slot overlay (whichever prayer was most recently opened in the
 *          Reader), covering the window before a chrome fetch completes; (3) the
 *          compiled-in English title.
 * @param p PrayerType to look up.
 * @return Prayer title string, or "" if the prayer type has no blob entry.
 */
const char *lang_prayer_title(PrayerType p) {
  if (p == PRAYER_ANNOUNCE_MYSTERY) return "Mystery";
#if !defined(PBL_PLATFORM_APLITE)
  if (!prv_lang_is_builtin()) {
    int off = (p < PRAYER_ANNOUNCE_MYSTERY) ? (int)p : (int)p - 1;
    const char *c = prv_chrome(CHROME_PRAYER_TITLE_BASE + off);
    if (c) return c;
    const char *t = prv_dl_title_for(lang_prayer_id_fixed(p));
    if (t) return t;
  }
#endif
  const int8_t bi = s_prayer_to_blob[p];
  return (bi >= 0) ? s_hc_prayers[bi][0] : "";
}
/**
 * @brief Return the full text for a prayer (hardcoded path).
 * @details Maps PrayerType → BlobPrayerIndex via s_prayer_to_blob[], then returns
 *          s_hc_prayers[bi][1].  On aplite text is empty (_PT macro) since aplite has no
 *          Reader window to show it.  PRAYER_ANNOUNCE_MYSTERY always returns "".
 * @param p PrayerType to look up.
 * @return Prayer text string (may be "" on aplite), or "" if not found.
 */
const char *lang_prayer_text(PrayerType p) {
  if (p == PRAYER_ANNOUNCE_MYSTERY) return "";
#if !defined(PBL_PLATFORM_APLITE)
  // Non-builtin language: serve the downloaded text, or NULL so the Reader fetches it.
  if (!prv_lang_is_builtin()) return prv_dl_text_for(lang_prayer_id_fixed(p));
#endif
  const int8_t bi = s_prayer_to_blob[p];
  return (bi >= 0) ? s_hc_prayers[bi][1] : "";
}

/** @brief Return PRAYER_COUNT - 1; hardcoded path has no extra prayers. @return PRAYER_COUNT - 1 */
int  lang_prayer_count(void)                   { return PRAYER_COUNT - 1; }
/** @brief Return 0; hardcoded path has no extra prayers. @return 0 */
int  lang_extra_prayer_count(void)             { return 0; }
/** @brief Return ""; hardcoded path has no extra prayers. @param i Unused. @return "" */
const char *lang_extra_prayer_title(int i)     { (void)i; return ""; }
/** @brief Return ""; hardcoded path has no extra prayers. @param i Unused. @return "" */
const char *lang_extra_prayer_text(int i)      { (void)i; return ""; }

/**
 * @brief Populate a prayer drawer entries array for the hardcoded path.
 * @details Iterates BLOB_PRAYER_COUNT slots in blob order, reverse-maps each to a
 *          PrayerType, and skips PRAYER_ANNOUNCE_MYSTERY.  Does not sort (presentation
 *          order matches blob order).  No extra prayers exist in the hardcoded path.
 *          Titles go through lang_prayer_title() rather than reading s_hc_prayers[][0]
 *          directly, so a non-builtin language shows a cached localized title when one
 *          happens to be available (same single-slot-overlay limitation as everywhere
 *          else — only whichever prayer was most recently opened in the Reader) instead
 *          of unconditionally showing English regardless of the selected language.
 * @param out         Caller-allocated output array of PrayerDrawerEntry.
 * @param max_entries Maximum number of entries to write.
 * @return Number of entries written.
 */
int lang_build_prayer_drawer(PrayerDrawerEntry *out, int max_entries) {
  int n = 0;
  for (int bi = 0; bi < BLOB_PRAYER_COUNT && n < max_entries; bi++) {
    /* Find the PrayerType for this blob index */
    PrayerType pt = PRAYER_COUNT; /* invalid sentinel */
    for (int p = 0; p < PRAYER_COUNT; p++) {
      if (s_prayer_to_blob[p] == (int8_t)bi) { pt = (PrayerType)p; break; }
    }
    if (pt == PRAYER_COUNT || pt == PRAYER_ANNOUNCE_MYSTERY) continue;
    out[n].title    = lang_prayer_title(pt);
    out[n].is_extra = false;
    out[n].index    = (int)pt;
    n++;
  }
  return n;
}

/** Cached language list received from the phone (hardcoded path). */
static LangListEntry s_hc_lang_list[LANG_LIST_MAX];
/** Number of valid entries in s_hc_lang_list. */
static int           s_hc_lang_list_count = 0;

/**
 * @brief Parse a pipe-delimited language list and persist it (hardcoded path).
 * @details Parses pairs of "code|name" tokens from the string into s_hc_lang_list[],
 *          up to LANG_LIST_MAX entries, then persists the raw string to LANG_LIST_PERSIST_KEY
 *          so the list survives app restarts.
 * @param pipe_delimited Pipe-delimited list: "en-us|English (American)|la|Latin|…"
 * @return void
 */
void lang_list_update(const char *pipe_delimited) {
  s_hc_lang_list_count = 0;
  if (!pipe_delimited || !pipe_delimited[0]) return;
  char buf[256];
  strncpy(buf, pipe_delimited, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  char *p = buf;
  while (*p && s_hc_lang_list_count < LANG_LIST_MAX) {
    char *sep = strchr(p, '|');
    if (!sep) break;
    *sep = '\0';
    strncpy(s_hc_lang_list[s_hc_lang_list_count].code, p, sizeof(s_hc_lang_list[0].code) - 1);
    p = sep + 1;
    sep = strchr(p, '|');
    if (sep) *sep = '\0';
    strncpy(s_hc_lang_list[s_hc_lang_list_count].name, p, sizeof(s_hc_lang_list[0].name) - 1);
    p = sep ? sep + 1 : p + strlen(p);
    s_hc_lang_list_count++;
  }
  persist_write_string(LANG_LIST_PERSIST_KEY, pipe_delimited);
}
/**
 * @brief Return the number of known languages (hardcoded path).
 * @details Falls back to the 7 bundled languages when the phone has never sent a list
 *          (matches the fallback table in lang_list_get()).
 * @return Count of languages, minimum 7.
 */
int lang_list_count(void) {
  return s_hc_lang_list_count > 0 ? s_hc_lang_list_count : 7;
}
/**
 * @brief Return the nth language list entry (hardcoded path).
 * @param i Zero-based index.
 * @return Pointer to LangListEntry, or a static fallback entry.
 */
const LangListEntry *lang_list_get(int i) {
  if (s_hc_lang_list_count > 0) {
    return (i >= 0 && i < s_hc_lang_list_count) ? &s_hc_lang_list[i] : NULL;
  }
  // Fallback list matching the packs bundled with the phone app, so the Language menu
  // works even before the phone has ever sent a LangList message. Names are in each
  // language's own script/spelling (not English) for easier recognition — must stay in
  // sync with src/pkjs/langs/lang_manifest.json's order and names by hand, since this
  // path never talks to the phone.
  static const LangListEntry fallback[] = {
    { "en-us",   "English (American)"    },
    { "en-trad", "English (Traditional)" },
    { "la",      "Latin"                },
    { "es",      "Español"               },
    { "fr",      "Français"              },
    { "it",      "Italiano"              },
    { "de",      "Deutsch"               },
  };
  return (i >= 0 && i < (int)(sizeof(fallback) / sizeof(fallback[0]))) ? &fallback[i] : NULL;
}
/**
 * @brief Return the list index of the currently selected language.
 * @details Matches lang_current_code() against the list entries; 0 if not found.
 * @return Index into the language list.
 */
int lang_list_find_current(void) {
  const char *code = lang_current_code();
  for (int i = 0; i < lang_list_count(); i++) {
    const LangListEntry *e = lang_list_get(i);
    if (e && strcmp(e->code, code) == 0) return i;
  }
  return 0;
}
/**
 * @brief Return the stored language pack version (hardcoded path).
 * @details Always returns 1; the hardcoded pack has no persistent header.
 * @return uint8_t pack version = 1.
 */
uint8_t lang_pack_stored_version(void) { return 1; }

#else  /* USE_HARDCODED_STRINGS not defined — use phone download path */

// ── String index constants (must match JS serialiser order) ──────────────────
// These are only needed by the download path (prv_get_string calls).

#define IDX_UI_INTRODUCTION       0   /**< ui.introduction */
#define IDX_UI_CONCLUSION         1   /**< ui.conclusion */
#define IDX_UI_PAUSE_REFLECTION   2   /**< ui.pause_reflection */
#define IDX_UI_RESUME             3   /**< ui.resume */
#define IDX_UI_TODAY_MYSTERY      4   /**< ui.today_mystery */
#define IDX_UI_ROSARY             5   /**< ui.rosary */
#define IDX_UI_PRAYER_DRAWER      6   /**< ui.prayer_drawer */
#define IDX_UI_ALL_ROSARY_PRAYERS 7   /**< ui.all_rosary_prayers */
#define IDX_UI_DAYS_BASE          8   /**< days[0..6] → indices 8..14 */

#define IDX_MYSTERY_BASE          15  /**< 4 families × (name+short + 5×(name+intro)) = 48 strings */
#define IDX_MYSTERY_FAMILY_STRIDE 12  /**< strings per family: name, short, 5×(name+intro) */

/** Blob index for the name of mystery m within family f. */
#define IDX_MYSTERY_NAME(f,m)  (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE + 2 + (m)*2)
/** Blob index for the scripture intro of mystery m within family f. */
#define IDX_MYSTERY_INTRO(f,m) (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE + 2 + (m)*2 + 1)
/** Blob index for the full family name of family f. */
#define IDX_FAMILY_NAME(f)     (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE)
/** Blob index for the short family name of family f. */
#define IDX_FAMILY_SHORT(f)    (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE + 1)

/** First blob index for prayer strings (15 + 4×12 = 63). */
#define IDX_PRAYERS_BASE       63

/** Blob index for the title of blob-prayer bp. */
#define IDX_PRAYER_TITLE(bp)  (IDX_PRAYERS_BASE + (bp)*2)
/** Blob index for the full text of blob-prayer bp. */
#define IDX_PRAYER_TEXT(bp)   (IDX_PRAYERS_BASE + (bp)*2 + 1)

/** First blob index for extra_prayer strings (follows fixed prayer pairs). */
#define IDX_EXTRA_BASE        (IDX_PRAYERS_BASE + BLOB_PRAYER_COUNT * 2)
/** Blob index for the title of extra prayer i. */
#define IDX_EXTRA_TITLE(i)    (IDX_EXTRA_BASE + (i)*2)
/** Blob index for the full text of extra prayer i. */
#define IDX_EXTRA_TEXT(i)     (IDX_EXTRA_BASE + (i)*2 + 1)

/** Maximum number of extra_prayers supported in one pack. */
#define LANG_PACK_MAX_EXTRA_PRAYERS 8
/** Number of fixed blob strings before extra_prayers begin (63 + 9×2 = 81). */
#define LANG_PACK_FIXED_STRINGS     (IDX_EXTRA_BASE)

// ── Hot prayer cache ──────────────────────────────────────────────────────────

/**
 * PrayerTypes that are always kept resident in RAM after first receive.
 * Prayers fetched more than once per rosary session benefit from hot caching.
 */
static const PrayerType s_hot_prayer_types[] = {
  PRAYER_OUR_FATHER,
  PRAYER_HAIL_MARY,
  PRAYER_GLORY_BE,
  PRAYER_FATIMA,
};
/** Number of hot prayer slots. */
#define HOT_PRAYER_COUNT ((int)(sizeof(s_hot_prayer_types)/sizeof(s_hot_prayer_types[0])))

/** Malloc'd text buffers for each hot prayer; NULL until first receive. */
static char *s_hot_prayer_texts[HOT_PRAYER_COUNT];

// ── Internal state ────────────────────────────────────────────────────────────

/** Raw metadata blob malloc'd from persist at init; freed at deinit. */
static uint8_t  *s_blob         = NULL;
/** Byte length of the loaded blob. */
static uint16_t  s_blob_len     = 0;
/** Total number of strings in the blob's offset table. */
static uint16_t  s_num_strings  = 0;
/** Number of extra_prayers present in the current pack. */
static int       s_extra_count  = 0;

/** Cold string buffer: holds ONE non-hot prayer at a time; malloc'd on receive. */
static char     *s_cold_buf     = NULL;

/**
 * Pending prayer ID currently in flight or last received into s_cold_buf.
 * -1 means no pending prayer.
 */
static int32_t   s_pending_prayer_id = -1;
/** True while a prayer request has been sent and no response or error received yet. */
static bool      s_fetch_in_flight   = false;

/** Cached language list received from the phone (download path). */
static LangListEntry s_lang_list[LANG_LIST_MAX];
/** Number of valid entries in s_lang_list. */
static int           s_lang_list_count = 0;

/** Fallback empty string returned when a requested string is unavailable. */
static const char s_empty[] = "";


// ── Blob access ───────────────────────────────────────────────────────────────

/* Return pointer to string at index idx within the loaded blob.
   Returns s_empty if blob not loaded or index out of range. */
/**
 * @brief Return a pointer to the string at index idx within the loaded blob.
 * @details The blob starts with a uint16_t offset table (s_num_strings entries).  Each
 *          entry is a byte offset relative to the end of the offset table.  This function
 *          validates the index and offset bounds before returning the pointer.
 * @param idx String index into the offset table (0–s_num_strings-1).
 * @return Pointer to the null-terminated string inside the blob, or s_empty if unavailable.
 */
static const char *prv_get_string(uint16_t idx) {
  if (!s_blob || idx >= s_num_strings) return s_empty;

  /* offset table lives at start of blob: s_num_strings × uint16_t */
  uint16_t table_bytes = s_num_strings * sizeof(uint16_t);
  uint16_t offset;
  memcpy(&offset, s_blob + idx * sizeof(uint16_t), sizeof(uint16_t));

  uint16_t abs = table_bytes + offset;
  if (abs >= s_blob_len) return s_empty;
  return (const char *)(s_blob + abs);
}

// ── Blob loading from persist ─────────────────────────────────────────────────

/**
 * @brief Load the language pack metadata blob from persistent storage into RAM.
 *
 * The new protocol stores the entire blob in a single persist key
 * (LANG_PACK_KEY_DATA_BASE = 11).  The blob contains UI strings, day names,
 * mystery names/shorts, mystery titles, and prayer titles — but NOT prayer
 * texts (those are fetched on demand via PrayerRequest).
 *
 * @return true if the blob was loaded successfully, false otherwise.
 */
static bool prv_load_blob(void) {
  if (s_blob) { free(s_blob); s_blob = NULL; }

  if (!persist_exists(LANG_PACK_KEY_HEADER)) return false;

  LangPackHeader hdr;
  if (persist_read_data(LANG_PACK_KEY_HEADER, &hdr, sizeof(hdr)) != sizeof(hdr)) return false;

  if (hdr.total_data_bytes == 0 || hdr.num_strings == 0) return false;

  if (!persist_exists(LANG_PACK_KEY_DATA_BASE)) return false;

  s_blob = (uint8_t *)malloc(hdr.total_data_bytes);
  if (!s_blob) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_pack: malloc(%u) failed", hdr.total_data_bytes);
    return false;
  }

  int32_t got = persist_read_data(LANG_PACK_KEY_DATA_BASE, s_blob, hdr.total_data_bytes);
  if (got != (int32_t)hdr.total_data_bytes) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_pack: blob read failed (%ld/%u)",
            (long)got, hdr.total_data_bytes);
    free(s_blob); s_blob = NULL;
    return false;
  }

  s_blob_len    = hdr.total_data_bytes;
  s_num_strings = hdr.num_strings;

  /* Derive extra prayer count from num_strings */
  int fixed = LANG_PACK_FIXED_STRINGS;  /* 83 */
  int extra = ((int)s_num_strings - fixed) / 2;
  s_extra_count = (extra > 0 && extra <= LANG_PACK_MAX_EXTRA_PRAYERS) ? extra : 0;

  APP_LOG(APP_LOG_LEVEL_INFO, "lang_pack: loaded %uB, %u strings, %d extra prayers",
          s_blob_len, s_num_strings, s_extra_count);
  return true;
}

// ── Hot prayer cache helpers ──────────────────────────────────────────────────

/**
 * @brief Return the hot-cache slot index for a given PrayerType, or -1 if not hot.
 * @details Performs a linear scan of s_hot_prayer_types[] (4 entries: OurFather,
 *          HailMary, GloryBe, Fatima).  Hot prayers are always kept resident after
 *          first receive and never freed during the session.
 * @param type PrayerType to look up.
 * @return Index 0–(HOT_PRAYER_COUNT-1) if the type is hot, -1 otherwise.
 */
static int prv_hot_slot(PrayerType type) {
  for (int i = 0; i < HOT_PRAYER_COUNT; i++) {
    if (s_hot_prayer_types[i] == type) return i;
  }
  return -1;
}

// ── Public API: availability & lifecycle ──────────────────────────────────────

/**
 * @brief Return true if a valid language pack header exists in persistent storage.
 * @return true if a pack is stored, false otherwise.
 */
bool lang_pack_is_available(void) {
  return persist_exists(LANG_PACK_KEY_HEADER);
}

/**
 * @brief Initialise the language system: load language list and metadata blob from persist.
 * @return void
 */
void lang_pack_init(void) {
  /* Initialise hot prayer text cache to NULL */
  for (int i = 0; i < HOT_PRAYER_COUNT; i++) s_hot_prayer_texts[i] = NULL;

  /* Load language list from persist */
  if (persist_exists(LANG_LIST_PERSIST_KEY)) {
    char buf[256];
    int32_t n = persist_read_string(LANG_LIST_PERSIST_KEY, buf, sizeof(buf));
    if (n > 0) lang_list_update(buf);
  }

  /* Load the metadata blob (no prayer texts — just UI, days, mystery names, titles) */
  if (!prv_load_blob()) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "lang_pack: no metadata available, using fallback");
    return;
  }
}

/**
 * @brief Release all language pack resources; safe to call at app deinit.
 * @return void
 */
void lang_pack_deinit(void) {
  lang_pack_release_cold();
  /* Free hot prayer text cache */
  for (int i = 0; i < HOT_PRAYER_COUNT; i++) {
    if (s_hot_prayer_texts[i]) { free(s_hot_prayer_texts[i]); s_hot_prayer_texts[i] = NULL; }
  }
  if (s_blob) { free(s_blob); s_blob = NULL; }
  s_num_strings = 0;
  s_blob_len    = 0;
  s_extra_count = 0;
}

// ── Public API: metadata ingestion ───────────────────────────────────────────

/**
 * @brief Ingest a MetaResponse blob from the phone.
 *
 * Stores the header (derived from blob contents) at LANG_PACK_KEY_HEADER and
 * the raw blob at LANG_PACK_KEY_DATA_BASE in one persist_write_data call.
 * Then reloads hot strings from the new data.
 *
 * @param data Pointer to the raw metadata blob bytes.
 * @param len  Byte length of the blob.
 * @return true on success, false if the blob is invalid or persist fails.
 */
bool lang_meta_received(const uint8_t *data, uint16_t len) {
  if (!data || len < (uint16_t)(2 * sizeof(uint16_t))) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_meta_received: invalid blob (len=%u)", len);
    return false;
  }

  /* Extract num_strings from the first uint16_t in the offset table preamble.
     The blob starts with an offset table; num_strings is the count of entries.
     We derive it from the first offset value: first_offset / sizeof(uint16_t). */
  uint16_t first_offset;
  memcpy(&first_offset, data, sizeof(uint16_t));
  uint16_t num_strings = (uint16_t)(first_offset / sizeof(uint16_t));

  if (num_strings == 0) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_meta_received: num_strings=0");
    return false;
  }

  /* Build header */
  LangPackHeader hdr;
  memset(&hdr, 0, sizeof(hdr));
  hdr.version          = 2;  /* new protocol version */
  hdr.num_strings      = (uint8_t)(num_strings > 255 ? 255 : num_strings);
  hdr.total_data_bytes = len;

  /* Persist header */
  int32_t hw = persist_write_data(LANG_PACK_KEY_HEADER, &hdr, sizeof(hdr));
  if (hw != (int32_t)sizeof(hdr)) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_meta_received: header persist failed (%ld)", (long)hw);
    return false;
  }

  /* Persist blob */
  int32_t bw = persist_write_data(LANG_PACK_KEY_DATA_BASE, data, len);
  if (bw != (int32_t)len) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_meta_received: blob persist failed (%ld/%u)", (long)bw, len);
    return false;
  }

  APP_LOG(APP_LOG_LEVEL_INFO, "lang_meta_received: stored %uB, %u strings", len, num_strings);

  /* Reload blob and return */
  lang_pack_release_cold();
  return prv_load_blob();
}

// ── Public API: prayer ID encoding ───────────────────────────────────────────

/**
 * @brief Encode a prayer ID for a fixed-sequence prayer.
 * @param type PrayerType value.
 * @return int32_t prayer_id = (int32_t)type
 */
int32_t lang_prayer_id_fixed(PrayerType type) {
  return (int32_t)type;
}

/**
 * @brief Encode a prayer ID for a mystery introduction.
 * @param family       MysteryType value (0–3).
 * @param mystery_index Mystery index within the family (0–4).
 * @return int32_t prayer_id = 100 + family * 10 + mystery_index
 */
int32_t lang_prayer_id_mystery(MysteryType family, int mystery_index) {
  return (int32_t)(100 + (int)family * 10 + mystery_index);
}

/**
 * @brief Encode a prayer ID for an extra prayer.
 * @param extra_index Zero-based index within extra_prayers.
 * @return int32_t prayer_id = 200 + extra_index
 */
int32_t lang_prayer_id_extra(int extra_index) {
  return (int32_t)(200 + extra_index);
}

/**
 * @brief Encode the prayer ID used for the daily readings text.
 * @details The fixed value 300 is outside the fixed-prayer (0–10) and mystery (100–149)
 *          and extra-prayer (200+) ranges, giving it a unique identity in the cache.
 * @return int32_t prayer_id = 300.
 */
int32_t lang_prayer_id_readings(void) {
  return 300;
}

// ── Public API: prayer cache ──────────────────────────────────────────────────

/**
 * @brief Store received prayer text into the hot or cold cache.
 *
 * Called by main.c when MESSAGE_KEY_PrayerResponse arrives.
 * If the prayer_id maps to a hot prayer, the text is malloc'd into
 * s_hot_prayer_texts[].  Otherwise it goes into s_cold_buf.
 *
 * @param prayer_id The prayer_id that was requested.
 * @param text      Null-terminated prayer text received from the phone.
 */
void lang_prayer_cache_received(int32_t prayer_id, const char *text) {
  s_fetch_in_flight = false;
  if (!text) return;

  size_t tlen = strlen(text) + 1;

  /* Check if this is a hot prayer (prayer_id == PrayerType for fixed prayers) */
  if (prayer_id >= 0 && prayer_id < PRAYER_COUNT) {
    int slot = prv_hot_slot((PrayerType)prayer_id);
    if (slot >= 0) {
      if (s_hot_prayer_texts[slot]) free(s_hot_prayer_texts[slot]);
      s_hot_prayer_texts[slot] = (char *)malloc(tlen);
      if (s_hot_prayer_texts[slot]) memcpy(s_hot_prayer_texts[slot], text, tlen);
      APP_LOG(APP_LOG_LEVEL_INFO, "lang_pack: hot prayer %ld cached (%u bytes)",
              (long)prayer_id, (unsigned)tlen);
      return;
    }
  }

  /* Cold prayer — store in s_cold_buf, update pending id */
  if (s_cold_buf) { free(s_cold_buf); s_cold_buf = NULL; }
  s_cold_buf = (char *)malloc(tlen);
  if (s_cold_buf) {
    memcpy(s_cold_buf, text, tlen);
    s_pending_prayer_id = prayer_id;
  }
  APP_LOG(APP_LOG_LEVEL_INFO, "lang_pack: cold prayer %ld cached (%u bytes)",
          (long)prayer_id, (unsigned)tlen);
}

/**
 * @brief Mark the pending prayer fetch as failed.
 *
 * Called by main.c when MESSAGE_KEY_PrayerError arrives.
 *
 * @param prayer_id The prayer_id that failed (unused but logged).
 */
void lang_prayer_cache_failed(int32_t prayer_id) {
  APP_LOG(APP_LOG_LEVEL_WARNING, "lang_pack: prayer %ld fetch failed", (long)prayer_id);
  s_fetch_in_flight = false;
}

/**
 * @brief Set the pending prayer ID before sending a request to the phone.
 * @param prayer_id The prayer_id about to be requested.
 */
void lang_prayer_set_pending(int32_t prayer_id) {
  s_pending_prayer_id = prayer_id;
  s_fetch_in_flight   = true;
}

/**
 * @brief Return true if a prayer fetch is currently in flight.
 * @return true if fetch is in flight, false otherwise.
 */
bool lang_prayer_fetch_in_flight(void) {
  return s_fetch_in_flight;
}

// ── Public API: UI strings ────────────────────────────────────────────────────

/**
 * @brief Return a localised UI string by integer index (download path).
 * @param idx IDX_UI_* index constant.
 * @return Pointer to the string, or s_empty if out of range.
 */
const char *lang_ui(int idx) {
  if (idx < 0 || idx > IDX_UI_ALL_ROSARY_PRAYERS) return s_empty;
  return prv_get_string((uint16_t)idx);
}

/**
 * @brief Return the localised day name for a given weekday (download path).
 * @param wday Weekday index 0–6 (0 = Sunday).
 * @return Pointer to the day name string, or s_empty if out of range.
 */
const char *lang_ui_day(int wday) {
  if (wday < 0 || wday > 6) return s_empty;
  return prv_get_string((uint16_t)(IDX_UI_DAYS_BASE + wday));
}

// ── Public API: mystery names ─────────────────────────────────────────────────

/**
 * @brief Return the full family name for a mystery (download path).
 * @param family MysteryType value.
 * @return Family name string, or s_empty if out of range.
 */
const char *lang_mystery_family_name(MysteryType family) {
  if (family >= MYSTERY_COUNT) return s_empty;
  return prv_get_string(IDX_FAMILY_NAME(family));
}

/**
 * @brief Return the short family name for a mystery (download path).
 * @param family MysteryType value.
 * @return Short name string, or s_empty if out of range.
 */
const char *lang_mystery_family_short(MysteryType family) {
  if (family >= MYSTERY_COUNT) return s_empty;
  return prv_get_string(IDX_FAMILY_SHORT(family));
}

/**
 * @brief Return the individual mystery name (download path).
 * @param family MysteryType value.
 * @param index  Mystery index within the family, 0–4.
 * @return Mystery name string, or s_empty if out of range.
 */
const char *lang_mystery_name(MysteryType family, int index) {
  if (family >= MYSTERY_COUNT || index < 0 || index > 4) return s_empty;
  return prv_get_string(IDX_MYSTERY_NAME(family, index));
}

/**
 * @brief Return the mystery scripture introduction text (download path).
 *
 * Returns NULL when the text has not yet been received from the phone
 * (caller should send a PrayerRequest with the appropriate mystery prayer_id).
 * Uses s_cold_buf.
 *
 * @param family MysteryType value.
 * @param index  Mystery index within the family, 0–4.
 * @return Intro text string, or NULL if not yet cached, or s_empty if out of range.
 */
const char *lang_mystery_intro(MysteryType family, int index) {
  if (family >= MYSTERY_COUNT || index < 0 || index > 4) return s_empty;
  int32_t id = lang_prayer_id_mystery(family, index);
  if (s_cold_buf && s_pending_prayer_id == id) return s_cold_buf;
  return NULL;
}

// ── Public API: prayer list ───────────────────────────────────────────────────

/**
 * @brief Return the total number of prayers available including extras (download path).
 * @return Count of fixed prayers plus extra prayers.
 */
int lang_prayer_count(void) {
  /* Fixed prayers exposed to the drawer (all except ANNOUNCE_MYSTERY) */
  return (PRAYER_COUNT - 1) + s_extra_count;
}

/**
 * @brief Return the count of extra prayers in the current pack (download path).
 * @return Number of extra prayers.
 */
int lang_extra_prayer_count(void) {
  return s_extra_count;
}

/**
 * @brief Return the localised title for a prayer (download path).
 * @param type PrayerType to look up.
 * @return Prayer title string, or s_empty if not found.
 */
const char *lang_prayer_title(PrayerType type) {
  if (type == PRAYER_ANNOUNCE_MYSTERY) return s_empty;
  if (type >= PRAYER_COUNT) return s_empty;
  int8_t bp = s_prayer_to_blob[type];
  if (bp < 0) return s_empty;
  return prv_get_string(IDX_PRAYER_TITLE(bp));
}

/**
 * @brief Return the localised title for an extra prayer by index (download path).
 * @param extra_index Zero-based index within extra_prayers.
 * @return Extra prayer title string, or s_empty if out of range.
 */
const char *lang_extra_prayer_title(int extra_index) {
  if (extra_index < 0 || extra_index >= s_extra_count) return s_empty;
  return prv_get_string(IDX_EXTRA_TITLE(extra_index));
}

// ── Public API: prayer text ───────────────────────────────────────────────────

/**
 * @brief Return the full text for a prayer (download path).
 *
 * Hot prayers (PRAYER_OUR_FATHER, PRAYER_HAIL_MARY, PRAYER_GLORY_BE,
 * PRAYER_FATIMA) return the cached malloc'd pointer when available.
 * Cold prayers return s_cold_buf when the pending_prayer_id matches.
 * Returns NULL when text has not yet been received (fetch needed).
 *
 * @param type PrayerType to look up.
 * @return Prayer text string, NULL if not yet cached, or s_empty on invalid input.
 */
const char *lang_prayer_text(PrayerType type) {
  if (type == PRAYER_ANNOUNCE_MYSTERY) return s_empty; /* use lang_mystery_intro() */
  if (type >= PRAYER_COUNT) return s_empty;

  /* Hot prayers: return cached pointer or NULL */
  int slot = prv_hot_slot(type);
  if (slot >= 0) {
    return s_hot_prayer_texts[slot];  /* NULL if not yet received */
  }

  /* Cold prayer: return s_cold_buf only if it matches the current pending id */
  int32_t id = lang_prayer_id_fixed(type);
  if (s_cold_buf && s_pending_prayer_id == id) return s_cold_buf;
  return NULL;
}

/**
 * @brief Return the full text for an extra prayer by index (download path).
 *
 * Returns s_cold_buf when the pending_prayer_id matches the extra prayer id.
 * Returns NULL when text has not yet been received (fetch needed).
 *
 * @param extra_index Zero-based index within extra_prayers.
 * @return Extra prayer text string, NULL if not yet cached, or s_empty if out of range.
 */
const char *lang_extra_prayer_text(int extra_index) {
  if (extra_index < 0 || extra_index >= s_extra_count) return s_empty;
  int32_t id = lang_prayer_id_extra(extra_index);
  if (s_cold_buf && s_pending_prayer_id == id) return s_cold_buf;
  return NULL;
}

/**
 * @brief Release the cold string buffer and reset pending prayer state.
 *
 * Frees s_cold_buf, resets s_pending_prayer_id to -1, and clears
 * s_fetch_in_flight.  Safe to call even if no cold string is loaded.
 * Call when the Reader window closes.
 *
 * @return void
 */
void lang_pack_release_cold(void) {
  if (s_cold_buf) { free(s_cold_buf); s_cold_buf = NULL; }
  s_pending_prayer_id = -1;
  s_fetch_in_flight   = false;
}

// ── Public API: prayer drawer ─────────────────────────────────────────────────

/**
 * @brief qsort comparator for PrayerDrawerEntry sorted by title.
 * @param a Pointer to first PrayerDrawerEntry.
 * @param b Pointer to second PrayerDrawerEntry.
 * @return Negative, zero, or positive per strcmp ordering.
 */
static int prv_drawer_cmp(const void *a, const void *b) {
  const PrayerDrawerEntry *ea = (const PrayerDrawerEntry *)a;
  const PrayerDrawerEntry *eb = (const PrayerDrawerEntry *)b;
  return strcmp(ea->title, eb->title);
}

/**
 * @brief Populate a prayer drawer entries array, sorted alphabetically (download path).
 * @param entries     Output array of PrayerDrawerEntry.
 * @param max_entries Maximum number of entries to write.
 * @return Number of entries written.
 */
int lang_build_prayer_drawer(PrayerDrawerEntry *entries, int max_entries) {
  int n = 0;

  /* Fixed prayers (skip ANNOUNCE_MYSTERY) */
  for (int pt = 0; pt < PRAYER_COUNT && n < max_entries; pt++) {
    if (pt == PRAYER_ANNOUNCE_MYSTERY) continue;
    entries[n].title    = lang_prayer_title((PrayerType)pt);
    entries[n].is_extra = false;
    entries[n].index    = pt;
    n++;
  }

  /* Extra prayers */
  for (int i = 0; i < s_extra_count && n < max_entries; i++) {
    entries[n].title    = lang_extra_prayer_title(i);
    entries[n].is_extra = true;
    entries[n].index    = i;
    n++;
  }

  /* Sort alphabetically */
  qsort(entries, n, sizeof(PrayerDrawerEntry), prv_drawer_cmp);
  return n;
}

// ── Public API: language list ─────────────────────────────────────────────────

/**
 * @brief Parse a pipe-delimited language list and persist it (download path).
 * @details Parses pairs of "code|name" tokens from the string into s_lang_list[],
 *          up to LANG_LIST_MAX entries, then persists the raw string to LANG_LIST_PERSIST_KEY
 *          so the list survives app restarts.  Resets s_lang_list_count to 0 before parsing.
 * @param pipe_delimited Pipe-delimited list: "en-us|English (American)|la|Latin|…"
 * @return void
 */
void lang_list_update(const char *pipe_delimited) {
  s_lang_list_count = 0;
  if (!pipe_delimited || pipe_delimited[0] == '\0') return;

  char buf[256];
  strncpy(buf, pipe_delimited, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';

  char *p = buf;
  while (*p && s_lang_list_count < LANG_LIST_MAX) {
    /* code */
    char *sep = strchr(p, '|');
    if (!sep) break;
    *sep = '\0';
    strncpy(s_lang_list[s_lang_list_count].code, p, sizeof(s_lang_list[0].code) - 1);
    p = sep + 1;

    /* name */
    sep = strchr(p, '|');
    if (sep) *sep = '\0';
    strncpy(s_lang_list[s_lang_list_count].name, p, sizeof(s_lang_list[0].name) - 1);
    p = sep ? sep + 1 : p + strlen(p);

    s_lang_list_count++;
  }

  /* Persist the raw string so it survives restarts */
  persist_write_string(LANG_LIST_PERSIST_KEY, pipe_delimited);
}

/**
 * @brief Return the number of languages in the stored list (download path).
 * @return Count of known languages.
 */
int lang_list_count(void) {
  return s_lang_list_count;
}

/**
 * @brief Return the nth language list entry (download path).
 * @param index Zero-based index.
 * @return Pointer to LangListEntry, or NULL if out of range.
 */
const LangListEntry *lang_list_get(int index) {
  if (index < 0 || index >= s_lang_list_count) return NULL;
  return &s_lang_list[index];
}

/**
 * @brief Return the index of the currently active language code (download path).
 * @details Reads the language_code field from the stored LangPackHeader and compares it
 *          against s_lang_list[] entries.  Returns 0 if the header is absent or no match
 *          is found.
 * @return Index into s_lang_list[], or 0 if not found.
 */
int lang_list_find_current(void) {
  if (!persist_exists(LANG_PACK_KEY_HEADER)) return 0;
  LangPackHeader hdr;
  if (persist_read_data(LANG_PACK_KEY_HEADER, &hdr, sizeof(hdr)) != sizeof(hdr)) return 0;
  for (int i = 0; i < s_lang_list_count; i++) {
    if (strncmp(s_lang_list[i].code, hdr.language_code, sizeof(hdr.language_code)) == 0) return i;
  }
  return 0;
}

#endif /* !USE_HARDCODED_STRINGS */

// ── Daily readings cache (shared by both paths) ───────────────────────────────

#if defined(PBL_PLATFORM_APLITE)
#define READINGS_TEXT_MAX 256
#else
#define READINGS_TEXT_MAX 4096
#endif

static char  s_readings_title[64] = "";
static char *s_readings_text_buf  = NULL;

/**
 * @brief Store incoming daily readings title and text in the shared cache.
 * @details Copies title into s_readings_title (64-byte static buffer).  Frees any
 *          previously cached text buffer, then malloc's a new one capped at
 *          READINGS_TEXT_MAX (256 bytes on aplite, 4096 on all other platforms) and
 *          copies the text.  If text is NULL or empty, the text buffer is left NULL.
 * @param title Null-terminated readings title; NULL is treated as "".
 * @param text  Null-terminated readings body text; NULL or "" leaves the buffer empty.
 * @return void
 */
void lang_readings_received(const char *title, const char *text) {
  snprintf(s_readings_title, sizeof(s_readings_title), "%s", title ? title : "");

  free(s_readings_text_buf);
  s_readings_text_buf = NULL;

  if (text && text[0]) {
    size_t needed = strlen(text) + 1;
    if (needed > READINGS_TEXT_MAX) needed = READINGS_TEXT_MAX;
    s_readings_text_buf = (char *)malloc(needed);
    if (s_readings_text_buf) {
      memcpy(s_readings_text_buf, text, needed - 1);
      s_readings_text_buf[needed - 1] = '\0';
    }
  }
}

/**
 * @brief Return the most recently received daily readings title.
 * @details Returns the static s_readings_title buffer, which is always a valid string
 *          (empty if no readings have been received yet).
 * @return Null-terminated title string; never NULL.
 */
const char *lang_readings_title(void) {
  return s_readings_title;
}

/**
 * @brief Return the most recently received daily readings body text.
 * @details Returns the heap-allocated s_readings_text_buf, which is NULL until
 *          lang_readings_received() is called with non-empty text.
 * @return Null-terminated body text, or NULL if not yet received.
 */
const char *lang_readings_text(void) {
  return s_readings_text_buf;
}

// ── Current language selection (shared by both paths) ────────────────────────

/** Currently selected language code, lazily loaded from persist. */
static char s_current_lang_code[12] = "";
/** True once s_current_lang_code has been loaded from persist. */
static bool s_current_lang_loaded = false;

/**
 * @brief Return the currently selected language code.
 * @details Lazily loads from LANG_CURRENT_PERSIST_KEY on first call; defaults to
 *          "en-us" when nothing is stored.
 * @return Null-terminated language code; never NULL.
 */
const char *lang_current_code(void) {
  if (!s_current_lang_loaded) {
    s_current_lang_loaded = true;
    if (persist_exists(LANG_CURRENT_PERSIST_KEY)) {
      persist_read_string(LANG_CURRENT_PERSIST_KEY, s_current_lang_code,
                          sizeof(s_current_lang_code));
    }
    if (!s_current_lang_code[0]) {
      strncpy(s_current_lang_code, "en-us", sizeof(s_current_lang_code) - 1);
    }
  }
  return s_current_lang_code;
}

/**
 * @brief Set and persist the current language, invalidating the download cache.
 * @details NULL/"" resets to "en-us".  No-op (returns false) when the code is
 *          already current.  If chrome strings were persisted from a *previous* time
 *          this language was selected, restores them immediately (see
 *          lang_chrome_load_from_persist()) — switching between two languages already
 *          used before shows correct text right away instead of a brief flash while the
 *          caller's live app_request_chrome() round trip completes.
 * @param code Language code, e.g. "la".
 * @return true if the language changed.
 */
bool lang_set_current(const char *code) {
  if (!code || !code[0]) code = "en-us";
  if (strcmp(lang_current_code(), code) == 0) return false;

  strncpy(s_current_lang_code, code, sizeof(s_current_lang_code) - 1);
  s_current_lang_code[sizeof(s_current_lang_code) - 1] = '\0';
  persist_write_string(LANG_CURRENT_PERSIST_KEY, s_current_lang_code);
  lang_dl_cache_invalidate();
  lang_chrome_cache_invalidate();
  lang_chrome_load_from_persist();
  return true;
}
