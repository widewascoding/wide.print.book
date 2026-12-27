// spellcheck: word-by-word check of all visible text against a word list.
import fs from 'node:fs';
import { fileURLToPath } from 'node:url';
import { htmlToText } from '../epub.mjs';

export const DEFAULT_DICT = fileURLToPath(new URL('../../data/words.txt', import.meta.url));

export function loadWordList(file) {
  const set = new Set();
  for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
    const w = line.trim().toLowerCase();
    if (w && !w.startsWith('#')) set.add(w);
  }
  return set;
}

const TOKEN_RE = /[A-Za-z]+(?:['’\-][A-Za-z]+)*/g;
const SUFFIXES = new Set(['s', 't', 'd', 'm', 're', 've', 'll', 'em', 'n']);

/** Known if the token itself, its apostrophe-stripped form, or every hyphen/apostrophe part is in the dictionary. */
export function isKnownToken(token, dict) {
  const lower = token.toLowerCase();
  if (dict.has(lower)) return true;
  const parts = lower.split(/['’\-]/).filter(Boolean);
  if (parts.length < 2) return false;
  if (dict.has(parts.join(''))) return true;
  return parts.every((p, i) => dict.has(p) || p.length === 1 || (i > 0 && SUFFIXES.has(p)));
}

function visibleText(xhtml) {
  const stripped = xhtml
    .replace(/<!--[\s\S]*?-->/g, ' ')
    .replace(/<(script|style|head|code|pre)\b[\s\S]*?<\/\1>/gi, ' ');
  return htmlToText(stripped);
}

/**
 * @param {import('../epub.mjs').Epub} epub
 * @param {{dictPath?:string, ignorePath?:string, min?:number}} opts
 */
export function spellcheckEpub(epub, opts = {}) {
  const dict = loadWordList(opts.dictPath || DEFAULT_DICT);
  if (opts.ignorePath) for (const w of loadWordList(opts.ignorePath)) dict.add(w);
  const min = Math.max(1, parseInt(opts.min ?? '1', 10) || 1);

  const stats = new Map(); // word -> { word, count, capCount, chapter, context }
  let tokens = 0;
  const docs = [];

  for (const d of epub.spineDocs()) {
    if (!d.path || !epub.has(d.path) || !/\.(x?html?|xml)$/i.test(d.path)) continue;
    const text = visibleText(epub.text(d.path));
    if (!text) continue;
    docs.push({ path: d.path, words: 0 });
    let m;
    TOKEN_RE.lastIndex = 0;
    while ((m = TOKEN_RE.exec(text))) {
      const raw = m[0];
      tokens++;
      docs[docs.length - 1].words++;
      if (isKnownToken(raw, dict)) continue;
      const lower = raw.toLowerCase();
      let rec = stats.get(lower);
      if (!rec) {
        const start = Math.max(0, m.index - 45);
        const end = Math.min(text.length, m.index + raw.length + 45);
        rec = {
          word: lower,
          count: 0,
          capCount: 0,
          chapter: d.path,
          context: `${start > 0 ? '…' : ''}${text.slice(start, end)}${end < text.length ? '…' : ''}`,
        };
        stats.set(lower, rec);
      }
      rec.count++;
      if (/^[A-Z]/.test(raw)) rec.capCount++;
    }
  }

  const words = [...stats.values()].filter((r) => r.count >= min).sort((a, b) => b.count - a.count || a.word.localeCompare(b.word));
  return { summary: { tokens, chapters: docs.length, unknownUnique: stats.size, unknownOccurrences: [...stats.values()].reduce((a, r) => a + r.count, 0) }, words };
}

export function formatSpellcheck(result, { top = 30 } = {}) {
  const { summary, words } = result;
  const L = [];
  L.push('SPELL CHECK');
  L.push(`  Checked ${summary.tokens.toLocaleString('en-US')} words across ${summary.chapters} spine document(s).`);
  L.push(`  Not in dictionary: ${summary.unknownUnique} unique word(s), ${summary.unknownOccurrences} occurrence(s).`);
  L.push('');
  if (!words.length) { L.push('  No unknown words.'); return L.join('\n'); }
  const shown = words.slice(0, top);
  const w1 = Math.max(10, ...shown.map((r) => r.word.length));
  L.push(`  ${'word'.padEnd(w1)}  ${'count'.padStart(5)}  note  context`);
  for (const r of shown) {
    const note = r.capCount === r.count ? 'Cap' : '';
    L.push(`  ${r.word.padEnd(w1)}  ${String(r.count).padStart(5)}  ${note.padEnd(4)}  ${r.context.slice(0, 84)}`);
  }
  if (words.length > shown.length) L.push(`  … ${words.length - shown.length} more. Use -o report.tsv to write the full list.`);
  L.push('');
  L.push('  Proper nouns, invented words and foreign terms are expected here; check each one before fixing.');
  return L.join('\n');
}

export function spellcheckTsv(result) {
  const esc = (s) => String(s).replace(/\t/g, ' ').replace(/\r?\n/g, ' ');
  const lines = ['word\tcount\tcapitalized_count\tsample_chapter\tcontext'];
  for (const r of result.words) lines.push([r.word, r.count, r.capCount, esc(r.chapter), esc(r.context.replace(/\s+/g, ' '))].join('\t'));
  return lines.join('\n') + '\n';
}
