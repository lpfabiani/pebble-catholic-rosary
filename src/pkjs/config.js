// Reads the version straight from package.json (same pattern already used elsewhere in
// this bundle for JSON requires, e.g. lang_manifest.json in index.js) so this label can't
// drift out of sync with an actual version bump.
var pkg = require('../../package.json');

// ── Diagnostics flag ──────────────────────────────────────────────────────────
// JS counterpart of the C-side TESTING macro (src/c/rosary_data.h) — flip them together
// with the TESTING flag in index.js. When true, appends the "Diagnostics" section below
// (Universalis connectivity test button, wired up by custom-clay.js — which no-ops
// gracefully when the section is absent). Off by default.
var TESTING = false;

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
        "defaultValue": "Prayer Language"
      },
      {
        "type": "select",
        "messageKey": "SettingLanguage",
        "defaultValue": "0",
        "label": "Prayer Language",
        "options": [
          { "label": "English (American)", "value": "0" },
          { "label": "English (Traditional)", "value": "1" },
          { "label": "Latin", "value": "2" }
        ]
      }
    ]
  },
  {
    "type": "section",
    "items": [
      {
        "type": "heading",
        "defaultValue": "Reader Behaviour"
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
      }
    ]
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
        "label": "Prayer Text Size",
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
    "items": [
      {
        "type": "heading",
        "defaultValue": "Prayers"
      },
      {
        "type": "toggle",
        "messageKey": "SettingFatimaIncluded",
        "label": "Include Fatima Prayer",
        "description": "Show the Fatima Prayer after each Glory Be. It is optional per the Vatican.",
        "defaultValue": true
      }
    ]
  },
  {
    "type": "section",
    "items": [
      {
        "type": "heading",
        "defaultValue": "Feedback"
      },
      {
        "type": "toggle",
        "messageKey": "SettingVibration",
        "label": "Vibration",
        "description": "Short pulse on each bead. Long pulse at the start and end of each decade.",
        "defaultValue": true
      }
    ]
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
