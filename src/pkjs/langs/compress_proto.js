#!/usr/bin/env node
/**
 * Compression prototype for the Catholic Rosary language pack system.
 *
 * Implements Approach 2 (Dynamic Dictionary):
 *   - Extracts all string values from a language pack
 *   - Finds the most-repeated substrings (n-grams, length 4–40)
 *   - Builds an optimal token table (up to 128 tokens, each 1 byte escape ID)
 *   - Encodes strings with escape sequences
 *   - Reports compressed size, chunk count, and compression ratio
 *
 * Usage:
 *   node compress_proto.js [--all | lang_XX.json]
 *   node compress_proto.js --all           → runs all languages from manifest
 *   node compress_proto.js lang_en_us.json → single file
 */

const fs   = require('fs');
const path = require('path');

// ─── Config ──────────────────────────────────────────────────────────────────

const MIN_TOKEN_LEN  = 4;   // minimum substring length worth tokenising
const MAX_TOKEN_LEN  = 40;  // maximum substring length
const MAX_TOKENS     = 128; // token IDs 0x00-0x7F; escape byte 0x80+id
const ESCAPE_BYTE    = 0x01; // 0x01 introduces a token reference
                              // literal 0x01 in text → 0x01 0x01
const CHUNK_DATA_SZ  = 248; // bytes of payload per persist key
const PERSIST_KEYS   = 20;  // keys 11–30
const MAX_PACK_BYTES = CHUNK_DATA_SZ * PERSIST_KEYS; // 4960 bytes

// ─── Extract all string values from a language pack ──────────────────────────

function extractStrings(pack) {
  const strings = [];

  // ui strings (except days array)
  for (const [k, v] of Object.entries(pack.ui || {})) {
    if (k === 'days') {
      (v || []).forEach(d => strings.push({ key: `ui.days`, value: d }));
    } else if (typeof v === 'string') {
      strings.push({ key: `ui.${k}`, value: v });
    }
  }

  // mysteries
  const families = ['joyful', 'sorrowful', 'glorious', 'luminous'];
  for (const fam of families) {
    const f = (pack.mysteries || {})[fam];
    if (!f) continue;
    strings.push({ key: `mysteries.${fam}.name`,  value: f.name  });
    strings.push({ key: `mysteries.${fam}.short`, value: f.short });
    (f.mysteries || []).forEach((m, i) => {
      strings.push({ key: `mysteries.${fam}.mysteries[${i}].name`,  value: m.name  });
      strings.push({ key: `mysteries.${fam}.mysteries[${i}].intro`, value: m.intro });
    });
  }

  // prayers
  for (const [k, p] of Object.entries(pack.prayers || {})) {
    strings.push({ key: `prayers.${k}.title`, value: p.title });
    strings.push({ key: `prayers.${k}.text`,  value: p.text  });
  }

  // extra_prayers
  (pack.extra_prayers || []).forEach((ep, i) => {
    strings.push({ key: `extra_prayers[${i}].title`, value: ep.title });
    strings.push({ key: `extra_prayers[${i}].text`,  value: ep.text  });
  });

  return strings.filter(s => s.value);
}

// ─── Build optimal token table ────────────────────────────────────────────────

function buildDictionary(strings) {
  // Concatenate all string values into one big corpus
  const corpus = strings.map(s => s.value).join('\n');

  // Count substring frequencies weighted by length
  // savings = (occurrences - 1) * (len - 2)   [2 bytes for escape+id vs len bytes literal]
  const freq = new Map();

  for (let len = MIN_TOKEN_LEN; len <= MAX_TOKEN_LEN; len++) {
    for (let i = 0; i <= corpus.length - len; i++) {
      const sub = corpus.slice(i, i + len);
      if (sub.includes('\0')) continue; // skip nulls
      freq.set(sub, (freq.get(sub) || 0) + 1);
    }
  }

  // Score each candidate
  const scored = [];
  for (const [sub, count] of freq.entries()) {
    if (count < 2) continue;
    const savings = (count - 1) * (sub.length - 2); // net bytes saved
    if (savings > 0) scored.push({ token: sub, count, savings });
  }

  // Greedy selection: pick highest-savings token, then remove all overlapping occurrences
  // (full optimal is NP-hard; greedy gives ~90% of optimal in practice)
  scored.sort((a, b) => b.savings - a.savings);

  const selected = [];
  let remaining = corpus;

  for (const candidate of scored) {
    if (selected.length >= MAX_TOKENS) break;
    if (!remaining.includes(candidate.token)) continue; // already absorbed

    selected.push(candidate.token);

    // Replace all occurrences in remaining corpus so overlapping substrings
    // don't get double-counted
    remaining = remaining.split(candidate.token).join('\x00'.repeat(candidate.token.length));
  }

  return selected; // array of token strings, index = token ID
}

// ─── Encode a single string using the token table ─────────────────────────────

function encodeString(str, tokenTable) {
  // Build trie-like lookup: try longest match first at each position
  const bytes = [];
  let i = 0;
  while (i < str.length) {
    // Try to find a token match starting at i (longest first)
    let matched = false;
    for (let id = 0; id < tokenTable.length; id++) {
      const tok = tokenTable[id];
      if (str.startsWith(tok, i)) {
        bytes.push(ESCAPE_BYTE, id);
        i += tok.length;
        matched = true;
        break;
      }
    }
    if (!matched) {
      const ch = str.charCodeAt(i);
      if (ch === ESCAPE_BYTE) {
        bytes.push(ESCAPE_BYTE, ESCAPE_BYTE); // literal escape
      } else {
        bytes.push(ch);
      }
      i++;
    }
  }
  bytes.push(0); // null terminator
  return bytes;
}

// ─── Serialise pack to binary ─────────────────────────────────────────────────

/**
 * Layout (all little-endian):
 *
 * Header (PackHeader, 20 bytes):
 *   uint8  version
 *   uint8  total_chunks
 *   uint16 total_size      (dictionary + compressed strings, bytes)
 *   uint32 crc32
 *   uint16 dict_size       (bytes of dictionary at start of data)
 *   uint8  num_tokens
 *   char   language_code[9] (null-padded)
 *
 * Data blob layout:
 *   [ dictionary_block | string_data_block ]
 *
 * Dictionary block:
 *   For each token (num_tokens entries):
 *     uint8 token_len
 *     char  token_bytes[token_len]   (no null terminator; length-prefixed)
 *
 * String data block:
 *   Sequence of null-terminated encoded strings, in extraction order.
 *   The watch reconstructs the key→offset mapping from the known schema.
 */
function serialisePack(pack, tokenTable, langCode) {
  const strings = extractStrings(pack);

  // Encode each string
  const encodedStrings = strings.map(s => ({
    key:   s.key,
    orig:  s.value,
    bytes: encodeString(s.value, tokenTable)
  }));

  // Build dictionary block
  const dictBytes = [];
  for (const tok of tokenTable) {
    dictBytes.push(tok.length);
    for (let i = 0; i < tok.length; i++) {
      dictBytes.push(tok.charCodeAt(i));
    }
  }

  // Build string data block
  const stringBytes = [];
  for (const es of encodedStrings) {
    for (const b of es.bytes) stringBytes.push(b);
  }

  const dataBlob = [...dictBytes, ...stringBytes];
  const dictSize = dictBytes.length;

  const totalChunks = Math.ceil(dataBlob.length / CHUNK_DATA_SZ);

  return {
    strings:      encodedStrings,
    tokenTable,
    dictBytes,
    stringBytes,
    dataBlob,
    dictSize,
    totalChunks,
    totalSize:    dataBlob.length
  };
}

// ─── Simple CRC32 ─────────────────────────────────────────────────────────────

function crc32(bytes) {
  let crc = 0xFFFFFFFF;
  for (const b of bytes) {
    crc ^= b;
    for (let j = 0; j < 8; j++) {
      crc = (crc >>> 1) ^ (crc & 1 ? 0xEDB88320 : 0);
    }
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

// ─── Report ───────────────────────────────────────────────────────────────────

function report(filePath) {
  const raw  = fs.readFileSync(filePath, 'utf8');
  const pack = JSON.parse(raw);
  const strings = extractStrings(pack);

  const rawSize = strings.reduce((acc, s) => acc + s.value.length + 1, 0); // +1 for \0
  const langCode = pack.metadata.language_code;

  console.log(`\n${'═'.repeat(60)}`);
  console.log(`Language: ${pack.metadata.language_name} (${langCode})`);
  console.log(`File:     ${path.basename(filePath)}`);
  console.log(`Strings:  ${strings.length}`);
  console.log(`Raw size (string bytes + nulls): ${rawSize} bytes`);

  const tokenTable = buildDictionary(strings);
  console.log(`Dictionary tokens selected: ${tokenTable.length}`);

  const result = serialisePack(pack, tokenTable, langCode);

  const crc = crc32(result.dataBlob);
  const fits = result.totalSize <= MAX_PACK_BYTES;

  console.log('');
  console.log(`Dictionary block:  ${result.dictSize} bytes`);
  console.log(`String data block: ${result.stringBytes.length} bytes`);
  console.log(`Total data blob:   ${result.totalSize} bytes`);
  console.log(`Chunks needed:     ${result.totalChunks} / ${PERSIST_KEYS} available`);
  console.log(`CRC32:             0x${crc.toString(16).padStart(8, '0')}`);
  console.log(`Ratio:             ${((1 - result.totalSize / rawSize) * 100).toFixed(1)}% reduction`);
  console.log(`Fits in storage:   ${fits ? '✓ YES' : '✗ NO — exceeds ' + MAX_PACK_BYTES + ' bytes!'}`);

  // Top 10 tokens
  console.log('\nTop 10 tokens by length:');
  tokenTable.slice(0, 10).forEach((tok, i) => {
    console.log(`  [${i.toString().padStart(2)}] len=${tok.length.toString().padStart(2)}  "${tok.replace(/\n/g, '\\n')}"`);
  });

  // Per-string breakdown (top 5 largest)
  const sorted = [...result.strings].sort((a, b) => b.bytes.length - a.bytes.length);
  console.log('\n5 largest encoded strings:');
  sorted.slice(0, 5).forEach(s => {
    const ratio = ((1 - s.bytes.length / (s.orig.length + 1)) * 100).toFixed(0);
    console.log(`  ${s.key.padEnd(50)} orig=${s.orig.length.toString().padStart(4)}  enc=${s.bytes.length.toString().padStart(4)}  (${ratio}%)`);
  });

  return { langCode, rawSize, totalSize: result.totalSize, chunks: result.totalChunks, fits };
}

// ─── Main ─────────────────────────────────────────────────────────────────────

const args     = process.argv.slice(2);
const langsDir = path.dirname(path.resolve(__filename));

let filesToCheck = [];

if (args.includes('--all') || args.length === 0) {
  const manifest = JSON.parse(fs.readFileSync(path.join(langsDir, 'lang_manifest.json'), 'utf8'));
  filesToCheck = manifest.languages.map(l => path.join(langsDir, l.file));
} else {
  filesToCheck = args.map(a => path.resolve(a));
}

const results = filesToCheck.map(f => report(f));

console.log(`\n${'═'.repeat(60)}`);
console.log('Summary:');
results.forEach(r => {
  console.log(`  ${r.langCode.padEnd(10)}  raw=${r.rawSize.toString().padStart(5)}B  compressed=${r.totalSize.toString().padStart(4)}B  chunks=${r.chunks}/${PERSIST_KEYS}  ${r.fits ? '✓' : '✗ OVERFLOW'}`);
});
