# Changelog

All notable changes to Catholic Rosary will be documented in this file.

## Roadmap

Small improvements planned for upcoming 1.x releases (subject to change):

- **1.4**
  - Populate the Prayer Drawer's Extra Prayers (Memorare, Prayer to St. Michael, Anima
    Christi, Angelus) — the slot already exists in the pack format and download path,
    just unused.
  - Show liturgical color or feast rank alongside the Daily Readings day title.
- **1.5**
  - Daily prayer reminder via Pebble's timeline/wakeup API, configurable only from the
    phone (choice of weekdays and time).
  - Stats screen at the end of the Rosary menu: streak counter, prayers in the last
    week/month.

## [1.3.0] - 2026-08-25

### Added

- **Four new prayer languages — Spanish, French, Italian, German** — join English
  (American), English (Traditional), and Latin, selectable from the watch (Settings →
  Appearance → Language) or the phone app.
- **Menus, tracker, and Daily Readings structure now localize**, not just prayer text.
  The watch batch-fetches a small "chrome strings" blob from the phone once per
  non-builtin language — main menu labels, the Rosary sub-menu (mystery family names,
  day-of-week hints, "Resume"/"Today's Mystery"), the Tracker's Jump-to menu and
  "Rosary complete" screen, and the Daily Readings menu (day picker, section labels).
  English stays fully compiled-in and offline, and also serves as the fallback shown
  before a fetch completes (e.g. right after launch) or if one never does. Not
  available on Aplite (no Reader window, consistent with the rest of the download path).
- **First-run Traditional/Complete explainer** — shown once, the first time the Rosary
  sub-menu is opened, explaining how the two modes differ before the user picks a
  mystery. Reuses the Reader window (static text, no network) so it looks and scrolls
  consistently with the rest of the app; not shown on Aplite (no Reader window there).
- **Rosary sub-menu's mode shortcut now opens the full Praying settings** instead of
  just toggling Rosary Mode in place — every Praying setting (Auto-advance, Fatima
  Prayer, Vibration, Rosary Mode, Dark Praying) is reachable from there now, not just
  the mode.
- **Daily Readings content now comes from [Evangelizo.org](https://evangelizo.org)
  for every language**, not just Spanish/French/Italian/German — its public reader feed
  serves an open CORS header, so it doesn't need the JSONP workaround Universalis'
  feed requires. Latin has no Evangelizo lectionary of its own, so it falls back to
  English text (same as both English variants, which already shared identical readings
  — this isn't part of the traditional/modern prayer-wording split). Universalis is now
  disabled (commented out, not deleted, in `src/pkjs/index.js`) rather than removed
  outright, so English can be switched back to it later if ever needed. Evangelizo's
  feed has no separate Gospel Acclamation text, so that row is hidden on every day for
  every language, same as any other section that genuinely isn't available.

### Fixed

- **Settings could silently revert a watch-only change.** The phone's config page always
  opened pre-filled from whatever was last *saved on the phone*, not the watch's actual
  current settings — so changing something only on the watch (Settings menu, or the
  Rosary sub-menu's mode shortcut) and later opening the phone app and pressing Save
  without touching that field would quietly undo it. The watch now reports its current
  settings to the phone on every launch/reconnect and after every local change, and the
  phone stores them into Clay's own settings storage, so the config page reflects
  reality the next time it's opened.
- Switching between Settings categories (Appearance/Praying/About) without leaving the
  Settings window could show a stale category's rows instead of the one just tapped.
- Mystery names, the Rosary/Prayer Drawer's prayer titles, and `lang_ui()`'s strings
  (Introduction/Conclusion/Resume/day abbreviations/etc.) never actually checked a
  non-English language at all — always English regardless of the selected language.
  Fixed alongside the chrome-strings work above.

### Known gaps

- The Settings menu's own internal labels (category names, individual setting rows) and
  Reader error messages (Bluetooth/timeout/parse errors) are still English-only,
  deliberately deferred.
- No formal confirmation from Evangelizo.org that redistributing their feed content in
  this app is acceptable — their reader endpoint is openly documented and clearly meant
  for embedding (open CORS, a public "try it online" page), which is a strong signal but
  not a substitute for asking; worth following up on directly.

## [1.2.0] - 2026-08-23

### Added

- **Working multi-language prayers** — the bundled language packs (English American,
  English Traditional, Latin) are now actually used: selecting a language from the new
  watch submenu (Settings → Appearance → Language) or the phone's Prayer Language select
  (previously cosmetic — nothing ever read it) persists the choice on the watch. Prayer
  texts, titles, and mystery introductions in non-English languages are fetched from the
  phone on demand through a new PrayerRequest/PrayerTitle/PrayerResponse protocol, with
  the Reader's existing loading/retry UI covering the wait; English remains compiled in
  and fully offline. Menus, tracker labels, and mystery names stay English for now.
- **Vibration levels** — the on/off toggle became Off / Low / High. High keeps the
  original pulses; Low plays much subtler taps (~40 ms per bead). Cycling the setting on
  the watch plays the small-bead pulse at the new level as a preview. Existing saved
  settings migrate automatically (on → High).
- **Dark Praying** — new Praying setting: in Traditional mode, keeps the screen unlit
  while advancing beads in the Tracker, for praying in the dark. Reverts automatically on
  leaving the Tracker, changing mode, or exiting the app. Gated behind a
  FEATURE_DARK_PRAYING compile/config flag so it can be removed cleanly if firmware
  testing shows the backlight can't be suppressed.

### Changed

- **Daily Readings restructured** — opening Daily Readings now shows a menu for the day
  directly: the header is the liturgical day/saint title from Universalis (drawn with a
  custom multi-line header so long feast names wrap instead of clipping), one row per
  available reading — 1st Reading, Psalm, 2nd Reading, Gospel Acclamation, Gospel, with
  unavailable ones hidden — and a "Choose Day" row opening the 7-day picker (today by
  default). Each day is fetched from Universalis once and cached on the phone; selecting
  a reading transfers just that section. Readings now lead with their scripture
  reference, and psalm/acclamation responses are marked with an "R: " prefix.
- **Settings reorganized on both sides** — the phone config groups settings into
  Appearance (Prayer Language, Color Theme, Text Size) and Praying (Auto-advance, Fatima
  Prayer, Vibration, Rosary Mode — new on the phone — and Dark Praying). The watch
  Settings screen became a two-level menu: Appearance / Praying / About categories, each
  opening its own submenu; About shows the version at a glance.
- **Daily Readings removed on Aplite** — it never could display content there (no Reader
  window); the menu entry is gone instead of silently doing nothing.

### Fixed

- Message-key protocol cleanup: the dormant meta/prayer download path's hand-defined key
  numbers collided with real keys (including a vestigial SettingRosaryMode=10015 clashing
  with PingRequest); all keys are now properly declared in package.json and the dead
  metadata path was removed.

## [1.1.6] - 2026-08-22

### Fixed

- **Daily Readings failed on real hardware** ("No response from phone") while working in
  the emulator. Root cause: Universalis serves its JSONP payload without CORS headers, so
  the phone companion app's webview-based XHR silently blocked the response on real
  devices (the emulator's XHR runs on the dev machine and isn't subject to the same
  restriction). The fetch now falls back to classic JSONP `<script>` injection — exempt
  from CORS — whenever XHR is blocked, and drives XHR completion off
  `onreadystatechange` with a manual JS timeout instead of `onload`/`xhr.timeout` events
  that PebbleKit JS's on-device XHR may never fire.
- Distinct watch-side error messages for each Daily Readings failure mode ("Phone not
  connected", "No response from phone", "Couldn't send request", HTTP/network/parse
  errors with details), instead of loading forever or a single generic error.

### Changed

- All diagnostic tooling added while chasing this bug (Settings → "Test Phone Connection"
  ping round-trip on the watch, the "Diagnostics" Universalis test button in the phone
  config page, and the pkjs ping responder) is now compiled out of normal builds behind a
  `TESTING` flag, off by default (`src/c/rosary_data.h` for the watch, matching `TESTING`
  constants in `src/pkjs/index.js` and `src/pkjs/config.js` for the phone).

Versions 1.1.1–1.1.5 were unreleased diagnostic iterations of this investigation.

## [1.1.0] - 2026-08-21

### Added

- **Phone-side font size setting** — "Prayer Text Size" in the companion app's Settings
  page (Small/Medium/Large), synced with the on-watch Font Size setting the same way
  Theme and Auto-advance already are.
- **Quick Rosary Mode toggle** — repeated at the end of the Rosary menu for fast access,
  alongside the existing Settings entry.
- **Cross glyph** — the Sign of the Cross, both at the start of the Introduction and the
  end of the Conclusion, now shows a drawn cross on the Tracker instead of a text label.
- **Round-screen scroll indicators** — small up/down arrows next to the bead ring, shown
  only when there's more prayer text in that direction, replacing the native edge-shadow
  (which didn't follow the ring's true circular boundary).

### Changed

- **Traditional mode now only affects the Tracker.** The Reader shows every individual
  prayer's full text in both modes; Traditional mode only changes how many presses the
  Tracker needs per physical bead (Complete stops on every prayer there too).
- The Tracker's next-unbeaded-prayer subtitle hint (Traditional mode) now takes priority
  over the Announce Mystery reflection prompt whenever both would otherwise apply, and now
  also covers the Sign of the Cross and the last Hail Mary of every decade.
- The round-screen bead ring shows the same fixed set of physical beads in Traditional and
  Complete mode, matching the rect bead strip.
- The Tracker's prayer name/counter/subtitle block now uses the same dynamic,
  content-aware layout on round and rect screens alike, instead of rect using fixed
  spacing regardless of which parts actually had text.
- Prayer Drawer entries no longer show the bead ring/tracker, since they aren't tied to an
  active Rosary session.

### Fixed

- **Daily Readings didn't work at all** — a watch/phone message-key mismatch meant
  responses were silently dropped before ever reaching the screen; separately, the
  phone-side parser used the wrong Universalis JSON field names and shape, and left some
  HTML entities undecoded in the fetched text.
- **Diorite showed no prayer text** — it was incorrectly grouped with Aplite (which has no
  Reader window at all) in a flash-saving text-stripping macro.
- Occasional garbled Tracker title (e.g. just "1") caused by an unvalidated persisted
  Mystery value after a resume.
- Long mystery/decade names silently clipped on chalk's narrower round screen; assorted
  round-screen layout, title-marquee sizing, and scroll-arrow positioning fixes.
- Reader title bar background could mismatch its text color in Daily Readings mode.
- Round-screen Reader content had a stray gap under the title bar, and the bead ring could
  render behind Reader content instead of in front of it.
- Prayer name text's descenders (g, y, j, ...) could render clipped against the line below.

## [1.0.0] - 2026-08-20

Initial release.

### Added

- **Rosary Tracker** — round (bead ring) and rectangular (bead column + strip) layouts,
  with a bead-by-bead progress display for the full Rosary sequence: Sign of the Cross,
  Apostles' Creed, the Introduction, all five decades of the selected Mystery, and the
  closing prayers.
- **Traditional & Complete Rosary Modes** — Traditional advances one physical bead per
  button press; Complete gives every individual prayer (Our Father, Glory Be, Fatima,
  Apostles' Creed, etc.) its own screen in the Reader, useful for praying every word
  slowly or learning the Rosary. The bead ring/column/strip always shows the same fixed
  set of physical beads regardless of mode. Switchable from Settings or, for quick access,
  from the bottom of the Rosary menu.
- **All Four Mysteries** — Joyful, Sorrowful, Glorious, Luminous — with "Today's Mystery"
  auto-selected by day of week, a jump-to-section menu, and resume support for an
  in-progress Rosary.
- **Prayer Text Reader** — scrollable prayer text with a loading animation and automatic
  retry on failed fetches; auto-advance to the next prayer at the bottom of the text; an
  end-of-prayer marker so it's clear when Down will move to the next prayer; adjustable
  font size (Small/Medium/Large); and a title bar that automatically scrolls (marquee)
  when a prayer or mystery name is too wide to fit.
- **Haptic Feedback** — a distinct pulse pattern when moving to a new physical bead
  (double pulse for large beads and the last Hail Mary of a decade, short pulse for other
  Hail Marys), silent on steps that share a bead with the previous one.
- **Daily Readings** — today's Mass readings (and up to 6 days ahead) fetched from
  [Universalis](http://universalis.com) via the companion phone app.
- **Prayer Drawer** — reference any Rosary prayer directly, without starting a Rosary.
- **Settings** — Language, Fatima Prayer on/off, Vibration on/off, Theme (Dark/Light/Color),
  Font Size, Auto-advance (Off/Next/Next+Open), Rosary Mode, and bead direction
  (clockwise/counter-clockwise, round screens).
- **Multi-language support** — language packs delivered over Bluetooth from the companion
  phone app.
- **Custom app icon.**
- **Multi-platform support** — Aplite, Diorite, Basalt, Chalk, Emery, Gabbro. Aplite runs a
  simplified, tracker-only experience (see README platform notes).
