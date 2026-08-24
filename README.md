# Catholic Rosary

A Pebble smartwatch app for praying the Holy Rosary, with full rosary tracking, daily Mass readings, and a prayer reference drawer.

## Features

- **Rosary Tracker** — step through the entire Rosary sequence with haptic feedback on
  every physical bead; visual bead-by-bead progress on screen
- **Traditional & Complete Modes** — Traditional advances one physical bead per Tracker
  press, just like praying with beads in hand; Complete stops at every individual prayer on
  the Tracker too. The Reader always shows every prayer's full text in both modes — the
  mode only changes how many presses the Tracker needs per bead
- **All Four Mysteries** — Joyful, Sorrowful, Glorious, Luminous; auto-selected by day of week
- **Daily Readings** — Mass readings from [Universalis](http://universalis.com) via the
  phone: a per-day menu headed by the liturgical day/saint, with each reading (1st Reading,
  Psalm, 2nd Reading, Gospel Acclamation, Gospel) openable on its own, plus a 7-day picker
- **Prayer Drawer** — reference any rosary prayer at any time (all platforms except Aplite)
- **Multi-language prayers** — English (American), English (Traditional), and Latin;
  selectable from the watch (Settings → Appearance → Language) or the phone app. English is
  built in and works offline; other languages fetch prayer texts from the phone on demand
- **Themes** — Dark, Light, and Color (mystery-specific bead colors)
- **Adjustable font size** — Small, Medium, or Large prayer text in the Reader, settable
  from the watch's Settings menu or the companion phone app
- **Vibration levels** — Off, Low (subtle taps), or High, previewed as you cycle the setting
- **Dark Praying** — optionally keep the screen unlit while advancing beads in the Tracker
  (Traditional mode), for praying in the dark
- **Organized settings** — mirrored on watch and phone as two groups: Appearance
  (language, theme, text size) and Praying (auto-advance, Fatima Prayer, vibration,
  rosary mode, dark praying)

## Platforms

Aplite, Diorite, Basalt, Emery, Chalk, Gabbro

> **Note:** Original Pebble (Aplite) runs a simplified experience. The Rosary Tracker's
> bead progress works fully, but the Prayer Text Reader isn't available on that hardware,
> so prayer text and the Prayer Drawer can't be displayed there, and the Daily Readings
> menu is hidden entirely.

## Controls

| Button | Tracker | Reader |
|--------|---------|--------|
| Down | Next bead | Scroll down / next prayer |
| Up | Previous bead | Scroll up |
| Up (long) | Go to start of section | — |
| Select | Open prayer text | Back |
| Back | Save & exit | Back |

## Building

```bash
cd catholic-rosary
pebble build
pebble install --emulator emery
```

## References

- Daily Readings source: [Universalis](http://universalis.com) — liturgical readings for the Roman Rite
- Inspired by: [Catholic Daily](https://github.com/bobkingof12vs/Catholic-Daily) by bobkingof12vs — a PebbleJS-based Catholic daily prayers app that pioneered the Universalis integration and algorithmic bead drawing approach on Pebble
