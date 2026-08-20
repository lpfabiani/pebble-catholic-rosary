# Changelog

All notable changes to Catholic Rosary will be documented in this file.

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
