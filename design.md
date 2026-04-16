# Application Design: Catholic Rosary for Pebble

## Information Architecture

The app follows a hierarchical flow designed for one-handed operation using physical buttons.

### Main Menu

A `SimpleMenuLayer` with three sections:

**Section "Rosary":**
- **Resume** *(only visible when a rosary is in progress)* — subtitle shows position e.g. "Joyful 2.4", "Introduction", "Conclusion"
- **Today's Mystery** — smart selection based on day of week; subtitle shows e.g. "Mon: Joyful"
- **Joyful** — subtitle "Mon / Sat"
- **Sorrowful** — subtitle "Tue / Fri"
- **Glorious** — subtitle "Wed / Sun"
- **Luminous** — subtitle "Thursday"

**Section "Reference":**
- **Prayer Drawer** — opens alphabetical list of all prayers

**Section "App":**
- **Settings** — opens the settings sub-window

### Settings Window

A `SimpleMenuLayer` showing all configurable options. Pressing Select on any item cycles to the next value and saves immediately. Settings:

| Setting | Options | Default |
|---|---|---|
| Language | Cycles through available packs from phone | English (American) |
| Fatima Prayer | On / Off | On |
| Vibration | On / Off | On |
| Theme | Dark / Light / Color | Dark |
| Auto-advance | Off / Next / Next+Open | Off |

- **Language option is disabled** when phone is not connected.
- Language change does **not** trigger a download until the settings screen is left.

### The Tracker (Active Prayer State)

- **Left column (18px)**: Simplified rosary shape drawn vertically. Sections colored by completion: completed = dark gray filled, current = yellow filled, future = outline only. Layout top→bottom: Decade 5, 4, 3, 2, 1, Introduction, Conclusion, Crucifix.
- **Right column (12px)**: Vertical bead strip — small circles for the local section steps. Same completed/current/future coloring, per-prayer-type colors on color screens.
- **Header**: Shows "Joyful 1", "Sorrowful 3" etc. (mystery family + 1-based mystery number), or "Introduction" / "Conclusion".
- **Center**: Prayer name (large), bead counter ("4 / 10" for Hail Marys), subtitle ("Pause for reflection" for mystery announcements).

**Vibration feedback on Down button:**
- Long pulse at section boundaries (`local_step == 0` or `local_step == local_total - 1`)
- Short pulse on all other steps
- Disabled when `vibration_enabled = false`

### The Reader (Text Reference)

- Opened via Select from the Tracker, or from the Prayer Drawer.
- **When from Tracker**: left rosary column + right bead strip visible; content area narrowed accordingly. Pressing Down at end of prayer auto-advances to next prayer and reloads reader.
- **When from Prayer Drawer**: full-width content area, no side columns.
- Always shows a vertical scroll progress bar on the right edge of the text area.
- Title bar shows localized prayer name (or mystery name for mystery announcements).
- For mystery announcement steps: shows the scripture introduction passage for that mystery.
- Font: `FONT_KEY_GOTHIC_18`.
- Text layer height: 4000px virtual, measured and trimmed per prayer.

### Prayer Drawer

Standalone alphabetical list of all Rosary prayers for non-Rosary reference. Also shows `extra_prayers` from the language pack (prayers not part of the sequence but included in the pack).

---

## Interaction Model (Button Mapping)

| Button | Tracker | Reader |
|---|---|---|
| Back | Exit to Main Menu (saves state) | Close (return to Tracker or Drawer) |
| Up | Previous bead | Scroll up |
| Up (hold 700ms) | Jump to first step of current section | — |
| Select | Open Reader | Close (return to Tracker or Drawer) |
| Down | Next bead | Scroll down / auto-advance at end |

**Auto-advance in Reader (from Tracker only):**
- At end of prayer → advance Tracker to next bead and reload Reader with next prayer
- At last step of rosary → pop back to Tracker
- From Prayer Drawer → Down only scrolls, never advances

---

## Visual & Platform Specifications

**Current target:** Emery (Pebble Time 2, 200×228, color rectangular). Other platforms deferred.

### Color scheme
- Background: Black
- Header text: Light gray
- Prayer name: White
- Counter: Yellow
- Subtitle: Dark gray
- Completed beads/sections: Dark gray filled
- Current bead/section: Yellow filled (color screens) / White filled (B&W)
- Future beads/sections: Dark gray outline only

### Per-prayer-type colors (color screens, bead strip)
- Sign of Cross: Yellow
- Opening Invocation: Light Gray
- Announce Mystery: Cyan
- Our Father: Magenta
- Hail Mary: Tiffany Blue
- Glory Be: Orange
- Fatima: Melon
- Hail Holy Queen: Yellow
- Closing Dialogue: Light Gray
- Litany of Loreto: Cadet Blue

### Theme options (configurable)
- **Dark**: Black background (default)
- **Light**: White background
- **Color**: Mystery-specific color themes (Joyful: White/Gold, Sorrowful: Purple, Glorious: Yellow/White, Luminous: Light Blue)

---

## Rosary Structure

Source: [Vatican — The Mysteries of the Rosary](https://www.vatican.va/special/rosary/documents/misteri_en.html)

**Sequence: 77 steps total**

### Intro (Global Step 1, 3 steps)
1. Sign of the Cross
2. Opening Invocation: "O God, come to my aid..."
3. Glory Be

### Each Decade × 5 (Global Steps 2–6, 14 steps each)
1. Announce Mystery (pause for reflection)
2. Our Father
3. Hail Mary × 10
4. Glory Be
5. Fatima Prayer *(optional — skipped if `fatima_included = false`)*

### Conclusion (Global Step 7, 4 steps)
1. Hail Holy Queen
2. Closing Dialogue
3. Litany of Loreto *(name only in Tracker; full text in Reader)*
4. Sign of the Cross

> **Note:** The Vatican structure does not include an Apostles' Creed, opening Our Father, or 3 opening Hail Marys. The opening invocation + Glory Be replaces those elements.

### Mystery Names

**Joyful Mysteries** (Mon / Sat):
1. The Annunciation
2. The Visitation
3. The Nativity
4. The Presentation in the Temple
5. The Finding of Jesus in the Temple

**Sorrowful Mysteries** (Tue / Fri):
1. The Agony in the Garden
2. The Scourging at the Pillar
3. The Crowning with Thorns
4. The Carrying of the Cross
5. The Crucifixion

**Glorious Mysteries** (Wed / Sun):
1. The Resurrection
2. The Ascension
3. The Descent of the Holy Spirit
4. The Assumption of Mary
5. The Coronation of Mary

**Luminous Mysteries** (Thu):
1. The Baptism of Jesus
2. The Wedding at Cana
3. The Proclamation of the Kingdom
4. The Transfiguration
5. The Institution of the Eucharist

### Day-of-Week Logic
- Mon / Sat → Joyful
- Tue / Fri → Sorrowful
- Wed / Sun → Glorious
- Thu → Luminous

---

## State Persistence

### Rosary Progress (keys 1–4)
Saved on every bead advance and on Back. Restored on Resume.

| Key | Value |
|---|---|
| 1 `PERSIST_KEY_HAS_STATE` | 1 if in progress |
| 2 `PERSIST_KEY_MYSTERY` | MysteryType enum |
| 3 `PERSIST_KEY_SEQ_INDEX` | uint16 step index |
| 4 `PERSIST_KEY_LANGUAGE` | PrayerLanguage enum (legacy) |

State is **cleared** when the last step is reached (rosary complete), preventing spurious Resume prompt.

### App Settings (key 5)
`persist_write_data(PERSIST_KEY_SETTINGS, &g_settings, sizeof(AppSettings))`

Fields: `language`, `auto_advance`, `theme`, `fatima_included`, `vibration_enabled`.

### Language Pack (keys 10–30)
See Language Pack section below.

---

## Language Pack System

### Overview

Prayer texts, mystery names, and UI strings are **not compiled into the app**. They are downloaded from the phone as a compressed language pack and cached in persistent storage on the watch. The watch operates fully offline using the cached pack.

Existing hardcoded prayer/string code is preserved in the source, wrapped in `#ifdef USE_HARDCODED_STRINGS` blocks.

### Phone-Side File Structure

```
src/pkjs/
  index.js
  config.js
  lang_manifest.json       ← lists all available languages
  lang_en_us.json          ← English (American)
  lang_en_trad.json        ← English (Traditional)
  lang_la.json             ← Latin
  lang_es.json             ← Spanish (example future language)
```

### Manifest Format (`lang_manifest.json`)

```json
{
  "languages": [
    { "code": "en-us", "name": "English (American)", "file": "lang_en_us.json" },
    { "code": "la",    "name": "Latin",               "file": "lang_la.json"   },
    { "code": "es",    "name": "Español",             "file": "lang_es.json"   }
  ]
}
```

### Language Pack Format (`lang_XX.json`)

```json
{
  "metadata": {
    "language_code": "es",
    "language_name": "Español",
    "version": 1
  },
  "ui": {
    "introduction":    "Introducción",
    "conclusion":      "Conclusión",
    "pause_reflection":"Pausa para reflexión",
    "resume":          "Continuar",
    "today_mystery":   "Misterio de hoy",
    "rosary":          "Rosario",
    "prayer_drawer":   "Oraciones",
    "all_rosary_prayers": "Todas las oraciones",
    "days":            ["Dom","Lun","Mar","Mié","Jue","Vie","Sáb"]
  },
  "mysteries": {
    "joyful": {
      "name":  "Misterios Gozosos",
      "short": "Gozosos",
      "mysteries": [
        { "name": "La Anunciación",  "intro": "En el sexto mes..." },
        ...
      ]
    },
    "sorrowful": { ... },
    "glorious":  { ... },
    "luminous":  { ... }
  },
  "prayers": {
    "sign_of_cross":      { "title": "Señal de la Cruz",    "text": "En el nombre del Padre..." },
    "opening_invocation": { "title": "Invocación inicial",  "text": "Dios mío, ven en mi auxilio..." },
    "glory_be":           { "title": "Gloria",              "text": "Gloria al Padre..." },
    "our_father":         { "title": "Padre Nuestro",       "text": "Padre nuestro que estás en el cielo..." },
    "hail_mary":          { "title": "Ave María",           "text": "Dios te salve, María..." },
    "fatima":             { "title": "Oración de Fátima",   "text": "Oh Jesús mío..." },
    "hail_holy_queen":    { "title": "Salve Regina",        "text": "Dios te salve, Reina..." },
    "closing_dialogue":   { "title": "Diálogo final",       "text": "V. Ruega por nosotros..." },
    "litany_of_loreto":   { "title": "Letanías de Loreto",  "text": "Señor, ten piedad..." }
  },
  "extra_prayers": [
    {
      "id":    "apostles_creed",
      "title": "Credo de los Apóstoles",
      "text":  "Creo en Dios Padre todopoderoso..."
    }
  ]
}
```

**Required keys:** all `ui.*` except `prayer_drawer` and `all_rosary_prayers` (optional); all `mysteries.*`; all `prayers.*` except `fatima` (optional). If `fatima` is missing and `fatima_included = true`, an error is shown.

**`extra_prayers`** is optional. Entries appear in the Prayer Drawer only, not in the rosary sequence.

### Validation

**JS side (before transmitting):**
- JSON parses without error
- All required keys present and non-empty
- All mystery arrays have exactly 5 entries
- `ui.days` has exactly 7 entries
- If any check fails: log error, do not transmit, watch keeps previous pack

**Watch side (after receiving all chunks):**
- CRC32 computed over received data matches `PackHeader.crc32`
- If mismatch: retry up to 3 times
- After 3 failures: show error screen requiring user acknowledgement
  - If previous pack exists: keep it, offer Back to continue
  - If no previous pack: offer Back to exit app only

### Storage Options (Analysis)

Three approaches were evaluated. Sizes are measured from actual language pack files (83 strings, ~11KB raw per language).

| Option | Compressed size | Keys needed | RAM peak | Decoder code | Status |
|---|---|---|---|---|---|
| **A — Uncompressed + offset table** | ~11.6KB | 47 keys | ~2.5KB (1 string) | None | **✅ IMPLEMENTED** |
| B — Custom dictionary tokens | ~9.0KB (23% ratio) | 37 keys | ~3KB (dict+string) | ~100 lines C | Deferred |
| C — zlib deflate (uzlib decoder) | ~4.5KB (61% ratio) | 19 keys | **~11.5KB (48% heap)** | ~2KB C (uzlib) | Rejected |

**Option A (Uncompressed) — current implementation:**
- No decoder code on the watch.
- Full blob (`malloc`'d at `lang_pack_init`) stays in RAM for the session: ~11KB of the 24KB heap.
- All string access is a pointer into the blob — zero decode cost.
- Offset table (83 × `uint16_t` = 166 bytes) prepended to the blob enables O(1) random access.
- Uses persist keys 11–57 (47 data keys × 248B = 11,648B capacity).
- If RAM proves too tight in benchmarking, migrate to Option B (same JS serialiser structure, add decoder).

**Option B (Custom dictionary) — deferred:**
- JS builds a per-pack token table of the most-repeated substrings (greedy n-gram selection).
- Strings encoded with 2-byte escape sequences referencing token IDs.
- Dictionary block (≤512B) prepended to the compressed blob; loaded into static RAM at init.
- Hot prayers (Our Father, Hail Mary, Glory Be) decoded once at init and kept in RAM.
- Cold prayers decoded into a `malloc`/`free` buffer per Reader open/close.
- 37 persist keys (≤9,216B capacity). Prototype in `src/pkjs/langs/compress_proto.js`.

**Option C (zlib / uzlib) — rejected:**
- zlib achieves 61% compression (4.5KB), fitting in the original 20 keys.
- Fatal flaw: deflate is not random-access. The only viable decode strategy is to decompress
  the entire 11KB blob at startup → 48% of the 24KB Pebble heap consumed before any UI allocates.
- Per-string independent deflate blocks compress poorly (50 of 83 strings *expand*; total 7.4KB,
  needs 30 keys — over budget). Ruled out on RAM grounds.

### Transfer Protocol

**Message keys (in addition to existing settings keys):**
```
PackRequest      Watch → Phone   { language_code: "es" }
PackHeader       Phone → Watch   { version, total_chunks, total_size, crc32, language_code }
PackChunk        Phone → Watch   { chunk_index, data[] }
PackAck          Watch → Phone   { chunk_index }   — confirms chunk, request next; -1 = already up to date
PackNack         Watch → Phone   { chunk_index }   — chunk corrupted, resend same
```

**Protocol flow:**
1. Watch sends `PackRequest { language_code }`
2. Phone sends `PackHeader`
3. Watch checks version vs. cached:
   - Same version → sends `PackAck(-1)`, transfer ends
   - Newer or no cache → sends `PackAck(0)`, transfer begins
4. Phone sends `PackChunk(0)`, waits for ACK/NACK
5. Watch ACKs each chunk; phone sends next
6. After last chunk: watch verifies CRC32
   - Pass → commit to persistent storage, dismiss loading screen
   - Fail → send `PackNack` for chunk 0 (retry signal), phone resends from start
7. Phone timeout: 10 seconds of no ACK = transfer abandoned, phone cleans up

**Chunk size:** 248 bytes data + 8 bytes metadata = 256 bytes per persist key.

**Persist key layout (Option A — uncompressed):**
- Key 10: `LangPackHeader` (32-byte struct: version, num_strings, total_data_bytes, crc32, language_code)
- Keys 11–57: sequential 248-byte data chunks
  - Chunk 0 (key 11): start of blob = offset table (83 × uint16_t = 166 bytes) + first string bytes
  - Remaining chunks: continuation of string data

**Storage sizing (measured, Option A):**
- Raw string blob: ~11,481B (en-us), ~11,832B (en-trad), ~10,818B (la)
- Plus 166B offset table = ~11,647B total per pack
- Keys needed: 47 of the 47 available (keys 11–57) — fits with ~1B headroom for en-trad
- Note: en-trad is the largest pack; if a future language exceeds 11,648B, move to keys 11–60

### RAM Model (Option A — Uncompressed)

```
Static — blob (loaded at lang_pack_init, freed at lang_pack_deinit):
  s_blob[~11,600B]             full string blob, malloc'd once

Hot pointers (into s_blob, no extra alloc):
  s_hot_our_father             ~291B string
  s_hot_hail_mary              ~210B string
  s_hot_glory_be               ~144B string

Cold strings (also pointers into s_blob under Option A — no extra malloc):
  Litany text                  ~2,453B (largest)
  Mystery intros               ~200–400B each

Peak heap usage: ~11.6KB of 24KB available (48%)
Acceptable if UI layers + font cache stay under ~12KB combined.
Benchmark before committing to Option A long-term.
```

### Download Triggers

All four triggers show the loading animation screen:

1. First launch (no cached pack)
2. App launch and phone reports newer version than cached
3. User changes language in watch settings and leaves settings screen
4. User changes language in phone Clay settings

### Language List Delivery

The available language list is delivered alongside settings via AppMessage as a pipe-delimited string:

```
"en-us|English (American)|es|Español|la|Latin"
```

New message key: `LangList`. Stored in persist on the watch. Settings menu language picker reads from stored list. Picker disabled if phone not connected.

### Loading Screen

- Shown on all download triggers
- Animated icon during transfer (no text message)
- Dismissed automatically on successful pack commit
- On failure after 3 retries: replaced by static error screen requiring acknowledgement

### First Launch

- Phone is expected to be in range (app just installed from phone)
- Loading screen shown immediately
- Default language: English American (used if loading screen is somehow bypassed)
- No rosary can be started until first pack is received

---

## Metadata for Developers

- **Target platform:** Emery (200×228 color rectangular). Other platforms deferred.
- **Window stack:** Menu → Tracker → Reader. All three windows created once at `init()` and reused.
- **Persistent storage:** Keys 1–5 for state/settings, key 6 for language list, keys 10–57 for language pack (key 10 = header, keys 11–57 = 47 data chunks × 248B = 11,648B). No hard total-bytes limit; Pebble flash allows hundreds of keys.
- **AppMessage buffer:** 256 bytes inbox, 64 bytes outbox (current); to be increased for pack transfer protocol.
- **Compiler flags:**
  - `USE_HARDCODED_STRINGS` — enables legacy hardcoded prayer texts (default off after localization implemented)
- **Language pack files** distributed with app in `src/pkjs/`. Adding a language = one new JSON file + one line in `lang_manifest.json`.
