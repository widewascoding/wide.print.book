// Smoke test: builds the sample book and runs every command on it, asserting the important behaviour.
import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { Epub, manifestItems, spineItems } from '../lib/epub.mjs';
import { analyze, validateEpub } from '../lib/commands/inspect.mjs';
import { reformatEpub, PRINT_CSS_NAME, PRINT_CSS_ID } from '../lib/commands/reformat.mjs';
import { spellcheckEpub, loadWordList, DEFAULT_DICT } from '../lib/commands/spellcheck.mjs';
import { buildPrintHtml, findBrowser } from '../lib/commands/pdf.mjs';
import { resolveSpec, toMm, TRIM_SIZES, buildPageCss } from '../lib/paged.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const out = path.join(root, 'samples', '_out');
let passed = 0;
const ok = (cond, name) => { if (!cond) { console.error(`FAIL  ${name}`); process.exitCode = 1; } else { passed++; console.log(`ok    ${name}`); } };

execFileSync(process.execPath, [path.join(root, 'scripts', 'sample-book.mjs')], { stdio: 'inherit' });
const sample = path.join(root, 'samples', 'sample-book.epub');
fs.rmSync(out, { recursive: true, force: true });
fs.mkdirSync(out, { recursive: true });

// --- inspect / validate on the untouched sample -----------------------------
{
  const epub = Epub.read(sample);
  const r = analyze(epub);
  ok(r.mimetypeOk, 'sample: mimetype valid');
  ok(r.spineCount === 3, 'sample: 3 spine documents');
  ok(r.totalWords > 100, `sample: words counted (${r.totalWords})`);
  ok(r.brokenRefs.length === 0, 'sample: no broken references');
  ok(r.tocEntries === 3, 'sample: TOC has 3 entries');
  const v = validateEpub(epub);
  ok(v.ok, 'sample: validates cleanly');
}

// --- reformat: A5 defaults, idempotency, manifest & spine edits -------------
{
  const epub = Epub.read(sample);
  const res = reformatEpub(epub, {});
  ok(res.spec.sizeName === 'A5' && res.spec.w === 148 && res.spec.h === 210, 'reformat: A5 = 148 x 210 mm');
  ok(res.touched.length === 3 && res.skipped.length === 0, 'reformat: stylesheet injected into all 3 spine docs');
  ok(epub.has(res.cssPath) && res.cssPath === `OEBPS/${PRINT_CSS_NAME}`, 'reformat: print css written next to OPF');
  const css = epub.text(res.cssPath);
  ok(/@page\s*\{[^}]*size:\s*148mm 210mm/.test(css), 'css: @page size is 148mm 210mm');
  ok(/margin:\s*18mm 15mm 20mm 18mm/.test(css), 'css: margins top/outside/bottom/inside = 18/15/20/18mm');
  ok(/@page :left\s*\{[^}]*margin-left:\s*15mm;\s*margin-right:\s*18mm/.test(css), 'css: mirrored left page');
  ok(/h1\s*\{\s*page-break-before:\s*always/.test(css), 'css: chapter breaks before h1');
  ok(manifestItems(epub.opf).filter((m) => m.href === PRINT_CSS_NAME).length === 1, 'opf: css listed once in manifest');
  ok(spineItems(epub.opf).length === 3, 'opf: spine untouched');
  const ch1 = epub.text('OEBPS/ch1.xhtml');
  ok(/href="epub-toolkit-print\.css"[^>]*data-epub-toolkit="paged"/.test(ch1), 'xhtml: relative link injected');
  ok(ch1.indexOf('epub-toolkit-print.css') > ch1.indexOf('style.css'), 'xhtml: injected link comes after original styles');

  // run again → must stay idempotent
  reformatEpub(epub, {});
  const again = epub.text('OEBPS/ch1.xhtml');
  ok((again.match(/data-epub-toolkit="paged"/g) || []).length === 1, 'reformat: idempotent link injection');
  ok(manifestItems(epub.opf).filter((m) => m.href === PRINT_CSS_NAME || m.id === PRINT_CSS_ID).length === 1, 'reformat: idempotent manifest');

  const a5 = path.join(out, 'sample-A5.epub');
  epub.save(a5);
  const reopened = Epub.read(a5);
  ok(analyze(reopened).brokenRefs.length === 0, 'saved epub: reopens with no broken references');
  ok(validateEpub(reopened).ok, 'saved epub: still validates');
  ok(reopened.firstEntryName === 'mimetype' && reopened.entries.get('mimetype').method === 0, 'saved epub: mimetype first + stored');
}

// --- custom spec: size, margins, bleed, font ---------------------------------
{
  const s = resolveSpec({ size: '6x9', bleed: '3mm', inside: '20mm', outside: '1.5cm', top: '20', bottom: '0.9in', 'font-size': '10.5', 'line-height': '1.4', chapters: '', align: 'left' });
  ok(Math.abs(s.w - 152.4) < 1e-9 && Math.abs(s.h - 228.6) < 1e-9, 'size: 6x9 is 152.4 x 228.6 mm');
  ok(Math.abs(toMm('0.9in') - 22.86) < 1e-6 && toMm('20') === 20 && toMm('1.5cm') === 15, 'lengths: in / bare mm / cm');
  const css = buildPageCss(s);
  ok(/size:\s*158\.4mm 234\.6mm/.test(css), 'bleed: page size grows by 2 x 3mm');
  ok(/margin:\s*23mm 18mm 25\.86mm 23mm/.test(css), 'bleed: margins grow by bleed');
  ok(/text-align:\s*left/.test(css) && !/text-indent:\s*1\.25em/.test(css), 'align: left disables justification indent');
  ok(!/break-before:\s*page !important/.test(css), 'chapters: empty selector disables forced breaks');
  ok(Object.keys(TRIM_SIZES).includes('US-Trade'), 'sizes: presets available');
}

// --- spellcheck --------------------------------------------------------------
{
  const epub = Epub.read(sample);
  const res = spellcheckEpub(epub, {});
  const words = res.words.map((w) => w.word);
  ok(words.includes('teh') && words.includes('recieved') && words.includes('gardian'), 'spellcheck: planted misspellings flagged');
  ok(!words.includes('lighthouse') && !words.includes('grandmother') && !words.includes('grandmother\'s'), 'spellcheck: normal words (and possessives) accepted');
  ok(words.includes('ostrey') && res.words.find((w) => w.word === 'ostrey').capCount === res.words.find((w) => w.word === 'ostrey').count, 'spellcheck: proper noun flagged but marked always-capitalized');
  const dict = loadWordList(DEFAULT_DICT);
  ok(dict.size > 300000, `dictionary: ${dict.size} words loaded`);
  ok(res.summary.unknownOccurrences === res.words.reduce((a, w) => a + w.count, 0), 'spellcheck: occurrence totals consistent');
}

// --- print HTML --------------------------------------------------------------
{
  const epub = Epub.read(sample);
  const built = buildPrintHtml(epub, out, {});
  const html = fs.readFileSync(built.htmlPath, 'utf8');
  ok(built.sections === 3, 'pdf: 3 chapter sections');
  ok(/@page\s*\{\s*size:\s*148mm 210mm/.test(html), 'pdf: @page A5 in print html');
  ok(/\.et-chapter\s*\{\s*page-break-before:\s*always/.test(html), 'pdf: chapters break onto new pages');
  ok(built.stylesheets.length === 1 && /@import url\("sample-book-assets\/OEBPS\/style\.css"\)/.test(html), 'pdf: original stylesheet collected as @import');
  ok(!/<link\b/i.test(html), 'pdf: stylesheet links removed from single-file view');
  ok(built.assets.length === 2 && /<img\b[^>]*src="sample-book-assets\/OEBPS\/images\/lamp\.svg"/.test(html), 'pdf: image rewritten to copied asset');
  ok(fs.existsSync(path.join(out, 'sample-book-assets', 'OEBPS', 'images', 'lamp.svg')), 'pdf: asset copied next to html');
  ok(fs.existsSync(path.join(out, 'sample_print.html')) || fs.existsSync(built.htmlPath), 'pdf: html written');
  console.log(`      print html: ${built.htmlPath}`);
  console.log(`      headless browser: ${findBrowser() || 'not found (open the HTML in Chrome/Edge → Print → Save as PDF)'}`);
}

console.log(`\n${passed} checks passed${process.exitCode ? ' — with failures' : ''}. Outputs in ${out}`);
