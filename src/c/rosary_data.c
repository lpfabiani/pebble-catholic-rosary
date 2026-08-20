#include "rosary_data.h"
#include "lang_pack.h"
#include <pebble.h>
#include <time.h>

// ── Chapter type map ──────────────────────────────────────────────────────────
// 7 chapters: intro(0), decade×5(1–5), conclusion(6)

const uint8_t g_rosary_chapters[ROSARY_NUM_CHAPTERS] = {
  CHAPTER_TYPE_INTRO,
  CHAPTER_TYPE_DECADE,
  CHAPTER_TYPE_DECADE,
  CHAPTER_TYPE_DECADE,
  CHAPTER_TYPE_DECADE,
  CHAPTER_TYPE_DECADE,
  CHAPTER_TYPE_CONCLUSION,
};

// ── Chapter prayer sequences ──────────────────────────────────────────────────

// Intro: Sign of Cross + Apostles' Creed share the cross bead in Traditional
// mode (BEAD_NONE on Apostles' Creed means it has no separate physical bead).
// In Complete mode the BEAD_NONE step is still shown as a regular stop.
static const RosaryStepDef s_intro[] = {
  {PRAYER_SIGN_OF_CROSS,   BEAD_CROSS},
  {PRAYER_APOSTLES_CREED,  BEAD_NONE},
  {PRAYER_OUR_FATHER,      BEAD_BIG},
  {PRAYER_HAIL_MARY,       BEAD_SMALL},
  {PRAYER_HAIL_MARY,       BEAD_SMALL},
  {PRAYER_HAIL_MARY,       BEAD_SMALL},
  {PRAYER_GLORY_BE,        BEAD_NONE},
};

static const RosaryStepDef s_decade[] = {
  {PRAYER_ANNOUNCE_MYSTERY, BEAD_BIG},
  {PRAYER_OUR_FATHER,       BEAD_NONE},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_HAIL_MARY,        BEAD_SMALL},
  {PRAYER_GLORY_BE,         BEAD_NONE},
  {PRAYER_FATIMA,           BEAD_NONE},
};

static const RosaryStepDef s_conclusion[] = {
  {PRAYER_HAIL_HOLY_QUEEN,   BEAD_BIG},
  {PRAYER_CLOSING_DIALOGUE,  BEAD_NONE},
  {PRAYER_LITANY_OF_LORETO,  BEAD_NONE},
  {PRAYER_SIGN_OF_CROSS,     BEAD_NONE},
};

const RosaryStepDef * const g_chapter_structure[CHAPTER_TYPE_COUNT] = {
  s_intro,
  s_decade,
  s_conclusion,
};

const uint8_t g_chapter_structure_len[CHAPTER_TYPE_COUNT] = {
  (uint8_t)(sizeof(s_intro)      / sizeof(s_intro[0])),
  (uint8_t)(sizeof(s_decade)     / sizeof(s_decade[0])),
  (uint8_t)(sizeof(s_conclusion) / sizeof(s_conclusion[0])),
};

// ── rosary_seq_len / rosary_get_step ─────────────────────────────────────────

/**
 * @brief Return the effective chapter type for chapter ch.
 * @details Simply indexes g_rosary_chapters[] — there is now a single unified
 *          array per chapter type for both Traditional and Complete modes.
 * @param ch Chapter index 0–(ROSARY_NUM_CHAPTERS-1).
 * @return CHAPTER_TYPE_* value for that chapter.
 */
static inline uint8_t prv_chapter_type(uint8_t ch) {
  return g_rosary_chapters[ch];
}

/**
 * @brief Return the active sequence length for the current rosary_mode setting.
 * @details Sums g_chapter_structure_len[] over all chapters.  Both Traditional
 *          and Complete modes use the same arrays; the mode only affects rendering.
 * @return Total number of steps in the full rosary sequence.
 */
uint16_t rosary_seq_len(void) {
  uint16_t total = 0;
  for (uint8_t ch = 0; ch < ROSARY_NUM_CHAPTERS; ch++)
    total += g_chapter_structure_len[prv_chapter_type(ch)];
  return total;
}

/**
 * @brief Fill a RosaryStep from a flat sequence index.
 * @details Walks chapter boundaries to locate the chapter and local step for
 *          seq_index, then populates all RosaryStep fields including bead_type
 *          (for the current step) and next_bead_type (for the following step,
 *          or BEAD_NONE when at the last step of the sequence).  Hail Mary
 *          counters are computed by scanning the chapter array.  If seq_index
 *          is out of range, clamps to the last valid step.
 * @param seq_index Flat sequence position (0..rosary_seq_len()-1).
 * @param out       Output struct to populate; must not be NULL.
 * @return void
 */
void rosary_get_step(uint16_t seq_index, RosaryStep *out) {
  uint16_t remaining = seq_index;
  uint16_t seq_total = 0;
  for (uint8_t ch = 0; ch < ROSARY_NUM_CHAPTERS; ch++) {
    uint8_t ctype = prv_chapter_type(ch);
    uint8_t len   = g_chapter_structure_len[ctype];
    seq_total += len;
    if (remaining < len) {
      uint8_t ls = (uint8_t)remaining;
      const RosaryStepDef *arr = g_chapter_structure[ctype];

      out->chapter_index = ch;
      out->local_step    = ls;
      out->local_total   = len;
      out->prayer_type   = (PrayerType)arr[ls].prayer;
      out->bead_type     = arr[ls].has_a_bead;
      out->mystery_index = (ctype == CHAPTER_TYPE_DECADE) ? (ch - 1) : NO_MYSTERY;

      // Next step bead type: look at next position in same chapter, or first of next
      if (ls + 1 < len) {
        out->next_bead_type = arr[ls + 1].has_a_bead;
      } else {
        // Find first step of the next chapter
        uint8_t next_ch = ch + 1;
        if (next_ch < ROSARY_NUM_CHAPTERS) {
          uint8_t nctype = prv_chapter_type(next_ch);
          out->next_bead_type = g_chapter_structure[nctype][0].has_a_bead;
        } else {
          out->next_bead_type = BEAD_NONE;  // last step of the rosary
        }
      }

      if (out->prayer_type == PRAYER_HAIL_MARY) {
        uint8_t hm_count = 0, hm_total = 0;
        for (uint8_t k = 0; k < len; k++) {
          if (arr[k].prayer == PRAYER_HAIL_MARY) {
            hm_total++;
            if (k <= ls) hm_count++;
          }
        }
        out->hail_mary_count = hm_count;
        out->hail_mary_total = hm_total;
      } else {
        out->hail_mary_count = 0;
        out->hail_mary_total = 0;
      }
      return;
    }
    remaining -= len;
  }
  // seq_index out of range — clamp to last valid step
  rosary_get_step(rosary_seq_len() - 1, out);
}

// ── Helpers ──────────────────────────────────────────────────────────────────

const char * const g_mystery_short_names[MYSTERY_COUNT] = {
  /* MYSTERY_JOYFUL     */ "Joyful",
  /* MYSTERY_SORROWFUL  */ "Sorrowful",
  /* MYSTERY_GLORIOUS   */ "Glorious",
  /* MYSTERY_LUMINOUS   */ "Luminous",
};

/**
 * @brief Return the MysteryType recommended for the current day of the week.
 * @details Traditional day-mystery mapping: Sun/Wed=Glorious, Mon/Sat=Joyful,
 *          Tue/Fri=Sorrowful, Thu=Luminous.
 * @return Recommended MysteryType for today.
 */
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

/**
 * @brief Format a "Day: Mystery" label string for the current day.
 * @details Writes to a static buffer in the form "Monday: Joyful".
 * @return Pointer to the static label buffer.
 */
const char *get_day_mystery_label(void) {
  MysteryType m = get_smart_mystery();
  time_t t = time(NULL);
  struct tm *now = localtime(&t);
  snprintf(s_day_label, sizeof(s_day_label), "%s: %s",
           lang_ui_day(now->tm_wday),
           lang_mystery_family_short(m));
  return s_day_label;
}
