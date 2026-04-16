#include "rosary_data.h"
#include "lang_pack.h"
#include <pebble.h>
#include <time.h>

// ── Sequence Table ────────────────────────────────────────────────────────────
// 77 steps: Intro(3) + 5×Decade(14) + Conclusion(4)
// mystery_index 0..4 for decade steps, NO_MYSTERY for intro/conclusion

const RosaryStep g_sequence[ROSARY_SEQ_LEN] = {
  // ── INTRO (global_step=1, local_total=3) ──────────────────────────────────
  { PRAYER_SIGN_OF_CROSS,       1, 0, 3, 0, NO_MYSTERY },
  { PRAYER_OPENING_INVOCATION,  1, 1, 3, 0, NO_MYSTERY },
  { PRAYER_GLORY_BE,            1, 2, 3, 0, NO_MYSTERY },

  // ── DECADE 1 (global_step=2, local_total=14, mystery_index=0) ─────────────
  { PRAYER_ANNOUNCE_MYSTERY, 2,  0, 14, 0, 0 },
  { PRAYER_OUR_FATHER,       2,  1, 14, 0, 0 },
  { PRAYER_HAIL_MARY,        2,  2, 14, 1, 0 },
  { PRAYER_HAIL_MARY,        2,  3, 14, 2, 0 },
  { PRAYER_HAIL_MARY,        2,  4, 14, 3, 0 },
  { PRAYER_HAIL_MARY,        2,  5, 14, 4, 0 },
  { PRAYER_HAIL_MARY,        2,  6, 14, 5, 0 },
  { PRAYER_HAIL_MARY,        2,  7, 14, 6, 0 },
  { PRAYER_HAIL_MARY,        2,  8, 14, 7, 0 },
  { PRAYER_HAIL_MARY,        2,  9, 14, 8, 0 },
  { PRAYER_HAIL_MARY,        2, 10, 14, 9, 0 },
  { PRAYER_HAIL_MARY,        2, 11, 14, 10, 0 },
  { PRAYER_GLORY_BE,         2, 12, 14, 0, 0 },
  { PRAYER_FATIMA,           2, 13, 14, 0, 0 },

  // ── DECADE 2 (global_step=3, mystery_index=1) ─────────────────────────────
  { PRAYER_ANNOUNCE_MYSTERY, 3,  0, 14, 0, 1 },
  { PRAYER_OUR_FATHER,       3,  1, 14, 0, 1 },
  { PRAYER_HAIL_MARY,        3,  2, 14, 1, 1 },
  { PRAYER_HAIL_MARY,        3,  3, 14, 2, 1 },
  { PRAYER_HAIL_MARY,        3,  4, 14, 3, 1 },
  { PRAYER_HAIL_MARY,        3,  5, 14, 4, 1 },
  { PRAYER_HAIL_MARY,        3,  6, 14, 5, 1 },
  { PRAYER_HAIL_MARY,        3,  7, 14, 6, 1 },
  { PRAYER_HAIL_MARY,        3,  8, 14, 7, 1 },
  { PRAYER_HAIL_MARY,        3,  9, 14, 8, 1 },
  { PRAYER_HAIL_MARY,        3, 10, 14, 9, 1 },
  { PRAYER_HAIL_MARY,        3, 11, 14, 10, 1 },
  { PRAYER_GLORY_BE,         3, 12, 14, 0, 1 },
  { PRAYER_FATIMA,           3, 13, 14, 0, 1 },

  // ── DECADE 3 (global_step=4, mystery_index=2) ─────────────────────────────
  { PRAYER_ANNOUNCE_MYSTERY, 4,  0, 14, 0, 2 },
  { PRAYER_OUR_FATHER,       4,  1, 14, 0, 2 },
  { PRAYER_HAIL_MARY,        4,  2, 14, 1, 2 },
  { PRAYER_HAIL_MARY,        4,  3, 14, 2, 2 },
  { PRAYER_HAIL_MARY,        4,  4, 14, 3, 2 },
  { PRAYER_HAIL_MARY,        4,  5, 14, 4, 2 },
  { PRAYER_HAIL_MARY,        4,  6, 14, 5, 2 },
  { PRAYER_HAIL_MARY,        4,  7, 14, 6, 2 },
  { PRAYER_HAIL_MARY,        4,  8, 14, 7, 2 },
  { PRAYER_HAIL_MARY,        4,  9, 14, 8, 2 },
  { PRAYER_HAIL_MARY,        4, 10, 14, 9, 2 },
  { PRAYER_HAIL_MARY,        4, 11, 14, 10, 2 },
  { PRAYER_GLORY_BE,         4, 12, 14, 0, 2 },
  { PRAYER_FATIMA,           4, 13, 14, 0, 2 },

  // ── DECADE 4 (global_step=5, mystery_index=3) ─────────────────────────────
  { PRAYER_ANNOUNCE_MYSTERY, 5,  0, 14, 0, 3 },
  { PRAYER_OUR_FATHER,       5,  1, 14, 0, 3 },
  { PRAYER_HAIL_MARY,        5,  2, 14, 1, 3 },
  { PRAYER_HAIL_MARY,        5,  3, 14, 2, 3 },
  { PRAYER_HAIL_MARY,        5,  4, 14, 3, 3 },
  { PRAYER_HAIL_MARY,        5,  5, 14, 4, 3 },
  { PRAYER_HAIL_MARY,        5,  6, 14, 5, 3 },
  { PRAYER_HAIL_MARY,        5,  7, 14, 6, 3 },
  { PRAYER_HAIL_MARY,        5,  8, 14, 7, 3 },
  { PRAYER_HAIL_MARY,        5,  9, 14, 8, 3 },
  { PRAYER_HAIL_MARY,        5, 10, 14, 9, 3 },
  { PRAYER_HAIL_MARY,        5, 11, 14, 10, 3 },
  { PRAYER_GLORY_BE,         5, 12, 14, 0, 3 },
  { PRAYER_FATIMA,           5, 13, 14, 0, 3 },

  // ── DECADE 5 (global_step=6, mystery_index=4) ─────────────────────────────
  { PRAYER_ANNOUNCE_MYSTERY, 6,  0, 14, 0, 4 },
  { PRAYER_OUR_FATHER,       6,  1, 14, 0, 4 },
  { PRAYER_HAIL_MARY,        6,  2, 14, 1, 4 },
  { PRAYER_HAIL_MARY,        6,  3, 14, 2, 4 },
  { PRAYER_HAIL_MARY,        6,  4, 14, 3, 4 },
  { PRAYER_HAIL_MARY,        6,  5, 14, 4, 4 },
  { PRAYER_HAIL_MARY,        6,  6, 14, 5, 4 },
  { PRAYER_HAIL_MARY,        6,  7, 14, 6, 4 },
  { PRAYER_HAIL_MARY,        6,  8, 14, 7, 4 },
  { PRAYER_HAIL_MARY,        6,  9, 14, 8, 4 },
  { PRAYER_HAIL_MARY,        6, 10, 14, 9, 4 },
  { PRAYER_HAIL_MARY,        6, 11, 14, 10, 4 },
  { PRAYER_GLORY_BE,         6, 12, 14, 0, 4 },
  { PRAYER_FATIMA,           6, 13, 14, 0, 4 },

  // ── CONCLUSION (global_step=7, local_total=4) ─────────────────────────────
  { PRAYER_HAIL_HOLY_QUEEN,   7, 0, 4, 0, NO_MYSTERY },
  { PRAYER_CLOSING_DIALOGUE,  7, 1, 4, 0, NO_MYSTERY },
  { PRAYER_LITANY_OF_LORETO,  7, 2, 4, 0, NO_MYSTERY },
  { PRAYER_SIGN_OF_CROSS,     7, 3, 4, 0, NO_MYSTERY },
};

// ── Helpers ──────────────────────────────────────────────────────────────────

MysteryType get_smart_mystery(void) {
  time_t t = time(NULL);
  struct tm *now = localtime(&t);
  switch (now->tm_wday) {
    case 0: // Sunday
    case 3: // Wednesday
      return MYSTERY_GLORIOUS;
    case 1: // Monday
    case 6: // Saturday
      return MYSTERY_JOYFUL;
    case 2: // Tuesday
    case 5: // Friday
      return MYSTERY_SORROWFUL;
    case 4: // Thursday
    default:
      return MYSTERY_LUMINOUS;
  }
}

static char s_day_label[32];

const char *get_day_mystery_label(void) {
  MysteryType m = get_smart_mystery();
  time_t t = time(NULL);
  struct tm *now = localtime(&t);
  snprintf(s_day_label, sizeof(s_day_label), "%s: %s",
           lang_ui_day(now->tm_wday),
           lang_mystery_family_short(m));
  return s_day_label;
}
