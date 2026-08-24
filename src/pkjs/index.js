/* Catholic Rosary — PebbleKit JS
 *
 * Responsibilities:
 *  1. Load the language manifest and serve language packs to the watch.
 *  2. Transfer settings + language list to the watch on every ready/connect.
 *  3. Handle PackRequest from the watch: serialise + chunk the requested pack
 *     and send it via the AppMessage chunk protocol.
 *  4. Forward Clay settings to the watch.
 *
 * Pack blob layout (uncompressed, Option A):
 *   [offset_table: num_strings × uint16_t LE]
 *   [string_data:  null-terminated UTF-8 strings in extraction order]
 *
 * String extraction order (must match lang_pack.c):
 *   0   ui.introduction
 *   1   ui.conclusion
 *   2   ui.pause_reflection
 *   3   ui.resume
 *   4   ui.today_mystery
 *   5   ui.rosary
 *   6   ui.prayer_drawer
 *   7   ui.all_rosary_prayers
 *   8…14  ui.days[0..6]
 *   15  mysteries.joyful.name
 *   16  mysteries.joyful.short
 *   17..26 mysteries.joyful.mysteries[0..4] name+intro (interleaved)
 *   27  mysteries.sorrowful.name  … (same pattern × 3 more families)
 *   63  prayers.sign_of_cross.title
 *   64  prayers.sign_of_cross.text
 *   … (9 prayers × 2 = 18 strings)
 *   81  extra_prayers[0].title
 *   82  extra_prayers[0].text
 *   … (up to 8 extra prayers)
 */

// ── Diagnostics flag ──────────────────────────────────────────────────────────
// JS counterpart of the C-side TESTING macro (src/c/rosary_data.h) — flip them together.
// When true, enables the diagnostic tooling used while debugging watch<->phone
// communication: the PingRequest AppMessage handler here, and the "Diagnostics" section
// (Universalis connectivity test button) in the Clay config page (src/pkjs/config.js).
// Off by default: the underlying Daily Readings bug is fixed.
var TESTING = false;

var Clay = require('@rebble/clay');
var clayConfig = require('./config');
var customClay = require('./custom-clay');
var clay = new Clay(clayConfig, customClay);

// ── Manifest & pack cache ─────────────────────────────────────────────────────

var manifest = null;   // loaded once
var packCache = {};    // { "en-us": { blob: Uint8Array, header: {...} }, ... }

var CHUNK_SIZE = 248;
var PACK_FORMAT_VERSION = 1;

// Prayer keys in the exact order used by lang_pack.c
var PRAYER_KEYS = [
  'sign_of_cross',
  'opening_invocation',
  'glory_be',
  'our_father',
  'hail_mary',
  'fatima',
  'hail_holy_queen',
  'closing_dialogue',
  'litany_of_loreto'
];

var MYSTERY_FAMILIES = ['joyful', 'sorrowful', 'glorious', 'luminous'];

// ── String extraction ─────────────────────────────────────────────────────────

function extractStrings(pack) {
  var strings = [];

  // UI strings (fixed order)
  var uiKeys = [
    'introduction', 'conclusion', 'pause_reflection', 'resume',
    'today_mystery', 'rosary', 'prayer_drawer', 'all_rosary_prayers'
  ];
  var ui = pack.ui || {};
  uiKeys.forEach(function(k) { strings.push(ui[k] || ''); });

  // ui.days[0..6]
  var days = ui.days || [];
  for (var d = 0; d < 7; d++) { strings.push(days[d] || ''); }

  // Mysteries
  MYSTERY_FAMILIES.forEach(function(fam) {
    var f = (pack.mysteries || {})[fam] || {};
    strings.push(f.name  || '');
    strings.push(f.short || '');
    var mysteries = f.mysteries || [];
    for (var m = 0; m < 5; m++) {
      var mystery = mysteries[m] || {};
      strings.push(mystery.name  || '');
      strings.push(mystery.intro || '');
    }
  });

  // Prayers (fixed order, title then text)
  var prayers = pack.prayers || {};
  PRAYER_KEYS.forEach(function(k) {
    var p = prayers[k] || {};
    strings.push(p.title || '');
    strings.push(p.text  || '');
  });

  // Extra prayers
  var extras = pack.extra_prayers || [];
  extras.forEach(function(ep) {
    strings.push(ep.title || '');
    strings.push(ep.text  || '');
  });

  return strings;
}

// ── Serialise pack to binary blob ─────────────────────────────────────────────

function serialisePack(pack) {
  var strings = extractStrings(pack);
  var n = strings.length;

  // Encode all strings to UTF-8 bytes + null terminator
  var encodedStrings = strings.map(function(s) {
    // Pebble JS environment: encode UTF-8 manually
    var bytes = [];
    for (var i = 0; i < s.length; i++) {
      var code = s.charCodeAt(i);
      if (code < 0x80) {
        bytes.push(code);
      } else if (code < 0x800) {
        bytes.push(0xC0 | (code >> 6), 0x80 | (code & 0x3F));
      } else {
        bytes.push(
          0xE0 | (code >> 12),
          0x80 | ((code >> 6) & 0x3F),
          0x80 | (code & 0x3F)
        );
      }
    }
    bytes.push(0); // null terminator
    return bytes;
  });

  // Build offset table (uint16_t LE per string, offset from start of string_data)
  var offsets = [];
  var offset = 0;
  encodedStrings.forEach(function(b) {
    offsets.push(offset);
    offset += b.length;
  });
  var stringDataLen = offset;

  // Total blob = offset_table + string_data
  var tableBytes = n * 2; // uint16_t per entry
  var totalBytes = tableBytes + stringDataLen;

  var blob = new Uint8Array(totalBytes);
  var pos = 0;

  // Write offset table (little-endian uint16)
  offsets.forEach(function(off) {
    blob[pos++] = off & 0xFF;
    blob[pos++] = (off >> 8) & 0xFF;
  });

  // Write string data
  encodedStrings.forEach(function(b) {
    b.forEach(function(byte) { blob[pos++] = byte; });
  });

  return blob;
}

// ── CRC32 ─────────────────────────────────────────────────────────────────────

function crc32(blob) {
  var crc = 0xFFFFFFFF;
  for (var i = 0; i < blob.length; i++) {
    crc ^= blob[i];
    for (var j = 0; j < 8; j++) {
      crc = (crc >>> 1) ^ (crc & 1 ? 0xEDB88320 : 0);
    }
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

// ── Manifest loading ──────────────────────────────────────────────────────────

function loadManifest() {
  try {
    manifest = require('./langs/lang_manifest.json');
    console.log('Manifest loaded: ' + manifest.languages.length + ' languages');
  } catch(e) {
    console.error('Failed to load manifest: ' + e);
    manifest = { languages: [] };
  }
}

function loadPack(langCode) {
  if (packCache[langCode]) return packCache[langCode];

  var langEntry = null;
  (manifest.languages || []).forEach(function(l) {
    if (l.code === langCode) langEntry = l;
  });
  if (!langEntry) {
    console.error('Unknown language code: ' + langCode);
    return null;
  }

  var pack;
  try {
    pack = require('./langs/' + langEntry.file);
  } catch(e) {
    console.error('Failed to load pack ' + langEntry.file + ': ' + e);
    return null;
  }

  var blob = serialisePack(pack);
  var checksum = crc32(blob);
  var numChunks = Math.ceil(blob.length / CHUNK_SIZE);

  var result = {
    blob:      blob,
    numChunks: numChunks,
    crc32:     checksum,
    numStrings: extractStrings(pack).length,
    version:   pack.metadata ? (pack.metadata.version || 1) : 1,
    langCode:  langCode
  };

  packCache[langCode] = result;
  console.log('Pack ' + langCode + ': ' + blob.length + 'B, ' +
              numChunks + ' chunks, CRC=0x' + checksum.toString(16));
  return result;
}

// ── Language list string ──────────────────────────────────────────────────────

function buildLangListString() {
  if (!manifest) return '';
  return manifest.languages.map(function(l) {
    return l.code + '|' + l.name;
  }).join('|');
}

// ── Settings delivery ─────────────────────────────────────────────────────────

function sendSettingsAndLangList() {
  var payload = {};

  // Copy Clay settings into payload (may fail on first launch before settings saved)
  try {
    var settings = clay.getSettings();
    Object.keys(settings).forEach(function(k) {
      payload[k] = settings[k];
    });
  } catch(e) {
    console.log('Clay getSettings not available yet, sending LangList only');
  }

  // Always append language list
  payload['LangList'] = buildLangListString();

  Pebble.sendAppMessage(payload,
    function() { console.log('Settings+LangList sent OK'); },
    function(e) { console.error('Settings send failed: ' + JSON.stringify(e)); }
  );
}

// ── Pack transfer state ───────────────────────────────────────────────────────

var s_transfer = null;  // active transfer state

function startTransfer(langCode) {
  var pack = loadPack(langCode);
  if (!pack) {
    console.error('Cannot start transfer: pack not found for ' + langCode);
    return;
  }

  s_transfer = {
    pack:    pack,
    timeout: null
  };

  // Send header first
  sendPackHeader(pack);
}

function sendPackHeader(pack) {
  // LangPackHeader fields (sent as individual keys):
  //   version, total_chunks, total_size, crc32_lo, crc32_hi, num_strings, lang_code
  // Since AppMessage values are int32, split crc32 into two uint16 parts.
  var payload = {};
  payload['PackHeader'] = 1; // signal: this is a header message
  payload['PackRequest'] = pack.version;           // reuse key: version
  payload['PackAck'] = pack.numChunks;             // reuse key: total_chunks
  payload['PackNack'] = pack.blob.length;          // reuse key: total_size
  // crc32 as two 16-bit halves packed into one int32
  payload['LangList'] = ((pack.crc32 & 0xFFFF) | ((pack.crc32 >>> 16) << 16)) | 0;
  // num_strings and lang_code are sent in PackChunk index -1 as a special init frame

  // Actually use a cleaner approach: send one AppMessage per logical field
  // The watch C code reads each key independently.
  sendHeaderMessage(pack);
}

// Cleaner header send — one structured message
function sendHeaderMessage(pack) {
  resetTimeout();

  // Encode lang_code as a byte array in PackChunk payload
  // We send the header as a PackHeader message with all fields.
  // The watch reads MESSAGE_KEY_PackHeader to know it's a header.
  // CRC32 is unsigned 32-bit. Pebble AppMessage int32 is signed, so values
  // >= 0x80000000 would be truncated. Send as two uint16 halves instead:
  //   PackNack  = low 16 bits  (0x0000..0xFFFF, always positive)
  //   LangList  = high 16 bits (0x0000..0xFFFF, always positive)
  // Watch reassembles: crc32 = (high << 16) | low
  var crcLo = pack.crc32 & 0xFFFF;
  var crcHi = (pack.crc32 >>> 16) & 0xFFFF;
  console.log('CRC split: full=0x' + pack.crc32.toString(16) + ' lo=0x' + crcLo.toString(16) + ' hi=0x' + crcHi.toString(16));

  var payload = {
    'PackHeader': pack.version,    // version (uint8)
    'PackRequest': pack.numChunks, // total_chunks
    'PackAck': pack.blob.length,   // total_data_bytes
    'PackNack': crcLo,             // crc32 low 16 bits
    'LangList': crcHi,             // crc32 high 16 bits (also num_strings sent separately)
    'PackChunk': pack.numStrings   // reuse PackChunk for num_strings in header msg
  };

  Pebble.sendAppMessage(payload,
    function() {
      console.log('PackHeader sent for ' + pack.langCode);
      armTimeout();
    },
    function(e) {
      console.error('PackHeader send failed: ' + JSON.stringify(e));
      s_transfer = null;
    }
  );
}

function sendChunk(chunkIndex) {
  if (!s_transfer) return;
  var pack = s_transfer.pack;
  if (chunkIndex >= pack.numChunks) {
    console.log('All chunks sent.');
    s_transfer = null;
    return;
  }

  resetTimeout();

  var start = chunkIndex * CHUNK_SIZE;
  var end   = Math.min(start + CHUNK_SIZE, pack.blob.length);
  var slice = pack.blob.slice(start, end);

  // Convert Uint8Array slice to regular Array for AppMessage
  var dataArr = Array.prototype.slice.call(slice);

  var payload = {
    'PackChunk': chunkIndex,
    'PackRequest': dataArr  // chunk data as byte array
  };

  Pebble.sendAppMessage(payload,
    function() {
      console.log('Chunk ' + chunkIndex + '/' + (pack.numChunks - 1) + ' sent');
      armTimeout();
    },
    function(e) {
      console.error('Chunk ' + chunkIndex + ' send failed: ' + JSON.stringify(e));
      s_transfer = null;
    }
  );
}

// ── Timeout ───────────────────────────────────────────────────────────────────

function armTimeout() {
  resetTimeout();
  if (!s_transfer) return;
  s_transfer.timeout = setTimeout(function() {
    console.log('Pack transfer timeout — abandoning');
    s_transfer = null;
  }, 10000);
}

function resetTimeout() {
  if (s_transfer && s_transfer.timeout) {
    clearTimeout(s_transfer.timeout);
    s_transfer.timeout = null;
  }
}

// ── AppMessage key indices ────────────────────────────────────────────────────
// Pebble SDK assigns numeric keys as (messageKeys array index + 10000).
// Watch→JS payload uses these numeric keys; JS→watch uses string names.
var KEY_LANG_LIST        = 10005;
var KEY_PACK_REQ         = 10006;
var KEY_PACK_HEADER      = 10007;
var KEY_PACK_CHUNK       = 10008;
var KEY_PACK_ACK         = 10009;
var KEY_PACK_NACK        = 10010;
var KEY_READINGS_REQUEST = 10011;
var KEY_READINGS_TITLE   = 10012;
var KEY_READINGS_TEXT    = 10013;
var KEY_PING_REQUEST     = 10015;
var KEY_READINGS_SECTION = 10019;
var KEY_PRAYER_REQUEST   = 10022;
var KEY_PRAYER_LANG      = 10023;

// ── Prayer serving (language packs) ──────────────────────────────────────────
/** Raw parsed pack JSON per language code (loadPack() returns a serialised blob for the
 *  legacy chunk-transfer protocol — the prayer server needs the structured JSON). */
var packJsonCache = {};

/** Return the raw pack JSON for a language code, or null if unknown/unloadable. */
function loadPackJson(langCode) {
  if (packJsonCache[langCode]) return packJsonCache[langCode];
  if (!manifest) loadManifest();

  var langEntry = null;
  ((manifest && manifest.languages) || []).forEach(function(l) {
    if (l.code === langCode) langEntry = l;
  });
  if (!langEntry) {
    console.error('loadPackJson: unknown language code ' + langCode);
    return null;
  }
  try {
    packJsonCache[langCode] = require('./langs/' + langEntry.file);
  } catch(e) {
    console.error('loadPackJson: failed to load ' + langEntry.file + ': ' + e);
    return null;
  }
  return packJsonCache[langCode];
}

// Prayer ID scheme (must match lang_prayer_id_* in src/c/lang_pack.c):
//   0..10   fixed prayers, in PrayerType enum order
//   100+f*10+m   mystery intro for family f (0-3), mystery m (0-4)
//   200+i   extra prayer i
// Fixed-prayer JSON keys in PrayerType enum order; announce_mystery (index 3) has no
// prayer text of its own (the watch requests the mystery intro id instead) → null.
var PRAYER_TYPE_KEYS = [
  'sign_of_cross', 'opening_invocation', 'glory_be', null /* announce_mystery */,
  'our_father', 'hail_mary', 'fatima', 'hail_holy_queen', 'closing_dialogue',
  'litany_of_loreto', 'apostles_creed',
];
var MYSTERY_FAMILY_KEYS = ['joyful', 'sorrowful', 'glorious', 'luminous'];

/**
 * Serve one prayer (title + text) from the bundled language packs.
 * Replies with PrayerTitle + PrayerResponse (echoing PrayerRequest so the watch can
 * match the reply to its pending id), or PrayerError code 1 when the id/language has
 * no text.
 */
function handlePrayerRequest(prayerId, langCode) {
  var title = null;
  var text  = null;

  var pack = loadPackJson(langCode);
  if (pack) {
    if (prayerId >= 0 && prayerId < PRAYER_TYPE_KEYS.length) {
      var key = PRAYER_TYPE_KEYS[prayerId];
      var prayer = key && pack.prayers ? pack.prayers[key] : null;
      if (prayer) { title = prayer.title; text = prayer.text; }
    } else if (prayerId >= 100 && prayerId < 200) {
      var fam = Math.floor((prayerId - 100) / 10);
      var mys = (prayerId - 100) % 10;
      var famKey = MYSTERY_FAMILY_KEYS[fam];
      var entry = famKey && pack.mysteries && pack.mysteries[famKey] &&
                  pack.mysteries[famKey].mysteries ? pack.mysteries[famKey].mysteries[mys] : null;
      if (entry) { title = entry.name; text = entry.intro; }
    } else if (prayerId >= 200 && prayerId < 300) {
      var extra = pack.extra_prayers ? pack.extra_prayers[prayerId - 200] : null;
      if (extra) { title = extra.title; text = extra.text; }
    }
  } else {
    console.error('handlePrayerRequest: no pack for ' + langCode);
  }

  if (text) {
    Pebble.sendAppMessage(
      { 'PrayerRequest': prayerId, 'PrayerTitle': title || '', 'PrayerResponse': text },
      function() { console.log('PrayerResponse sent OK (id=' + prayerId + ')'); },
      function(e) { console.error('PrayerResponse send failed: ' + JSON.stringify(e)); }
    );
  } else {
    console.error('handlePrayerRequest: no text for id=' + prayerId + ' lang=' + langCode);
    Pebble.sendAppMessage({ 'PrayerRequest': prayerId, 'PrayerError': 1 });
  }
}

// ── Daily Readings (Universalis) ──────────────────────────────────────────────
// Fetches Mass readings from universalis.com for a YYYYMMDD date string.
// API: https://universalis.com/Europe.England.Westminster/YYYYMMDD/jsonpmass.js
// Returns JSONP: universalisCallback({...}); — we strip the wrapper and parse the JSON.
// Readings/Psalm/Gospel each come back as a single object (not an array!) under
// Mass_R1 (first reading), Mass_R2 (second reading, Sundays/solemnities only),
// Mass_Ps (psalm), and Mass_G (gospel) — verified against a live response.
// Sends ReadingsTitle + ReadingsText to the watch (each max 512B due to message limit).

function decodeHtmlEntities(str) {
  return str
    .replace(/&amp;/g, '&')
    .replace(/&lt;/g, '<')
    .replace(/&gt;/g, '>')
    .replace(/&quot;/g, '"')
    .replace(/&#39;/g, "'")
    .replace(/&nbsp;/g, ' ')
    // Universalis uses hex numeric entities for typographic punctuation (curly quotes,
    // dashes, ellipsis); map the common ones to plain ASCII since Pebble's system fonts
    // don't reliably cover those Unicode code points.
    .replace(/&#x201[89];/gi, "'")
    .replace(/&#x201[cd];/gi, '"')
    .replace(/&#x201[34];/gi, '-')
    .replace(/&#x2026;/gi, '...')
    // Decimal numeric entities
    .replace(/&#(\d+);/g, function(m, d) {
      return String.fromCharCode(parseInt(d, 10));
    })
    // Any other hex numeric entities (fallback — may not render on Pebble's font)
    .replace(/&#x([0-9a-f]+);/gi, function(m, h) {
      return String.fromCharCode(parseInt(h, 16));
    });
}

function stripHtml(str) {
  // Remove all HTML tags
  return str.replace(/<[^>]*>/g, '');
}

// Daily Readings request timeout. The emulator's XHR runs on the dev machine's own network
// stack; on real hardware it runs inside the phone's companion app over the phone's
// WiFi/cellular connection, which can be far slower (or blocked at a level we can't see
// from here) — give it a generous but bounded window before giving up, so the watch shows
// a clear error instead of sitting on "Loading..." forever. This is a manual JS-level
// setTimeout rather than xhr.timeout/ontimeout — see the onreadystatechange comment below
// for why.
var READINGS_XHR_TIMEOUT_MS = 15000;

// Universalis serves its JSONP payload without an Access-Control-Allow-Origin header
// (verified against a live response), so in any CORS-enforcing JS environment — such as
// the WebView the phone's companion app runs pkjs in — a cross-origin XMLHttpRequest is
// blocked by the browser (onerror, status=0) even though the phone reached the server
// fine. The simulator's Node-based pkjs enforces no CORS, which is why XHR works there
// but not on real hardware. A <script> tag is exempt from CORS, and jsonpmass.js is a
// genuine JSONP endpoint that calls universalisCallback({...}) — so when a DOM is
// available we can always fall back to classic JSONP script injection.
function fetchViaJsonp(url, timeoutMs, onSuccess, onError) {
  var done = false;
  var timeoutHandle;
  var script = document.createElement('script');

  function finish(fn, arg) {
    if (done) return;
    done = true;
    clearTimeout(timeoutHandle);
    // Neutralise the fixed-name global callback and drop the script node.
    window.universalisCallback = function() {};
    if (script.parentNode) script.parentNode.removeChild(script);
    fn(arg);
  }

  window.universalisCallback = function(data) { finish(onSuccess, data); };
  timeoutHandle = setTimeout(function() { finish(onError, 'timeout'); }, timeoutMs);

  script.onerror = function() { finish(onError, 'script load error'); };
  script.src = url;
  (document.head || document.documentElement).appendChild(script);
}

// Parsed Universalis JSON per YYYYMMDD date — the watch's new menu flow asks once for
// the day's index (title + availability) and then once per reading the user opens, so
// each day is fetched from the network exactly once.
var readingsCache = {};

// Reading sections in protocol + liturgical order. The array index IS the protocol
// section id sent in ReadingsSection, and bit (1 << index) is set in ReadingsAvail —
// must match READINGS_SECTION_COUNT / s_reading_section_labels in src/c/window_menu.c.
// `response` marks sections whose <i> tags denote the congregation's response
// (psalm response / Alleluia), rendered as an "R: " prefix like Catholic-Daily does.
var READINGS_SECTIONS = [
  { field: 'Mass_R1', label: '1st Reading',  response: false },
  { field: 'Mass_Ps', label: 'Psalm',        response: true  },
  { field: 'Mass_R2', label: '2nd Reading',  response: false },
  { field: 'Mass_GA', label: 'Gospel Accl.', response: true  },
  { field: 'Mass_G',  label: 'Gospel',       response: false },
];

/**
 * Fetch and parse the Universalis JSONP payload for a date, with caching.
 * onSuccess(json) gets the parsed object; onFail(shortTitle, longText) gets a
 * watch-displayable error pair. Network strategy is unchanged from v1.1.6: XHR driven
 * by onreadystatechange with a manual timeout, falling back to CORS-exempt JSONP
 * script injection when the XHR is blocked (see fetchViaJsonp above).
 */
function fetchUniversalis(dateStr, onSuccess, onFail) {
  if (readingsCache[dateStr]) {
    onSuccess(readingsCache[dateStr]);
    return;
  }

  var url = 'https://universalis.com/Europe.England.Westminster/' + dateStr + '/jsonpmass.js';
  console.log('Fetching readings from: ' + url);

  function succeed(json) {
    readingsCache[dateStr] = json;
    onSuccess(json);
  }

  // The XHR either got no response or was blocked (a CORS block also lands here with
  // status=0). If a DOM is available, retry via JSONP script injection, which is exempt
  // from CORS; only report failure when that path fails too (or no DOM exists).
  function handleXhrFailure(why) {
    if (typeof document !== 'undefined' && typeof window !== 'undefined') {
      console.log('Readings XHR failed (' + why + '), falling back to JSONP script injection');
      fetchViaJsonp(url, READINGS_XHR_TIMEOUT_MS, succeed, function(reason) {
        console.error('Readings JSONP fallback failed: ' + reason);
        onFail('Network Error',
               'Could not reach universalis.com (XHR: ' + why + '; JSONP: ' + reason +
               '). Check the phone\'s internet connection (WiFi/cellular data).');
      });
    } else {
      console.error('Readings fetch failed (' + why + '), no DOM for JSONP fallback');
      onFail('Network Error',
             'Could not reach universalis.com (' + why + '). This can mean no internet ' +
             'connection on the phone, or the request was blocked.');
    }
  }

  var xhr = new XMLHttpRequest();
  var done = false;
  var timeoutHandle;

  // Ensures exactly one outcome is ever reported for this request, regardless of which
  // event fires (or races) below.
  function finish(fn, arg) {
    if (done) return;
    done = true;
    clearTimeout(timeoutHandle);
    fn(arg);
  }

  timeoutHandle = setTimeout(function() {
    finish(handleXhrFailure, 'timeout after ' + (READINGS_XHR_TIMEOUT_MS / 1000) + 's');
  }, READINGS_XHR_TIMEOUT_MS);

  xhr.open('GET', url);
  // Driven by onreadystatechange/readyState===4 rather than onload/onerror/xhr.timeout:
  // those rely on load-event support that PebbleKit JS's on-device XHR implementation
  // (distinct from the simulator's Node-based one) may not fire reliably. onreadystatechange
  // is the older, more universally-supported XHR signal — this mirrors the approach used by
  // Pebble.js's own bundled ajax helper. onerror is kept as a belt-and-suspenders fallback;
  // finish()'s done-guard makes it safe if both somehow fire.
  xhr.onreadystatechange = function() {
    if (xhr.readyState !== 4) return;
    finish(function() {
      if (xhr.status === 0) {
        handleXhrFailure('status=0, blocked or unreachable');
      } else if (xhr.status >= 200 && xhr.status < 300) {
        // Response is JSONP like: universalisCallback({...}); — strip the wrapper.
        var raw = xhr.responseText;
        var start = raw.indexOf('{');
        var end   = raw.lastIndexOf('}');
        try {
          if (start < 0 || end < 0) throw new Error('No JSON found');
          succeed(JSON.parse(raw.substring(start, end + 1)));
        } catch(e) {
          console.error('Readings parse error: ' + e);
          onFail('Parse Error', '' + e + '\n\nURL: ' + url);
        }
      } else {
        console.error('Readings fetch failed: HTTP ' + xhr.status);
        onFail('HTTP Error ' + xhr.status,
               'Server returned status ' + xhr.status + ' for:\n' + url);
      }
    });
  };
  xhr.onerror = function() { finish(handleXhrFailure, 'connection error'); };
  xhr.send();
}

/** The day/saint header line from a parsed Universalis object (capped for the watch). */
function readingsDayTitle(json, dateStr) {
  var title = dateStr.substring(4, 6) + '/' + dateStr.substring(6, 8) + '/' +
              dateStr.substring(0, 4);
  if (json.day) title = decodeHtmlEntities(stripHtml(json.day)) || title;
  if (title.length > 60) title = title.substring(0, 57) + '...';
  return title;
}

/** Availability bitmask: bit (1 << i) set when READINGS_SECTIONS[i] has text. */
function readingsAvailMask(json) {
  var mask = 0;
  for (var i = 0; i < READINGS_SECTIONS.length; i++) {
    var sec = json[READINGS_SECTIONS[i].field];
    if (sec && sec.text) mask |= (1 << i);
  }
  return mask;
}

/**
 * Handle a Daily Readings index request: reply with the day/saint title and the
 * availability bitmask for the date's readings.
 */
function handleReadingsIndexRequest(dateStr) {
  fetchUniversalis(dateStr, function(json) {
    var payload = {
      'ReadingsDay':   readingsDayTitle(json, dateStr),
      'ReadingsAvail': readingsAvailMask(json),
    };
    console.log('Readings index ready: ' + JSON.stringify(payload));
    Pebble.sendAppMessage(payload,
      function() { console.log('Readings index sent OK'); },
      function(e) { console.error('Readings index send failed: ' + JSON.stringify(e)); }
    );
  }, function(shortTitle, longText) {
    // The menu shows the short title as its header; details go to the log only.
    console.error('Readings index failed: ' + longText);
    Pebble.sendAppMessage({ 'ReadingsDay': shortTitle, 'ReadingsAvail': 0 });
  });
}

/**
 * Handle a request for one reading section: reply with ReadingsTitle (the section
 * label) and ReadingsText (scripture reference + processed text). In response-marked
 * sections (Psalm, Gospel Acclamation) Universalis wraps the congregation's response
 * in <i>...</i>; an "R: " prefix keeps that structure once tags are stripped.
 */
function handleReadingsSectionRequest(dateStr, sectionId) {
  var secDef = READINGS_SECTIONS[sectionId];
  if (!secDef) {
    Pebble.sendAppMessage({ 'ReadingsTitle': 'Error',
                            'ReadingsText': 'Unknown reading section ' + sectionId });
    return;
  }

  fetchUniversalis(dateStr, function(json) {
    var sec = json[secDef.field];
    if (!sec || !sec.text) {
      Pebble.sendAppMessage({ 'ReadingsTitle': secDef.label,
                              'ReadingsText': 'This reading is not available for the selected day.' });
      return;
    }

    var raw = sec.text;
    if (secDef.response) raw = raw.replace(/<i>/gi, 'R: ');

    var parts = [];
    if (sec.source)  parts.push(decodeHtmlEntities(stripHtml(sec.source)));
    if (sec.heading) parts.push(decodeHtmlEntities(stripHtml(sec.heading)));
    parts.push(decodeHtmlEntities(stripHtml(raw)));
    var text = parts.join('\n\n');
    if (text.length > 1800) text = text.substring(0, 1797) + '...';

    console.log('Reading section ' + sectionId + ' (' + secDef.label + ') text_len=' + text.length);
    Pebble.sendAppMessage(
      { 'ReadingsTitle': secDef.label, 'ReadingsText': text },
      function() { console.log('Reading section sent OK'); },
      function(e) { console.error('Reading section send failed: ' + JSON.stringify(e)); }
    );
  }, function(shortTitle, longText) {
    Pebble.sendAppMessage({ 'ReadingsTitle': shortTitle, 'ReadingsText': longText });
  });
}

// ── AppMessage receive ────────────────────────────────────────────────────────

// Watch→JS payloads arrive keyed differently depending on the runtime: the SDK emulator
// (pypkjs) delivers the raw numeric AppMessage keys (messageKeys index + 10000), while the
// real phone apps resolve them back to their declared string names ("ReadingsRequest") per
// the official PebbleKit JS behavior. Only checking the numeric form made the handler
// silently ignore every watch request on real hardware — the watch's send was ACKed at the
// Bluetooth level, pkjs matched nothing and never replied, and the watch sat in "No
// response from phone" until its timeout. Always look up both forms.
function payloadValue(payload, name, numericKey) {
  return payload[name] !== undefined ? payload[name] : payload[numericKey];
}

Pebble.addEventListener('appmessage', function(e) {
  console.log('appmessage received: ' + JSON.stringify(e.payload));
  var payload = e.payload;

  // PingRequest: diagnostic round-trip — reply immediately, no network/XHR involved. Used
  // by the Settings menu's "Test Phone Connection" row (TESTING builds only) to isolate
  // whether the watch<->phone<->pkjs AppMessage pipeline itself is alive, independent of
  // whether pkjs's XHR to Universalis works.
  if (TESTING && payloadValue(payload, 'PingRequest', KEY_PING_REQUEST) !== undefined) {
    console.log('PingRequest received, replying');
    Pebble.sendAppMessage(
      { 'PingResponse': 'Pong! Phone received this at ' + new Date().toLocaleTimeString() },
      function() { console.log('PingResponse sent OK'); },
      function(e) { console.error('PingResponse send failed: ' + JSON.stringify(e)); }
    );
    return;
  }

  // ReadingsRequest: without ReadingsSection it's an index request (day title +
  // availability bitmask for the new readings menu); with it, a single-section fetch.
  var readingsVal = payloadValue(payload, 'ReadingsRequest', KEY_READINGS_REQUEST);
  if (readingsVal !== undefined) {
    var dateStr = String(readingsVal);
    var sectionVal = payloadValue(payload, 'ReadingsSection', KEY_READINGS_SECTION);
    if (dateStr.length === 8) {
      if (sectionVal !== undefined) {
        console.log('ReadingsRequest for date ' + dateStr + ' section ' + sectionVal);
        setTimeout(function() { handleReadingsSectionRequest(dateStr, Number(sectionVal)); }, 100);
      } else {
        console.log('Readings index request for date: ' + dateStr);
        setTimeout(function() { handleReadingsIndexRequest(dateStr); }, 100);
      }
    } else {
      console.error('ReadingsRequest with unexpected date value: ' + dateStr);
    }
    return;
  }

  // PrayerRequest: watch wants one prayer's title+text in a given language (only sent
  // for non-English languages — English is compiled into the watch app).
  var prayerIdVal = payloadValue(payload, 'PrayerRequest', KEY_PRAYER_REQUEST);
  if (prayerIdVal !== undefined) {
    var prayerId  = Number(prayerIdVal);
    var prayerLang = payloadValue(payload, 'PrayerLang', KEY_PRAYER_LANG) || 'en-us';
    console.log('PrayerRequest id=' + prayerId + ' lang=' + prayerLang);
    setTimeout(function() { handlePrayerRequest(prayerId, String(prayerLang)); }, 100);
    return;
  }

  // PackRequest: watch wants a language pack (sent as cstring)
  var packReqVal = payloadValue(payload, 'PackRequest', KEY_PACK_REQ);
  if (packReqVal !== undefined &&
      payloadValue(payload, 'PackHeader', KEY_PACK_HEADER) === undefined) {
    var langCode = packReqVal;
    if (typeof langCode === 'string' && langCode.length > 0) {
      console.log('PackRequest received for: ' + langCode);
      s_transfer = null; // cancel any in-flight transfer
      // Delay slightly so the watch's inbox callback has returned before we
      // send the header — simultaneous messages get dropped on the watch side.
      setTimeout(function() { startTransfer(langCode); }, 200);
      return;
    }
  }

  // PackAck: watch received a chunk, send the next one
  var ackVal = payloadValue(payload, 'PackAck', KEY_PACK_ACK);
  if (ackVal !== undefined && s_transfer) {
    var ackIndex = ackVal;
    console.log('PackAck received: index=' + ackIndex);
    resetTimeout();

    if (ackIndex === -1) {
      // Watch already has this version — abort transfer
      console.log('Watch already up to date, transfer complete');
      s_transfer = null;
      return;
    }

    if (ackIndex === -2) {
      // Header accepted — send chunk 0
      sendChunk(0);
      return;
    }

    // Send next chunk (ackIndex is the chunk just received; send ackIndex+1)
    sendChunk(ackIndex + 1);
    return;
  }

  // PackNack: watch wants chunk resent
  var nackVal = payloadValue(payload, 'PackNack', KEY_PACK_NACK);
  if (nackVal !== undefined && s_transfer) {
    var nackIndex = nackVal;
    resetTimeout();
    console.log('PackNack for chunk ' + nackIndex + ', resending');
    sendChunk(nackIndex);
    return;
  }
});

// ── App lifecycle ─────────────────────────────────────────────────────────────

Pebble.addEventListener('ready', function() {
  console.log('Catholic Rosary JS ready.');
  loadManifest();
  sendSettingsAndLangList();

  // Do NOT proactively push here — the watch will send PackRequest if it needs
  // a pack. Proactive push races with the settings message and gets dropped.
  // The watch retry loop handles the case where the pack is missing.
});

Pebble.addEventListener('webviewclosed', function(e) {
  // Clay settings saved — forward to watch and push updated lang list
  sendSettingsAndLangList();
});
