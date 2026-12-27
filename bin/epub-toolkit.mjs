#!/usr/bin/env node
// epub-toolkit CLI
import fs from 'node:fs';
import path from 'node:path';
import { Epub } from '../lib/epub.mjs';
import { analyze, formatInspect, validateEpub, formatValidate, fmtBytes } from '../lib/commands/inspect.mjs';
import { reformatEpub } from '../lib/commands/reformat.mjs';
import { spellcheckEpub, formatSpellcheck, spellcheckTsv, DEFAULT_DICT } from '../lib/commands/spellcheck.mjs';
import { buildPrintHtml, findBrowser, printHtmlToPdf } from '../lib/commands/pdf.mjs';
import { TRIM_SIZES } from '../lib/paged.mjs';

const HELP = `epub-toolkit — inspect, spell-check, reflow-format and print reflowable EPUBs

Usage:
  epub-toolkit <command> <book.epub> [options]

Commands:
  inspect    <book.epub> [--json]           Structure report: metadata, spine, word count, broken refs, warnings
  validate   <book.epub>                    Integrity checks (mimetype, manifest, spine, links, TOC)
  spellcheck <book.epub> [-o report.tsv]    Word-by-word check against a dictionary
             [--dict file] [--ignore file] [--min N] [--top N]
  reformat   <book.epub> [-o out.epub]      Inject an A5 (or custom trim) page-layout stylesheet
             [--size A5] [--font-size 11] [--line-height 1.5] [--align justify|left]
             [--inside 18mm] [--outside 15mm] [--top 18mm] [--bottom 20mm] [--bleed 0]
             [--chapters h1] [--font "Georgia, serif"]
  pdf        <book.epub> [-o out.pdf]       Build a single print HTML with A5 page rules, then
             [--keep-html] [--no-pdf]       render it to PDF with headless Chrome/Edge if one is installed
             (accepts the same --size / margin / font / chapter options as reformat)
  sizes                                     List built-in trim sizes

Built-in trim sizes (mm, width x height):
  ${Object.entries(TRIM_SIZES).map(([k, v]) => `${k} ${v[0]}x${v[1]}`).join(' · ')}
  Custom: --size 135x216 (millimetres)

Examples:
  epub-toolkit reformat my-book.epub -o my-book-A5.epub
  epub-toolkit reformat my-book.epub -o hardback.epub --size 156x234 --inside 20mm --outside 15mm --bleed 3mm
  epub-toolkit spellcheck my-book.epub --ignore names.txt -o typos.tsv
  epub-toolkit pdf my-book.epub -o my-book-A5.pdf
`;

function parseArgs(argv) {
  const pos = [];
  const opts = {};
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--') { pos.push(...argv.slice(i + 1)); break; }
    if (a === '-o' || a === '--out') { opts.out = argv[++i]; continue; }
    if (a.startsWith('--')) {
      const eq = a.indexOf('=');
      if (eq > 0) { opts[a.slice(2, eq)] = a.slice(eq + 1); continue; }
      const key = a.slice(2);
      const next = argv[i + 1];
      if (next !== undefined && !next.startsWith('-')) { opts[key] = next; i++; } else opts[key] = true;
      continue;
    }
    if (a === '-h') { opts.help = true; continue; }
    pos.push(a);
  }
  return { pos, opts };
}

function fail(msg) { console.error(`error: ${msg}`); process.exit(1); }
function requireBook(pos) {
  if (!pos[1]) fail('no input file given. Try: epub-toolkit inspect <book.epub>');
  if (!fs.existsSync(pos[1])) fail(`file not found: ${pos[1]}`);
  return pos[1];
}

function main() {
  const { pos, opts } = parseArgs(process.argv.slice(2));
  const cmd = pos[0];
  if (!cmd || cmd === 'help' || opts.help) { console.log(HELP); return; }

  if (cmd === 'sizes') {
    for (const [k, v] of Object.entries(TRIM_SIZES)) console.log(`${k.padEnd(14)} ${v[0]} x ${v[1]} mm   (${(v[0] / 25.4).toFixed(2)} x ${(v[1] / 25.4).toFixed(2)} in)`);
    return;
  }

  if (cmd === 'inspect') {
    const book = requireBook(pos);
    const r = analyze(Epub.read(book));
    if (opts.json) console.log(JSON.stringify(r, null, 2));
    else console.log(formatInspect(r));
    return;
  }

  if (cmd === 'validate') {
    const book = requireBook(pos);
    const v = validateEpub(Epub.read(book));
    console.log(formatValidate(v));
    if (!v.ok) process.exitCode = 2;
    return;
  }

  if (cmd === 'spellcheck') {
    const book = requireBook(pos);
    const epub = Epub.read(book);
    const result = spellcheckEpub(epub, { dictPath: opts.dict || DEFAULT_DICT, ignorePath: opts.ignore, min: opts.min });
    console.log(formatSpellcheck(result, { top: parseInt(opts.top ?? '30', 10) || 30 }));
    if (opts.out) {
      fs.writeFileSync(opts.out, spellcheckTsv(result), 'utf8');
      console.log(`\nFull list written to ${opts.out}`);
    }
    return;
  }

  if (cmd === 'reformat') {
    const book = requireBook(pos);
    const epub = Epub.read(book);
    const before = analyze(epub);
    const out = path.resolve(opts.out || book.replace(/\.epub$/i, '') + `-${(opts.size || 'A5').replace(/[^\w.-]+/g, '')}.epub`);
    if (out === path.resolve(book)) fail('output path must differ from the input file');
    const res = reformatEpub(epub, opts);
    epub.save(out);
    const s = res.spec;
    console.log(`Reformatted to ${s.sizeName} (${s.w} x ${s.h} mm${s.bleed ? ` + ${s.bleed} mm bleed` : ''})`);
    console.log(`  type      ${s.fontSize}pt / ${s.lineHeight} line-height, ${s.align}, ${s.font}`);
    console.log(`  margins   inside ${s.inside}mm · outside ${s.outside}mm · top ${s.top}mm · bottom ${s.bottom}mm${s.bleed ? ` · bleed ${s.bleed}mm` : ''}`);
    console.log(`  chapter   ${s.chapters ? `page break before <${s.chapters}>` : 'no forced page breaks'}`);
    console.log(`  injected  ${res.touched.length} of ${before.spineCount} spine document(s) → ${res.cssPath}`);
    if (res.skipped.length) console.log(`  skipped   ${res.skipped.length}: ${res.skipped.slice(0, 5).join('; ')}`);
    if (before.totalWords === 0) console.log('  note      this book has no text layer (image-only); only the page rules were applied.');
    console.log(`  written   ${out} (${fmtBytes(fs.statSync(out).size)})`);
    return;
  }

  if (cmd === 'pdf') {
    const book = requireBook(pos);
    const epub = Epub.read(book);
    const base = book.replace(/\.epub$/i, '');
    const slug = (opts.slug || path.basename(base)).replace(/[^\w.-]+/g, '_').replace(/^_+|_+$/g, '') || 'book';
    const outDir = path.resolve(opts['out-dir'] || path.dirname(path.resolve(opts.out || base + '-print.pdf')));
    const pdfPath = path.resolve(opts.out || path.join(outDir, `${slug}.pdf`));
    const built = buildPrintHtml(epub, outDir, { ...opts, slug });
    console.log(`Print HTML: ${built.htmlPath}  (${built.sections} chapter(s), ${built.assets.length} asset(s), trim ${built.spec.sizeName} ${built.spec.w}x${built.spec.h}mm)`);
    for (const w of built.warnings.slice(0, 5)) console.log(`  note: ${w}`);

    if (opts['no-pdf']) { if (!opts['keep-html']) console.log('(--no-pdf given; HTML kept)'); return; }
    const browser = findBrowser();
    if (!browser) {
      console.log('No Chrome/Edge/Chromium found for automatic PDF rendering.');
      console.log(`Open this file in Chrome or Edge and choose Print → Save as PDF (page size follows the CSS: ${built.spec.sizeName}):`);
      console.log(`  ${built.htmlPath}`);
      console.log('Or set CHROME_PATH to your browser executable and run the command again.');
      return;
    }
    const res = printHtmlToPdf(built.htmlPath, pdfPath, browser);
    if (!res.ok) fail(`browser could not render the PDF (${res.detail}). Open ${built.htmlPath} in Chrome/Edge and print to PDF instead.`);
    console.log(`PDF written: ${pdfPath} (${fmtBytes(fs.statSync(pdfPath).size)}) using ${res.detail}`);
    if (!opts['keep-html']) {
      fs.rmSync(built.assetsDir, { recursive: true, force: true });
      fs.rmSync(built.htmlPath, { force: true });
    } else console.log(`Kept print HTML: ${built.htmlPath}`);
    return;
  }

  fail(`unknown command "${cmd}". Run "epub-toolkit help".`);
}

try { main(); } catch (e) { fail(e.message); }
