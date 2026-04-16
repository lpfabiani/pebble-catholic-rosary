# Catholic Rosary

A Pebble smartwatch app for praying the Holy Rosary, with full rosary tracking, daily Mass readings, and a prayer reference drawer.

## Features

- **Rosary Tracker** — step through all 77 beads with haptic feedback; visual bead progress on screen
- **All Four Mysteries** — Joyful, Sorrowful, Glorious, Luminous; auto-selected by day of week
- **Daily Readings** — fetches today's Mass readings from [Universalis](http://universalis.com) via the phone
- **Prayer Drawer** — reference any rosary prayer at any time (color platforms)
- **Themes** — Dark, Light, and Color (mystery-specific bead colors)
- **Multi-language** — language packs delivered over Bluetooth from the companion app

## Platforms

Aplite, Diorite, Basalt, Emery, Chalk, Gabbro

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
