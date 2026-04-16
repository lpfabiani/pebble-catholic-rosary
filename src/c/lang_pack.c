#include "lang_pack.h"
#include <pebble.h>
#include <string.h>
#include <stdlib.h>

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
//    73  extra_prayers[0].title   (Apostles' Creed)
//    74  extra_prayers[0].text
//    … up to LANG_PACK_MAX_EXTRA_PRAYERS extra prayers
//
// ════════════════════════════════════════════════════════════════════════════

// ── String index constants (must match JS serialiser order) ──────────────────

#define IDX_UI_INTRODUCTION       0
#define IDX_UI_CONCLUSION         1
#define IDX_UI_PAUSE_REFLECTION   2
#define IDX_UI_RESUME             3
#define IDX_UI_TODAY_MYSTERY      4
#define IDX_UI_ROSARY             5
#define IDX_UI_PRAYER_DRAWER      6
#define IDX_UI_ALL_ROSARY_PRAYERS 7
#define IDX_UI_DAYS_BASE          8   /* days[0..6] → indices 8..14 */

#define IDX_MYSTERY_BASE          15  /* 4 families × (name+short + 5×(name+intro)) */
                                      /* = 4 × (2 + 10) = 48 strings */
#define IDX_MYSTERY_FAMILY_STRIDE 12  /* per family: name, short, 5×(name+intro) */

/* family f, mystery m: */
#define IDX_MYSTERY_NAME(f,m)  (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE + 2 + (m)*2)
#define IDX_MYSTERY_INTRO(f,m) (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE + 2 + (m)*2 + 1)
#define IDX_FAMILY_NAME(f)     (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE)
#define IDX_FAMILY_SHORT(f)    (IDX_MYSTERY_BASE + (f)*IDX_MYSTERY_FAMILY_STRIDE + 1)

/* 15 + 4×12 = 63 → prayers start at 63 */
#define IDX_PRAYERS_BASE       63

/* Prayer order in the blob (must match JS): */
typedef enum {
  BLOB_PRAYER_SIGN_OF_CROSS = 0,
  BLOB_PRAYER_OPENING_INVOCATION,
  BLOB_PRAYER_GLORY_BE,
  BLOB_PRAYER_OUR_FATHER,
  BLOB_PRAYER_HAIL_MARY,
  BLOB_PRAYER_FATIMA,
  BLOB_PRAYER_HAIL_HOLY_QUEEN,
  BLOB_PRAYER_CLOSING_DIALOGUE,
  BLOB_PRAYER_LITANY_OF_LORETO,
  BLOB_PRAYER_COUNT
} BlobPrayerIndex;

/* Map PrayerType → BlobPrayerIndex (-1 = not a stored prayer) */
static const int8_t s_prayer_to_blob[PRAYER_COUNT] = {
  [PRAYER_SIGN_OF_CROSS]      = BLOB_PRAYER_SIGN_OF_CROSS,
  [PRAYER_OPENING_INVOCATION] = BLOB_PRAYER_OPENING_INVOCATION,
  [PRAYER_GLORY_BE]           = BLOB_PRAYER_GLORY_BE,
  [PRAYER_ANNOUNCE_MYSTERY]   = -1,  /* not stored; use lang_mystery_intro() */
  [PRAYER_OUR_FATHER]         = BLOB_PRAYER_OUR_FATHER,
  [PRAYER_HAIL_MARY]          = BLOB_PRAYER_HAIL_MARY,
  [PRAYER_FATIMA]             = BLOB_PRAYER_FATIMA,
  [PRAYER_HAIL_HOLY_QUEEN]    = BLOB_PRAYER_HAIL_HOLY_QUEEN,
  [PRAYER_CLOSING_DIALOGUE]   = BLOB_PRAYER_CLOSING_DIALOGUE,
  [PRAYER_LITANY_OF_LORETO]   = BLOB_PRAYER_LITANY_OF_LORETO,
};

#define IDX_PRAYER_TITLE(bp)  (IDX_PRAYERS_BASE + (bp)*2)
#define IDX_PRAYER_TEXT(bp)   (IDX_PRAYERS_BASE + (bp)*2 + 1)

/* extra_prayers follow immediately: IDX_PRAYERS_BASE + BLOB_PRAYER_COUNT*2 */
#define IDX_EXTRA_BASE        (IDX_PRAYERS_BASE + BLOB_PRAYER_COUNT * 2)
#define IDX_EXTRA_TITLE(i)    (IDX_EXTRA_BASE + (i)*2)
#define IDX_EXTRA_TEXT(i)     (IDX_EXTRA_BASE + (i)*2 + 1)

#define LANG_PACK_MAX_EXTRA_PRAYERS 8
#define LANG_PACK_FIXED_STRINGS     (IDX_EXTRA_BASE)  /* 63 + 9*2 = 81 */

// ════════════════════════════════════════════════════════════════════════════
//  USE_HARDCODED_STRINGS — compile-time fallback (English American)
//
//  Define USE_HARDCODED_STRINGS (e.g. in wscript or at top of file) to embed
//  all prayer texts directly in the binary.  The phone download path is
//  compiled out; no persistent storage is needed.
//
//  Leave undefined to use the phone-download path (AppMessage chunk transfer).
// ════════════════════════════════════════════════════════════════════════════

#define USE_HARDCODED_STRINGS  /* comment this out to use phone download */

#ifdef USE_HARDCODED_STRINGS

// ── Hardcoded English American strings ───────────────────────────────────────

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

static const char * const s_hc_days[] = {
  "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
};

/* family × { name, short, mystery0_name, mystery0_intro, …mystery4 } */
/* On B&W platforms (aplite/diorite) the Reader is disabled, so we strip the
   long intro texts to stay within the 24 KB APP flash region. */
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

/* prayer title + text, in BLOB_PRAYER_* order */
/* On B&W platforms the Reader is disabled; strip prayer texts to save flash. */
#if defined(PBL_PLATFORM_APLITE) || defined(PBL_PLATFORM_DIORITE)
#define _PT(s) ""   /* prayer text: empty on B&W */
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
};
#undef _PT

// ── Hardcoded API implementations ─────────────────────────────────────────────

bool lang_pack_is_available(void)       { return true; }
void lang_pack_init(void) {
  /* Still load the lang list from persist so the settings menu can show
     available languages sent by the phone. */
  if (persist_exists(LANG_LIST_PERSIST_KEY)) {
    char buf[256];
    int32_t n = persist_read_string(LANG_LIST_PERSIST_KEY, buf, sizeof(buf));
    if (n > 0) lang_list_update(buf);
  }
}
void lang_pack_deinit(void)             { }
void lang_pack_erase_data(void)         { }
bool lang_pack_write_chunk(uint8_t i, const uint8_t *d, uint16_t l) { (void)i;(void)d;(void)l; return true; }
void lang_pack_write_header(const LangPackHeader *h) { (void)h; }
bool lang_pack_validate_crc(void)       { return true; }
void lang_pack_commit(void)             { }
void lang_pack_release_cold(void)       { }

const char *lang_ui(const char *key) {
  if (strcmp(key, "introduction")        == 0) return s_hc_ui[0];
  if (strcmp(key, "conclusion")          == 0) return s_hc_ui[1];
  if (strcmp(key, "pause_reflection")    == 0) return s_hc_ui[2];
  if (strcmp(key, "resume")              == 0) return s_hc_ui[3];
  if (strcmp(key, "today_mystery")       == 0) return s_hc_ui[4];
  if (strcmp(key, "rosary")              == 0) return s_hc_ui[5];
  if (strcmp(key, "prayer_drawer")       == 0) return s_hc_ui[6];
  if (strcmp(key, "all_rosary_prayers")  == 0) return s_hc_ui[7];
  return "";
}
const char *lang_ui_day(int wday) {
  if (wday < 0 || wday > 6) return "";
  return s_hc_days[wday];
}

const char *lang_mystery_family_name(MysteryType f)  { return (f<4) ? s_hc_mysteries[f][0] : ""; }
const char *lang_mystery_family_short(MysteryType f) { return (f<4) ? s_hc_mysteries[f][1] : ""; }
const char *lang_mystery_name(MysteryType f, int m)  { return (f<4&&m>=0&&m<5) ? s_hc_mysteries[f][2+m*2]   : ""; }
const char *lang_mystery_intro(MysteryType f, int m) { return (f<4&&m>=0&&m<5) ? s_hc_mysteries[f][2+m*2+1] : ""; }

const char *lang_prayer_title(PrayerType p) {
  if (p == PRAYER_ANNOUNCE_MYSTERY) return "Mystery";
  const int8_t bi = s_prayer_to_blob[p];
  return (bi >= 0) ? s_hc_prayers[bi][0] : "";
}
const char *lang_prayer_text(PrayerType p) {
  if (p == PRAYER_ANNOUNCE_MYSTERY) return "";
  const int8_t bi = s_prayer_to_blob[p];
  return (bi >= 0) ? s_hc_prayers[bi][1] : "";
}

int  lang_extra_prayer_count(void)             { return 0; }
const char *lang_extra_prayer_title(int i)     { (void)i; return ""; }
const char *lang_extra_prayer_text(int i)      { (void)i; return ""; }

int lang_build_prayer_drawer(PrayerDrawerEntry *out, int max_entries) {
  int n = 0;
  for (int bi = 0; bi < BLOB_PRAYER_COUNT && n < max_entries; bi++) {
    /* Find the PrayerType for this blob index */
    PrayerType pt = PRAYER_COUNT; /* invalid sentinel */
    for (int p = 0; p < PRAYER_COUNT; p++) {
      if (s_prayer_to_blob[p] == (int8_t)bi) { pt = (PrayerType)p; break; }
    }
    if (pt == PRAYER_COUNT || pt == PRAYER_ANNOUNCE_MYSTERY) continue;
    out[n].title    = s_hc_prayers[bi][0];
    out[n].is_extra = false;
    out[n].index    = (int)pt;
    n++;
  }
  return n;
}

/* Re-use the same lang list storage as the download path */
static LangListEntry s_hc_lang_list[LANG_LIST_MAX];
static int           s_hc_lang_list_count = 0;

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
int lang_list_count(void) {
  return s_hc_lang_list_count > 0 ? s_hc_lang_list_count : 1;
}
const LangListEntry *lang_list_get(int i) {
  if (s_hc_lang_list_count > 0) {
    return (i >= 0 && i < s_hc_lang_list_count) ? &s_hc_lang_list[i] : NULL;
  }
  static const LangListEntry fallback = { "en-us", "English (American)" };
  return (i == 0) ? &fallback : NULL;
}
int  lang_list_find_current(void) { return 0; }
uint8_t lang_pack_stored_version(void) { return 1; }

#else  /* USE_HARDCODED_STRINGS not defined — use phone download path */

// ── Internal state ────────────────────────────────────────────────────────────

/* Raw data blob loaded from persist */
static uint8_t  *s_blob         = NULL;   /* malloc'd at init, freed at deinit */
static uint16_t  s_blob_len     = 0;
static uint16_t  s_num_strings  = 0;
static int       s_extra_count  = 0;

/* Hot string cache (pointers into s_blob) */
static const char *s_hot_our_father  = NULL;
static const char *s_hot_hail_mary   = NULL;
static const char *s_hot_glory_be    = NULL;

/* Cold string buffer (malloc/free per Reader open/close) */
static char     *s_cold_buf    = NULL;

/* Language list */
static LangListEntry s_lang_list[LANG_LIST_MAX];
static int           s_lang_list_count = 0;

/* Fallback empty string */
static const char s_empty[] = "";

// ── CRC32 ─────────────────────────────────────────────────────────────────────

static uint32_t prv_crc32_byte(uint32_t crc, uint8_t byte) {
  crc ^= byte;
  for (int i = 0; i < 8; i++) {
    crc = (crc >> 1) ^ (crc & 1 ? 0xEDB88320u : 0u);
  }
  return crc;
}


// ── Blob access ───────────────────────────────────────────────────────────────

/* Return pointer to string at index idx within the loaded blob.
   Returns s_empty if blob not loaded or index out of range. */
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

static bool prv_load_blob(void) {
  if (s_blob) { free(s_blob); s_blob = NULL; }

  if (!persist_exists(LANG_PACK_KEY_HEADER)) return false;

  LangPackHeader hdr;
  if (persist_read_data(LANG_PACK_KEY_HEADER, &hdr, sizeof(hdr)) != sizeof(hdr)) return false;

  if (hdr.total_data_bytes == 0 || hdr.num_strings == 0) return false;

  s_blob = (uint8_t *)malloc(hdr.total_data_bytes);
  if (!s_blob) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_pack: malloc(%u) failed", hdr.total_data_bytes);
    return false;
  }

  uint16_t remaining = hdr.total_data_bytes;
  uint16_t written   = 0;
  uint8_t  chunk     = 0;

  while (remaining > 0 && (LANG_PACK_KEY_DATA_BASE + chunk) <= LANG_PACK_KEY_DATA_MAX) {
    uint32_t key = LANG_PACK_KEY_DATA_BASE + chunk;
    if (!persist_exists(key)) break;
    uint16_t to_read = (remaining > LANG_PACK_CHUNK_SIZE) ? LANG_PACK_CHUNK_SIZE : remaining;
    int32_t  got = persist_read_data(key, s_blob + written, to_read);
    if (got <= 0) break;
    written   += (uint16_t)got;
    remaining -= (uint16_t)got;
    chunk++;
  }

  if (written != hdr.total_data_bytes) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_pack: blob truncated (%u/%u)", written, hdr.total_data_bytes);
    free(s_blob); s_blob = NULL;
    return false;
  }

  s_blob_len    = hdr.total_data_bytes;
  s_num_strings = hdr.num_strings;

  /* Derive extra prayer count from num_strings */
  int fixed = LANG_PACK_FIXED_STRINGS;  /* 81 */
  int extra = ((int)s_num_strings - fixed) / 2;
  s_extra_count = (extra > 0 && extra <= LANG_PACK_MAX_EXTRA_PRAYERS) ? extra : 0;

  APP_LOG(APP_LOG_LEVEL_INFO, "lang_pack: loaded %uB, %u strings, %d extra prayers",
          s_blob_len, s_num_strings, s_extra_count);
  return true;
}

static void prv_cache_hot_strings(void) {
  s_hot_our_father = prv_get_string(IDX_PRAYER_TEXT(BLOB_PRAYER_OUR_FATHER));
  s_hot_hail_mary  = prv_get_string(IDX_PRAYER_TEXT(BLOB_PRAYER_HAIL_MARY));
  s_hot_glory_be   = prv_get_string(IDX_PRAYER_TEXT(BLOB_PRAYER_GLORY_BE));
}

// ── Public API: availability & lifecycle ──────────────────────────────────────

bool lang_pack_is_available(void) {
  return persist_exists(LANG_PACK_KEY_HEADER);
}

void lang_pack_init(void) {
  /* Load language list from persist */
  if (persist_exists(LANG_LIST_PERSIST_KEY)) {
    char buf[256];
    int32_t n = persist_read_string(LANG_LIST_PERSIST_KEY, buf, sizeof(buf));
    if (n > 0) lang_list_update(buf);
  }

  /* Load the blob */
  if (!prv_load_blob()) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "lang_pack: no pack available, using fallback");
    return;
  }
  prv_cache_hot_strings();
}

void lang_pack_deinit(void) {
  lang_pack_release_cold();
  if (s_blob) { free(s_blob); s_blob = NULL; }
  s_hot_our_father = s_hot_hail_mary = s_hot_glory_be = NULL;
  s_num_strings = 0;
  s_blob_len    = 0;
  s_extra_count = 0;
}

// ── Public API: pack ingestion ────────────────────────────────────────────────

void lang_pack_erase_data(void) {
  /* Delete all data keys so a fresh transfer starts clean */
  int deleted = 0;
  for (uint32_t key = LANG_PACK_KEY_DATA_BASE; key <= LANG_PACK_KEY_DATA_MAX; key++) {
    if (persist_exists(key)) {
      persist_delete(key);
      deleted++;
    }
  }
  persist_delete(LANG_PACK_KEY_HEADER);
  APP_LOG(APP_LOG_LEVEL_INFO, "lang_pack: erased %d data keys", deleted);
}

bool lang_pack_write_chunk(uint8_t chunk_index, const uint8_t *data, uint16_t len) {
  uint32_t key = LANG_PACK_KEY_DATA_BASE + chunk_index;
  if (key > LANG_PACK_KEY_DATA_MAX) return false;
  APP_LOG(APP_LOG_LEVEL_DEBUG, "lang_pack: writing chunk %u (key=%lu, %u bytes, cumulative=%u)",
          chunk_index, (unsigned long)key, len, (unsigned)(chunk_index * LANG_PACK_CHUNK_SIZE + len));
  int32_t written = persist_write_data(key, data, len);
  if (written != (int32_t)len) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "lang_pack: write_chunk %u failed (wrote %ld of %u, key=%lu)",
            chunk_index, (long)written, len, (unsigned long)key);
    return false;
  }
  return true;
}

void lang_pack_write_header(const LangPackHeader *header) {
  persist_write_data(LANG_PACK_KEY_HEADER, header, sizeof(LangPackHeader));
}

bool lang_pack_validate_crc(void) {
  if (!persist_exists(LANG_PACK_KEY_HEADER)) return false;
  LangPackHeader hdr;
  if (persist_read_data(LANG_PACK_KEY_HEADER, &hdr, sizeof(hdr)) != sizeof(hdr)) return false;

  /* Read blob and compute CRC chunk by chunk to avoid large malloc */
  uint32_t crc      = 0xFFFFFFFFu;
  uint16_t remaining = hdr.total_data_bytes;
  uint8_t  chunk    = 0;
  uint8_t  buf[LANG_PACK_CHUNK_SIZE];

  while (remaining > 0 && (LANG_PACK_KEY_DATA_BASE + chunk) <= LANG_PACK_KEY_DATA_MAX) {
    uint32_t key = LANG_PACK_KEY_DATA_BASE + chunk;
    if (!persist_exists(key)) {
      APP_LOG(APP_LOG_LEVEL_ERROR, "lang_pack: chunk %u missing", chunk);
      return false;
    }
    uint16_t to_read = (remaining > LANG_PACK_CHUNK_SIZE) ? LANG_PACK_CHUNK_SIZE : remaining;
    int32_t  got = persist_read_data(key, buf, to_read);
    APP_LOG(APP_LOG_LEVEL_DEBUG, "lang_pack: chunk %u to_read=%u got=%ld", chunk, to_read, (long)got);
    if (got <= 0) return false;
    for (int32_t i = 0; i < got; i++) {
      crc = prv_crc32_byte(crc, buf[i]);
    }
    remaining -= (uint16_t)got;
    chunk++;
  }
  crc ^= 0xFFFFFFFFu;

  APP_LOG(APP_LOG_LEVEL_INFO, "lang_pack: CRC stored=%08lx computed=%08lx",
          (unsigned long)hdr.crc32, (unsigned long)crc);
  bool ok = (crc == hdr.crc32);
  return ok;
}

void lang_pack_commit(void) {
  /* Reload blob and hot cache from the newly written pack */
  lang_pack_release_cold();
  prv_load_blob();
  prv_cache_hot_strings();
}

// ── Public API: UI strings ────────────────────────────────────────────────────

const char *lang_ui(const char *key) {
  if (strcmp(key, "introduction")       == 0) return prv_get_string(IDX_UI_INTRODUCTION);
  if (strcmp(key, "conclusion")         == 0) return prv_get_string(IDX_UI_CONCLUSION);
  if (strcmp(key, "pause_reflection")   == 0) return prv_get_string(IDX_UI_PAUSE_REFLECTION);
  if (strcmp(key, "resume")             == 0) return prv_get_string(IDX_UI_RESUME);
  if (strcmp(key, "today_mystery")      == 0) return prv_get_string(IDX_UI_TODAY_MYSTERY);
  if (strcmp(key, "rosary")             == 0) return prv_get_string(IDX_UI_ROSARY);
  if (strcmp(key, "prayer_drawer")      == 0) return prv_get_string(IDX_UI_PRAYER_DRAWER);
  if (strcmp(key, "all_rosary_prayers") == 0) return prv_get_string(IDX_UI_ALL_ROSARY_PRAYERS);
  return s_empty;
}

const char *lang_ui_day(int wday) {
  if (wday < 0 || wday > 6) return s_empty;
  return prv_get_string((uint16_t)(IDX_UI_DAYS_BASE + wday));
}

// ── Public API: mystery names ─────────────────────────────────────────────────

const char *lang_mystery_family_name(MysteryType family) {
  if (family >= MYSTERY_COUNT) return s_empty;
  return prv_get_string(IDX_FAMILY_NAME(family));
}

const char *lang_mystery_family_short(MysteryType family) {
  if (family >= MYSTERY_COUNT) return s_empty;
  return prv_get_string(IDX_FAMILY_SHORT(family));
}

const char *lang_mystery_name(MysteryType family, int index) {
  if (family >= MYSTERY_COUNT || index < 0 || index > 4) return s_empty;
  return prv_get_string(IDX_MYSTERY_NAME(family, index));
}

const char *lang_mystery_intro(MysteryType family, int index) {
  if (family >= MYSTERY_COUNT || index < 0 || index > 4) return s_empty;
  return prv_get_string(IDX_MYSTERY_INTRO(family, index));
}

// ── Public API: prayer list ───────────────────────────────────────────────────

int lang_prayer_count(void) {
  /* Fixed prayers exposed to the drawer (all except ANNOUNCE_MYSTERY) */
  return (PRAYER_COUNT - 1) + s_extra_count;
}

int lang_extra_prayer_count(void) {
  return s_extra_count;
}

const char *lang_prayer_title(PrayerType type) {
  if (type == PRAYER_ANNOUNCE_MYSTERY) return s_empty;
  if (type >= PRAYER_COUNT) return s_empty;
  int8_t bp = s_prayer_to_blob[type];
  if (bp < 0) return s_empty;
  return prv_get_string(IDX_PRAYER_TITLE(bp));
}

const char *lang_extra_prayer_title(int extra_index) {
  if (extra_index < 0 || extra_index >= s_extra_count) return s_empty;
  return prv_get_string(IDX_EXTRA_TITLE(extra_index));
}

// ── Public API: prayer text ───────────────────────────────────────────────────

const char *lang_prayer_text(PrayerType type) {
  if (type == PRAYER_ANNOUNCE_MYSTERY) return s_empty; /* use lang_mystery_intro() */
  if (type >= PRAYER_COUNT) return s_empty;

  int8_t bp = s_prayer_to_blob[type];
  if (bp < 0) return s_empty;

  /* Hot prayers: return cached pointer */
  if (type == PRAYER_OUR_FATHER) return s_hot_our_father ? s_hot_our_father : s_empty;
  if (type == PRAYER_HAIL_MARY)  return s_hot_hail_mary  ? s_hot_hail_mary  : s_empty;
  if (type == PRAYER_GLORY_BE)   return s_hot_glory_be   ? s_hot_glory_be   : s_empty;

  return prv_get_string(IDX_PRAYER_TEXT(bp));
}

const char *lang_extra_prayer_text(int extra_index) {
  if (extra_index < 0 || extra_index >= s_extra_count) return s_empty;
  return prv_get_string(IDX_EXTRA_TEXT(extra_index));
}

void lang_pack_release_cold(void) {
  /* Under Option A (uncompressed, blob in RAM) cold strings are pointers
     into s_blob — nothing to free.  s_cold_buf is only used by future
     compression options that malloc a separate buffer per cold string. */
  if (s_cold_buf) { free(s_cold_buf); s_cold_buf = NULL; }
}

// ── Public API: prayer drawer ─────────────────────────────────────────────────

/* qsort comparator for PrayerDrawerEntry by title */
static int prv_drawer_cmp(const void *a, const void *b) {
  const PrayerDrawerEntry *ea = (const PrayerDrawerEntry *)a;
  const PrayerDrawerEntry *eb = (const PrayerDrawerEntry *)b;
  return strcmp(ea->title, eb->title);
}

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

int lang_list_count(void) {
  return s_lang_list_count;
}

const LangListEntry *lang_list_get(int index) {
  if (index < 0 || index >= s_lang_list_count) return NULL;
  return &s_lang_list[index];
}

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
