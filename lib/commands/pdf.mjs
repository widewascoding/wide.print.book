// pdf: turn an EPUB into one print-ready HTML file (A5 @page rules), then optionally
// render it to PDF with an installed Chrome/Edge in headless mode.
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { spawnSync } from 'node:child_process';
import { pathToFileURL } from 'node:url';
import { buildPageCss, resolveSpec } from '../paged.mjs';
import { escapeXml, posixDir, posixJoin, safeDecode } from '../epub.mjs';

const LINK_TAG_RE = /<link\b[^>]*>/gi;
const ASSET_TAG_RE = /<(img|image|source|video|audio|object|embed|input)\b[^>]*>/gi;
const URL_ATTR_RE = /\b(src|xlink:href|href|poster|data)\s*=\s*(?:"([^"]*)"|'([^']*)')/gi;
const SKIP_URL = /^(?:#|data:|https?:|mailto:|tel:|javascript:|\/\/)/i;

/** Build <outDir>/<slug>-print.html (+ assets). Returns paths and chapter info. */
export function buildPrintHtml(epub, outDir, opts = {}) {
  const spec = resolveSpec(opts);
  const slug = (opts.slug || path.basename(epub.sourcePath).replace(/\.epub$/i, '')).replace(/[^\w.-]+/g, '_').replace(/^_+|_+$/g, '') || 'book';
  const assetsName = `${slug}-assets`;
  const assetsDir = path.join(outDir, assetsName);
  const htmlPath = path.join(outDir, `${slug}-print.html`);
  fs.mkdirSync(outDir, { recursive: true });
  fs.rmSync(assetsDir, { recursive: true, force: true });
  fs.mkdirSync(assetsDir, { recursive: true });

  const assets = new Map(); // epub path -> relative URL from html file
  const stylesheets = [];   // ordered unique relative URLs
  const sections = [];
  const warnings = [];

  const copyAsset = (epubPath) => {
    if (assets.has(epubPath)) return assets.get(epubPath);
    const buf = epub.buffer(epubPath);
    if (buf == null) return null;
    const dest = path.join(assetsDir, ...epubPath.split('/'));
    fs.mkdirSync(path.dirname(dest), { recursive: true });
    fs.writeFileSync(dest, buf);
    const url = `${assetsName}/${epubPath.split('/').map(encodeURIComponent).join('/')}`;
    assets.set(epubPath, url);
    return url;
  };

  const rewriteDoc = (docPath, xhtml) => {
    let html = xhtml
      .replace(/<\?xml[^>]*\?>/gi, '')
      .replace(/<!DOCTYPE[^>]*>/gi, '')
      .replace(/<!--[\s\S]*?-->/g, '')
      .replace(/<(script|style)\b[\s\S]*?<\/\1>/gi, '');

    // Gather <link rel="stylesheet"> from the head first: they become @import rules in the single-file view.
    html = html.replace(LINK_TAG_RE, (tag) => {
      const relMatch = tag.match(/\brel\s*=\s*(?:"([^"]*)"|'([^']*)')/i);
      const rel = (relMatch && (relMatch[1] ?? relMatch[2])) || '';
      if (!/stylesheet/i.test(rel)) return tag;
      const hrefMatch = tag.match(/\bhref\s*=\s*(?:"([^"]*)"|'([^']*)')/i);
      const raw = ((hrefMatch && (hrefMatch[1] ?? hrefMatch[2])) || '').trim();
      if (!raw || SKIP_URL.test(raw)) return '';
      const target = epub.resolveFromDoc(docPath, raw.replace(/[?#].*$/, ''));
      const url = epub.has(target) ? copyAsset(target) : null;
      if (!url) { warnings.push(`${docPath}: stylesheet not found (${raw})`); return ''; }
      if (!stylesheets.includes(url)) stylesheets.push(url);
      return '';
    });

    const bodyMatch = html.match(/<body\b[^>]*>([\s\S]*?)<\/body>/i);
    if (bodyMatch) html = bodyMatch[1];

    html = html.replace(ASSET_TAG_RE, (tag) => {
      let touched = false;
      const next = tag.replace(URL_ATTR_RE, (attr, name, dq, sq) => {
        const raw = (dq ?? sq ?? '').trim();
        if (!raw || SKIP_URL.test(raw)) return attr;
        const target = epub.resolveFromDoc(docPath, raw.replace(/[?#].*$/, ''));
        const url = epub.has(target) ? copyAsset(target) : null;
        if (!url) { warnings.push(`${docPath}: asset not found (${raw})`); return attr; }
        touched = true;
        return `${name}="${escapeXml(url)}"`;
      });
      return touched ? next : tag;
    });
    return html.trim();
  };

  for (const d of epub.spineDocs()) {
    if (!d.path || !epub.has(d.path) || !/\.(x?html?|xml)$/i.test(d.path)) continue;
    const inner = rewriteDoc(d.path, epub.text(d.path));
    if (!inner) continue;
    sections.push(`<section class="et-chapter" epub:path="${escapeXml(d.path)}">\n${inner}\n</section>`);
  }

  const css = [
    ...stylesheets.map((u) => `@import url("${u}");`),
    buildPageCss(spec),
    `/* page breaks are driven by section wrappers in this single-file view */`,
    `.et-chapter { page-break-before: always; break-before: page; }`,
    `.et-chapter:first-of-type { page-break-before: auto; break-before: auto; }`,
    `.et-chapter ${spec.chapters || 'h1'}:first-child { page-break-before: auto !important; break-before: auto !important; }`,
  ].join('\n');

  const lang = (epub.meta().language || 'en').slice(0, 12).replace(/[^\w-]/g, '') || 'en';
  const html = `<!DOCTYPE html>
<html lang="${escapeXml(lang)}">
<head>
<meta charset="utf-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1"/>
<title>${escapeXml(epub.meta().title || slug)}</title>
<style>
${css}
</style>
</head>
<body>
${sections.join('\n')}
</body>
</html>
`;
  fs.writeFileSync(htmlPath, html, 'utf8');
  return { htmlPath, assetsDir, assets: [...assets.values()], stylesheets, sections: sections.length, warnings, slug, spec };
}

/** Find an installed Chromium-based browser, or null. */
export function findBrowser() {
  const env = process.env;
  const home = os.homedir();
  const candidates = [env.CHROME_PATH, env.BROWSER_PATH].filter(Boolean);
  if (process.platform === 'win32') {
    const roots = [env['PROGRAMFILES'], env['PROGRAMFILES(X86)'], env.LOCALAPPDATA, env.PROGRAMW6432].filter(Boolean);
    for (const r of roots) {
      candidates.push(path.join(r, 'Google', 'Chrome', 'Application', 'chrome.exe'));
      candidates.push(path.join(r, 'Microsoft', 'Edge', 'Application', 'msedge.exe'));
      candidates.push(path.join(r, 'Chromium', 'Application', 'chrome.exe'));
      candidates.push(path.join(r, 'BraveSoftware', 'Brave-Browser', 'Application', 'brave.exe'));
    }
  } else if (process.platform === 'darwin') {
    candidates.push('/Applications/Google Chrome.app/Contents/MacOS/Google Chrome');
    candidates.push('/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge');
    candidates.push('/Applications/Chromium.app/Contents/MacOS/Chromium');
    candidates.push('/Applications/Brave Browser.app/Contents/MacOS/Brave Browser');
  } else {
    candidates.push('/usr/bin/google-chrome', '/usr/bin/google-chrome-stable', '/usr/bin/chromium', '/usr/bin/chromium-browser', '/usr/bin/microsoft-edge', '/snap/bin/chromium');
  }
  for (const c of candidates) { try { if (fs.statSync(c).isFile()) return c; } catch { /* keep looking */ } }
  for (const name of ['google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser', 'microsoft-edge', 'brave-browser']) {
    const probe = spawnSync(process.platform === 'win32' ? 'where' : 'which', [name], { encoding: 'utf8' });
    if (probe.status === 0 && probe.stdout.trim()) return probe.stdout.trim().split(/\r?\n/)[0];
  }
  return null;
}

/** Render the HTML file to PDF with headless browser. Returns { ok, detail }. */
export function printHtmlToPdf(htmlPath, pdfPath, browser) {
  fs.mkdirSync(path.dirname(pdfPath), { recursive: true });
  fs.rmSync(pdfPath, { force: true });
  const args = [
    '--headless=new', '--disable-gpu', '--no-first-run', '--no-default-browser-check', '--disable-extensions',
    '--no-pdf-header-footer', '--print-to-pdf-no-header',
    '--run-all-compositor-stages-before-draw', '--virtual-time-budget=15000',
    `--print-to-pdf=${pdfPath}`, pathToFileURL(htmlPath).href,
  ];
  const res = spawnSync(browser, args, { encoding: 'utf8', timeout: 180000, windowsHide: true });
  if (fs.existsSync(pdfPath) && fs.statSync(pdfPath).size > 0) return { ok: true, detail: path.basename(browser) };
  const err = (res.stderr || res.stdout || res.error?.message || '').trim().split(/\r?\n/).slice(-3).join(' | ');
  return { ok: false, detail: err || `exit code ${res.status}` };
}
