#!/usr/bin/env node
/**
 * Language pack validator for the Catholic Rosary Pebble app.
 * Usage: node validator.js [lang_file.json | --all]
 *
 * Validates:
 *   - JSON parses without error
 *   - All required keys present and non-empty
 *   - mysteries arrays have exactly 5 entries each
 *   - ui.days has exactly 7 entries
 *   - Each mystery entry has name and intro (non-empty)
 *   - Each required prayer has title and text (non-empty)
 *   - extra_prayers entries each have id, title, text
 */

const fs = require('fs');
const path = require('path');

const MYSTERY_FAMILIES = ['joyful', 'sorrowful', 'glorious', 'luminous'];

const REQUIRED_PRAYERS = [
  'sign_of_cross',
  'opening_invocation',
  'glory_be',
  'our_father',
  'hail_mary',
  'hail_holy_queen',
  'closing_dialogue',
  'litany_of_loreto'
];

const OPTIONAL_PRAYERS = ['fatima'];

const REQUIRED_UI_KEYS = [
  'introduction',
  'conclusion',
  'pause_reflection',
  'resume',
  'today_mystery',
  'rosary',
  'days'
];

// Optional UI keys (older packs may omit these)
const OPTIONAL_UI_KEYS = [
  'prayer_drawer', 'all_rosary_prayers',
  // "Chrome strings" (v1.3.0+): menu/tracker/readings-menu chrome, batch-fetched by the
  // watch once per language change (see ChromeRequest/ChromeResponse in src/c/lang_pack.c
  // and buildChromeResponse() in src/pkjs/index.js). Optional so older packs still load.
  'daily_readings', 'settings', 'jump_to', 'rosary_complete', 'praying', 'choose_day',
  'today', 'reading_1', 'reading_psalm', 'reading_2', 'reading_ga', 'reading_gospel',
  // Settings-menu chrome strings (v1.3.0 follow-up) — CS_* order in src/c/lang_pack.h.
  'settings_appearance', 'settings_about', 'settings_appearance_sub', 'settings_praying_sub',
  'settings_version', 'settings_language', 'settings_theme', 'settings_text_size',
  'settings_beads', 'theme_dark', 'theme_light', 'theme_color',
  'font_small', 'font_medium', 'font_large',
  'settings_auto_advance', 'value_off', 'value_on', 'auto_next', 'auto_next_open',
  'settings_fatima', 'settings_vibration', 'vib_low', 'vib_high',
  'settings_rosary_mode', 'mode_traditional', 'mode_complete', 'settings_dark_praying',
];

let errorCount = 0;
let warnCount  = 0;

function error(msg) {
  console.error(`  ERROR: ${msg}`);
  errorCount++;
}

function warn(msg) {
  console.warn(`  WARN:  ${msg}`);
  warnCount++;
}

function validatePack(filePath) {
  errorCount = 0;
  warnCount  = 0;

  console.log(`\nValidating: ${path.basename(filePath)}`);
  console.log('─'.repeat(60));

  // 1. File readable
  let raw;
  try {
    raw = fs.readFileSync(filePath, 'utf8');
  } catch (e) {
    error(`Cannot read file: ${e.message}`);
    return false;
  }

  // 2. JSON parse
  let pack;
  try {
    pack = JSON.parse(raw);
  } catch (e) {
    error(`JSON parse failed: ${e.message}`);
    return false;
  }

  // 3. metadata
  if (!pack.metadata) {
    error('Missing: metadata');
  } else {
    ['language_code', 'language_name', 'version'].forEach(k => {
      if (!pack.metadata[k]) error(`Missing or empty: metadata.${k}`);
    });
  }

  // 4. ui keys
  if (!pack.ui) {
    error('Missing: ui');
  } else {
    REQUIRED_UI_KEYS.forEach(k => {
      if (pack.ui[k] === undefined || pack.ui[k] === null) {
        error(`Missing: ui.${k}`);
      } else if (k === 'days') {
        if (!Array.isArray(pack.ui.days)) {
          error('ui.days must be an array');
        } else if (pack.ui.days.length !== 7) {
          error(`ui.days must have exactly 7 entries (found ${pack.ui.days.length})`);
        } else {
          pack.ui.days.forEach((d, i) => {
            if (typeof d !== 'string' || d.trim() === '') {
              error(`ui.days[${i}] is empty`);
            }
          });
        }
      } else if (typeof pack.ui[k] !== 'string' || pack.ui[k].trim() === '') {
        error(`Empty: ui.${k}`);
      }
    });

    OPTIONAL_UI_KEYS.forEach(k => {
      if (pack.ui[k] === undefined) {
        warn(`Optional ui.${k} not present`);
      }
    });
  }

  // 5. mysteries
  if (!pack.mysteries) {
    error('Missing: mysteries');
  } else {
    MYSTERY_FAMILIES.forEach(family => {
      if (!pack.mysteries[family]) {
        error(`Missing: mysteries.${family}`);
        return;
      }
      const fam = pack.mysteries[family];
      if (!fam.name || fam.name.trim() === '') error(`Empty: mysteries.${family}.name`);
      if (!fam.short || fam.short.trim() === '') error(`Empty: mysteries.${family}.short`);

      if (!Array.isArray(fam.mysteries)) {
        error(`mysteries.${family}.mysteries must be an array`);
        return;
      }
      if (fam.mysteries.length !== 5) {
        error(`mysteries.${family}.mysteries must have exactly 5 entries (found ${fam.mysteries.length})`);
      }
      fam.mysteries.forEach((m, i) => {
        if (!m.name || m.name.trim() === '') {
          error(`Empty: mysteries.${family}.mysteries[${i}].name`);
        }
        if (!m.intro || m.intro.trim() === '') {
          error(`Empty: mysteries.${family}.mysteries[${i}].intro`);
        }
      });
    });
  }

  // 6. prayers
  if (!pack.prayers) {
    error('Missing: prayers');
  } else {
    REQUIRED_PRAYERS.forEach(key => {
      if (!pack.prayers[key]) {
        error(`Missing: prayers.${key}`);
        return;
      }
      if (!pack.prayers[key].title || pack.prayers[key].title.trim() === '') {
        error(`Empty: prayers.${key}.title`);
      }
      if (!pack.prayers[key].text || pack.prayers[key].text.trim() === '') {
        error(`Empty: prayers.${key}.text`);
      }
    });

    OPTIONAL_PRAYERS.forEach(key => {
      if (!pack.prayers[key]) {
        warn(`Optional prayer '${key}' not present (will be unavailable)`);
      } else {
        if (!pack.prayers[key].title || pack.prayers[key].title.trim() === '') {
          error(`Empty: prayers.${key}.title`);
        }
        if (!pack.prayers[key].text || pack.prayers[key].text.trim() === '') {
          error(`Empty: prayers.${key}.text`);
        }
      }
    });
  }

  // 7. extra_prayers (optional section)
  if (pack.extra_prayers !== undefined) {
    if (!Array.isArray(pack.extra_prayers)) {
      error('extra_prayers must be an array');
    } else {
      pack.extra_prayers.forEach((ep, i) => {
        if (!ep.id    || ep.id.trim()    === '') error(`Empty: extra_prayers[${i}].id`);
        if (!ep.title || ep.title.trim() === '') error(`Empty: extra_prayers[${i}].title`);
        if (!ep.text  || ep.text.trim()  === '') error(`Empty: extra_prayers[${i}].text`);
      });
    }
  }

  // Result
  console.log('');
  if (errorCount === 0 && warnCount === 0) {
    console.log('  ✓ VALID — no errors, no warnings');
  } else if (errorCount === 0) {
    console.log(`  ✓ VALID — ${warnCount} warning(s)`);
  } else {
    console.log(`  ✗ INVALID — ${errorCount} error(s), ${warnCount} warning(s)`);
  }

  return errorCount === 0;
}

function validateManifest(manifestPath) {
  console.log(`\nValidating manifest: ${path.basename(manifestPath)}`);
  console.log('─'.repeat(60));

  let raw;
  try {
    raw = fs.readFileSync(manifestPath, 'utf8');
  } catch (e) {
    console.error(`  ERROR: Cannot read manifest: ${e.message}`);
    return null;
  }

  let manifest;
  try {
    manifest = JSON.parse(raw);
  } catch (e) {
    console.error(`  ERROR: Manifest JSON parse failed: ${e.message}`);
    return null;
  }

  if (!manifest.languages || !Array.isArray(manifest.languages)) {
    console.error('  ERROR: manifest.languages must be an array');
    return null;
  }

  manifest.languages.forEach((lang, i) => {
    ['code', 'name', 'file'].forEach(k => {
      if (!lang[k] || lang[k].trim() === '') {
        console.error(`  ERROR: languages[${i}].${k} missing or empty`);
      }
    });
  });

  console.log(`  ✓ Manifest OK — ${manifest.languages.length} language(s) listed`);
  return manifest;
}

// ─── Main ────────────────────────────────────────────────────────────────────

const args = process.argv.slice(2);
const langsDir = path.dirname(path.resolve(__filename));
const manifestPath = path.join(langsDir, 'lang_manifest.json');

let filesToCheck = [];

if (args.includes('--all') || args.length === 0) {
  // Validate manifest first, then all listed files
  const manifest = validateManifest(manifestPath);
  if (manifest) {
    filesToCheck = manifest.languages.map(l => path.join(langsDir, l.file));
  }
} else {
  // Validate only the specified file(s)
  filesToCheck = args.map(a => path.resolve(a));
}

let allValid = true;
filesToCheck.forEach(f => {
  const ok = validatePack(f);
  if (!ok) allValid = false;
});

console.log('\n' + '═'.repeat(60));
if (allValid) {
  console.log('All packs VALID.');
  process.exit(0);
} else {
  console.log('One or more packs INVALID. Fix errors above before transmitting.');
  process.exit(1);
}
