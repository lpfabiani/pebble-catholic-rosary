module.exports = [
  {
    "type": "heading",
    "defaultValue": "Catholic Rosary Settings"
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
