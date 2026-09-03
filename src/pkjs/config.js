// Reads the version straight from package.json (same pattern already used elsewhere in
// this bundle for JSON requires, e.g. lang_manifest.json in index.js) so this label can't
// drift out of sync with an actual version bump.
var pkg = require('../../package.json');

// ── Feature flags ─────────────────────────────────────────────────────────────
// TESTING: JS counterpart of the C-side TESTING macro (src/c/rosary_data.h) — flip them
// together with the TESTING flag in index.js. When true, appends the "Diagnostics"
// section below (Universalis connectivity test button, wired up by custom-clay.js —
// which no-ops gracefully when the section is absent). Off by default.
var TESTING = false;
// FEATURE_DARK_PRAYING: JS counterpart of the C-side FEATURE_DARK_PRAYING macro — flip
// together. Gates the "Dark Praying" toggle in the Praying section.
var FEATURE_DARK_PRAYING = true;

var prayingItems = [
  {
    "type": "heading",
    "defaultValue": "Praying"
  },
  {
    "type": "select",
    "messageKey": "SettingAutoAdvance",
    "defaultValue": "0",
    "label": "Auto-Advance on Down",
    "description": "What happens when Down is pressed at the end of a prayer text.",
    "options": [
      { "label": "Off — return to Tracker only", "value": "0" },
      { "label": "Advance to next bead", "value": "1" },
      { "label": "Advance and open next prayer", "value": "2" }
    ]
  },
  {
    "type": "toggle",
    "messageKey": "SettingFatimaIncluded",
    "label": "Include Fatima Prayer",
    "description": "Show the Fatima Prayer after each Glory Be. It is optional per the Vatican.",
    "defaultValue": true
  },
  {
    "type": "select",
    "messageKey": "SettingVibration",
    "defaultValue": "2",
    "label": "Vibration",
    "description": "Pulse on each bead, stronger at the start and end of each decade. Low is a subtler tap.",
    "options": [
      { "label": "Off", "value": "0" },
      { "label": "Low", "value": "1" },
      { "label": "High", "value": "2" }
    ]
  },
  {
    "type": "select",
    "messageKey": "SettingRosaryMode",
    "defaultValue": "0",
    "label": "Rosary Mode",
    "description": "Complete stops on every prayer; Traditional advances one press per physical bead. Changing this restarts any Rosary in progress.",
    "options": [
      { "label": "Traditional", "value": "0" },
      { "label": "Complete", "value": "1" }
    ]
  }
];

if (FEATURE_DARK_PRAYING) {
  prayingItems.push({
    "type": "toggle",
    "messageKey": "SettingDarkPraying",
    "label": "Dark Praying",
    "description": "In Traditional mode, keep the screen unlit while advancing beads in the Tracker — for praying in the dark without the backlight flashing.",
    "defaultValue": false
  });
}

var config = [
  {
    "type": "heading",
    "defaultValue": "Catholic Rosary Settings"
  },
  {
    "type": "text",
    "defaultValue": "Version " + pkg.version
  },
  {
    "type": "text",
    "defaultValue": "Configure your prayer language and app behaviour."
  },
  {
    "type": "section",
    "items": [
      {
        "type": "heading",
        "defaultValue": "Appearance"
      },
      {
        "type": "select",
        "messageKey": "SettingLanguage",
        "defaultValue": "0",
        "label": "Prayer Language",
        "options": [
          { "label": "English (American)", "value": "0" },
          { "label": "English (Traditional)", "value": "1" },
          { "label": "Latin", "value": "2" },
          { "label": "Español", "value": "3" },
          { "label": "Français", "value": "4" },
          { "label": "Italiano", "value": "5" },
          { "label": "Deutsch", "value": "6" }
        ]
      },
      {
        "type": "select",
        "messageKey": "SettingTheme",
        "defaultValue": "0",
        "label": "Color Theme",
        "options": [
          { "label": "Dark", "value": "0" },
          { "label": "Light", "value": "1" },
          { "label": "Color (mystery theme)", "value": "2" }
        ]
      },
      {
        "type": "select",
        "messageKey": "SettingFontSize",
        "defaultValue": "1",
        "label": "Text Size",
        "description": "Size of the prayer text shown in the Reader.",
        "options": [
          { "label": "Small", "value": "0" },
          { "label": "Medium", "value": "1" },
          { "label": "Large", "value": "2" }
        ]
      }
    ]
  },
  {
    "type": "section",
    "items": prayingItems
  },
  {
    "type": "submit",
    "defaultValue": "Save Settings"
  }
];

if (TESTING) {
  // Insert the Diagnostics section just before the trailing submit button.
  config.splice(config.length - 1, 0, {
    "type": "section",
    "items": [
      {
        "type": "heading",
        "defaultValue": "Diagnostics"
      },
      {
        "type": "text",
        "defaultValue": "If Daily Readings shows \"No response from phone\" on the watch, use this to test whether this phone can reach Universalis at all, independent of the watch/Bluetooth."
      },
      {
        "type": "button",
        "id": "testConnectionButton",
        "defaultValue": "Test Daily Readings Connection",
        "primary": true
      },
      {
        "type": "text",
        "id": "testConnectionResult",
        "defaultValue": "(not tested yet)"
      }
    ]
  });
}

module.exports = config;
