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

var Clay = require('@rebble/clay');
var clayConfig = require('./config');
var clay = new Clay(clayConfig);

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

function fetchDailyReadings(dateStr) {
  var url = 'https://universalis.com/Europe.England.Westminster/' + dateStr + '/jsonpmass.js';
  console.log('Fetching readings from: ' + url);

  var xhr = new XMLHttpRequest();
  xhr.open('GET', url);
  xhr.onload = function() {
    if (xhr.status !== 200) {
      console.error('Readings fetch failed: ' + xhr.status);
      Pebble.sendAppMessage({
        'ReadingsTitle': 'Error',
        'ReadingsText':  'Could not fetch readings (' + xhr.status + ')'
      });
      return;
    }

    try {
      // Response is JSONP like: data = {...};
      var raw = xhr.responseText;
      // Strip JSONP wrapper: find first '{' and last '}'
      var start = raw.indexOf('{');
      var end   = raw.lastIndexOf('}');
      if (start < 0 || end < 0) throw new Error('No JSON found');
      var json = JSON.parse(raw.substring(start, end + 1));

      // Combine readings: First/Second Reading (Mass_R1/Mass_R2), Psalm (Mass_Ps),
      // Gospel (Mass_G). Each is a single {heading?, source, text} object, not an array.
      var parts = [];
      function addSection(section, fallbackLabel) {
        if (!section) return;
        var label = section.heading ? decodeHtmlEntities(stripHtml(section.heading)) : fallbackLabel;
        if (label) parts.push('[' + label + ']');
        if (section.text) parts.push(decodeHtmlEntities(stripHtml(section.text)));
      }
      addSection(json.Mass_R1, 'Reading');
      addSection(json.Mass_R2, 'Reading');
      addSection(json.Mass_Ps, 'Psalm');
      addSection(json.Mass_G,  'Gospel');

      // Build title from date string (YYYYMMDD → MM/DD/YYYY)
      var y = dateStr.substring(0, 4);
      var m = dateStr.substring(4, 6);
      var d = dateStr.substring(6, 8);
      var title = m + '/' + d + '/' + y;
      if (json.day) title = decodeHtmlEntities(stripHtml(json.day)) || title;

      var text = parts.join('\n\n');

      // Trim to fit watch message limit (~512B per value recommended)
      if (title.length > 60)  title = title.substring(0, 57) + '...';
      if (text.length  > 1800) text  = text.substring(0, 1797) + '...';

      console.log('Readings ready: title=' + title + ' text_len=' + text.length);
      Pebble.sendAppMessage(
        { 'ReadingsTitle': title, 'ReadingsText': text },
        function() { console.log('Readings sent OK'); },
        function(e) { console.error('Readings send failed: ' + JSON.stringify(e)); }
      );
    } catch(e) {
      console.error('Readings parse error: ' + e);
      Pebble.sendAppMessage({
        'ReadingsTitle': 'Parse Error',
        'ReadingsText':  '' + e
      });
    }
  };
  xhr.onerror = function() {
    console.error('Readings XHR error');
    Pebble.sendAppMessage({
      'ReadingsTitle': 'Network Error',
      'ReadingsText':  'Could not reach universalis.com'
    });
  };
  xhr.send();
}

// ── AppMessage receive ────────────────────────────────────────────────────────

Pebble.addEventListener('appmessage', function(e) {
  console.log('appmessage received: keys=' + Object.keys(e.payload).join(','));
  var payload = e.payload;

  // ReadingsRequest: watch wants daily readings for a YYYYMMDD date
  if (payload[KEY_READINGS_REQUEST] !== undefined) {
    var dateStr = payload[KEY_READINGS_REQUEST];
    if (typeof dateStr === 'string' && dateStr.length === 8) {
      console.log('ReadingsRequest for date: ' + dateStr);
      setTimeout(function() { fetchDailyReadings(dateStr); }, 100);
    }
    return;
  }

  // PackRequest: watch wants a language pack (sent as cstring)
  if (payload[KEY_PACK_REQ] !== undefined && payload[KEY_PACK_HEADER] === undefined) {
    var langCode = payload[KEY_PACK_REQ];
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
  if (payload[KEY_PACK_ACK] !== undefined && s_transfer) {
    var ackIndex = payload[KEY_PACK_ACK];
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
  if (payload[KEY_PACK_NACK] !== undefined && s_transfer) {
    var nackIndex = payload[KEY_PACK_NACK];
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
