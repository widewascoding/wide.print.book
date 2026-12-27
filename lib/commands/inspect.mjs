// inspect + validate: structure report and integrity checks for an EPUB.
import fs from 'node:fs';
import { htmlToText, countWords, countImages, posixDir, safeDecode } from '../epub.mjs';

export const fmtBytes = (n) => (n >= 1048576 ? `${(n / 1048576).toFixed(1)} MB` : n >= 1024 ? `${Math.round(n / 1024)} KB` : `${n} B`);

const REF_RE = /\b(?:src|href|xlink:href)\s*=\s*(?:"([^"]*)"|'([^']*)')/gi;
const SKIP_REF = /^(?:#|data:|https?:|mailto:|tel:|javascript:|\/\/)/i;

/** Local references inside an XHTML document that point at files missing from the archive. */
function brokenRefsIn(epub, docPath, xhtml) {
  const out = [];
  let m;
  REF_RE.lastIndex = 0;
  while ((m = REF_RE.exec(xhtml))) {
    const raw = (m[1] ?? m[2] ?? '').trim();
    if (!raw || SKIP_REF.test(raw)) continue;
    const target = epub.resolveFromDoc(docPath, raw.replace(/[?#].*$/, ''));
    if (target && !epub.has(target)) out.push({ from: docPath, ref: raw });
  }
  return out;
}

export function analyze(epub) {
  const entries = epub.entries;
  const manifest = epub.manifest();
  const spine = epub.spine();
  const byId = new Map(manifest.map((m) => [m.id, m]));
  const fileCount = (list) => list.length;

  const files = { text: [], image: [], css: [], font: [], other: [] };
  let totalBytes = 0;
  for (const [name, e] of entries) {
    if (e.isDir) continue;
    totalBytes += e.data.length;
    const ext = name.toLowerCase().split('.').pop();
    if (['xhtml', 'html', 'htm', 'xml', 'ncx', 'opf'].includes(ext)) files.text.push(name);
    else if (['jpg', 'jpeg', 'png', 'gif', 'svg', 'webp', 'bmp', 'avif'].includes(ext)) files.image.push(name);
    else if (ext === 'css') files.css.push(name);
    else if (['ttf', 'otf', 'woff', 'woff2'].includes(ext)) files.font.push(name);
    else files.other.push(name);
  }

  const manifestPaths = manifest.map((m) => epub.resolveFromOpf(m.href));
  const missingFromZip = manifestPaths.filter((p) => !epub.has(p));
  const declared = new Set([...manifestPaths, epub.opfPath, 'mimetype']);
  const unreferenced = [...entries.keys()].filter(
    (n) => !entries.get(n).isDir && !n.startsWith('META-INF/') && !declared.has(n)
  );

  const xhtmlDocs = manifest.filter((m) => /^(application\/xhtml\+xml|text\/html)$/i.test(m['media-type'] || '') || /\.x?html?$/i.test(m.href || ''));
  const brokenRefs = [];
  for (const item of xhtmlDocs) {
    const p = epub.resolveFromOpf(item.href);
    const t = epub.text(p);
    if (t != null) brokenRefs.push(...brokenRefsIn(epub, p, t));
  }

  const chapters = [];
  for (const ref of spine) {
    const item = byId.get(ref.idref);
    if (!item) { chapters.push({ idref: ref.idref, path: '(not in manifest)', words: 0, images: 0, missing: true }); continue; }
    const p = epub.resolveFromOpf(item.href);
    const t = epub.text(p);
    chapters.push({
      idref: ref.idref, path: p, exists: t != null,
      words: t == null ? 0 : countWords(htmlToText(t)),
      images: t == null ? 0 : countImages(t),
    });
  }

  const totalWords = chapters.reduce((a, c) => a + c.words, 0);
  const totalImagesInSpine = chapters.reduce((a, c) => a + c.images, 0);
  const mimetypeText = epub.text('mimetype');
  const mimetypeOk = mimetypeText === 'application/epub+zip' && epub.firstEntryName === 'mimetype' && entries.get('mimetype')?.method === 0;
  const version = (epub.opf.match(/<package\b[^>]*version\s*=\s*["']([^"']+)["']/i) || [])[1] || '?';
  const navItem = manifest.find((m) => /\bnav\b/.test(m.properties || ''));
  const ncxItem = manifest.find((m) => /dtbncx/i.test(m['media-type'] || '') || m.id === (epub.opf.match(/<spine\b[^>]*toc\s*=\s*["']([^"']+)["']/i) || [])[1]);
  let tocEntries = 0;
  if (navItem) {
    const nav = epub.text(epub.resolveFromOpf(navItem.href)) || '';
    const navBlock = nav.match(/<nav\b[^>]*epub:type\s*=\s*["'][^"']*toc[^"']*["'][^>]*>([\s\S]*?)<\/nav>/i);
    tocEntries = ((navBlock ? navBlock[1] : nav).match(/<a\b/gi) || []).length;
  } else if (ncxItem) {
    const ncx = epub.text(epub.resolveFromOpf(ncxItem.href)) || '';
    tocEntries = (ncx.match(/<navPoint\b/gi) || []).length;
  }

  const warnings = [];
  if (!mimetypeOk) warnings.push('mimetype entry is missing, not first, not stored, or has the wrong value.');
  if (missingFromZip.length) warnings.push(`${missingFromZip.length} manifest item(s) are missing from the archive.`);
  if (brokenRefs.length) warnings.push(`${brokenRefs.length} internal reference(s) point at files that do not exist.`);
  if (totalWords === 0) warnings.push('No text found in the spine — this is an image-only or fixed-layout book. Spell-check and reflow formatting have nothing to work on.');
  if (!tocEntries) warnings.push('No table of contents entries found (nav document or NCX).');
  if (unreferenced.length) warnings.push(`${unreferenced.length} file(s) in the archive are not listed in the manifest.`);

  return {
    file: epub.sourcePath, sizeBytes: totalBytes, fileSizeOnDisk: fs.statSync(epub.sourcePath).size,
    version, opfPath: epub.opfPath, meta: epub.meta(), mimetypeOk, files, fileCount: fileCount([...entries.values()].filter((e) => !e.isDir)),
    manifestCount: manifest.length, spineCount: spine.length, chapters, totalWords, totalImagesInSpine,
    totalImages: files.image.length, missingFromZip, unreferenced, brokenRefs, tocEntries, tocKind: navItem ? 'EPUB3 nav' : ncxItem ? 'NCX' : 'none',
    stylesheets: manifest.filter((m) => /text\/css/i.test(m['media-type'] || '')).map((m) => epub.resolveFromOpf(m.href)), warnings,
  };
}

export function formatInspect(r) {
  const L = [];
  const row = (k, v) => L.push(`  ${String(k).padEnd(18)} ${v}`);
  L.push(`EPUB report — ${r.file}`);
  L.push('');
  L.push('METADATA');
  row('Title', r.meta.title || '(none)');
  row('Author', r.meta.creator || '(none)');
  row('Language', r.meta.language || '(none)');
  row('Publisher', r.meta.publisher || '(none)');
  row('Rights', r.meta.rights || '(none)');
  row('EPUB version', r.version);
  row('Package file', r.opfPath);
  L.push('');
  L.push('ARCHIVE');
  row('Size', `${fmtBytes(r.fileSizeOnDisk)} (${r.fileCount} files)`);
  row('Text / images', `${r.files.text.length} text/xml · ${r.totalImages} images · ${r.files.css.length} css · ${r.files.font.length} fonts`);
  row('mimetype', r.mimetypeOk ? 'OK (first entry, stored, correct value)' : 'INVALID');
  row('Spine', `${r.spineCount} document(s)`);
  row('Words in spine', r.totalWords.toLocaleString('en-US'));
  row('Table of contents', r.tocEntries ? `${r.tocEntries} entries (${r.tocKind})` : `none (${r.tocKind})`);
  row('Stylesheets', r.stylesheets.length ? r.stylesheets.join(', ') : '(none)');
  L.push('');
  L.push('SPINE DOCUMENTS');
  const shown = r.chapters.slice(0, 40);
  for (const c of shown) {
    const title = c.path.split('/').pop();
    const state = c.missing ? 'MISSING FROM MANIFEST' : c.exists === false ? 'FILE MISSING' : c.words === 0 ? 'no text' : `${c.words} words`;
    L.push(`  ${String(title).padEnd(32)} ${state}${c.images ? ` · ${c.images} img` : ''}`);
  }
  if (r.chapters.length > shown.length) L.push(`  … ${r.chapters.length - shown.length} more`);
  L.push('');
  L.push('WARNINGS');
  if (!r.warnings.length) L.push('  None — structure looks clean.');
  else for (const w of r.warnings) L.push(`  ! ${w}`);
  if (r.brokenRefs.length) {
    L.push('  Broken references (first 10):');
    for (const b of r.brokenRefs.slice(0, 10)) L.push(`    ${b.from} → ${b.ref}`);
  }
  if (r.missingFromZip.length) L.push(`  Missing from archive: ${r.missingFromZip.slice(0, 10).join(', ')}`);
  return L.join('\n');
}

export function validateEpub(epub) {
  const r = analyze(epub);
  const checks = [];
  const add = (level, name, detail) => checks.push({ level, name, detail });

  add(r.mimetypeOk ? 'pass' : 'fail', 'mimetype', r.mimetypeOk ? 'first entry, stored, value "application/epub+zip"' : 'must be the first entry, stored uncompressed, and equal "application/epub+zip"');
  add(epub.has(epub.opfPath) ? 'pass' : 'fail', 'container → OPF', epub.opfPath);
  const manifestIds = new Set(epub.manifest().map((m) => m.id));
  const badSpine = epub.spine().filter((s) => !manifestIds.has(s.idref));
  add(badSpine.length ? 'fail' : 'pass', 'spine idrefs', badSpine.length ? `unknown idref(s): ${badSpine.map((s) => s.idref).join(', ')}` : `${r.spineCount} item(s) resolve in manifest`);
  add(r.missingFromZip.length ? 'fail' : 'pass', 'manifest files exist', r.missingFromZip.length ? r.missingFromZip.join(', ') : `${r.manifestCount} item(s) present`);
  const badDocs = r.chapters.filter((c) => c.exists === false || c.missing);
  add(badDocs.length ? 'fail' : 'pass', 'spine files readable', badDocs.length ? badDocs.map((c) => c.path).join(', ') : 'all spine documents open');
  add(r.brokenRefs.length ? 'fail' : 'pass', 'internal references', r.brokenRefs.length ? `${r.brokenRefs.length} broken (first: ${r.brokenRefs[0].from} → ${r.brokenRefs[0].ref})` : 'no broken local links');
  add(r.meta.title ? 'pass' : 'warn', 'title', r.meta.title || 'missing dc:title');
  add(r.meta.language ? 'pass' : 'warn', 'language', r.meta.language || 'missing dc:language');
  add(r.tocEntries ? 'pass' : 'warn', 'table of contents', r.tocEntries ? `${r.tocEntries} entries (${r.tocKind})` : 'no nav document or NCX entries');
  add(r.unreferenced.length ? 'warn' : 'pass', 'unreferenced files', r.unreferenced.length ? `${r.unreferenced.length} file(s) not in manifest` : 'none');
  return { ok: checks.every((c) => c.level !== 'fail'), checks, report: r };
}

export function formatValidate(v) {
  const icon = { pass: 'PASS', warn: 'WARN', fail: 'FAIL' };
  const L = [`Validation — ${v.ok ? 'no blocking problems' : 'FAILED'}`, ''];
  for (const c of v.checks) L.push(`  [${icon[c.level]}] ${c.name.padEnd(22)} ${c.detail}`);
  return L.join('\n');
}
