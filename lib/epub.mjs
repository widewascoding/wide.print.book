// EPUB container model: read an .epub, query/parse OPF + XHTML, write it back.
import fs from 'node:fs';
import { readZip, writeZip } from './zip.mjs';

export const posixDir = (p) => { const i = p.lastIndexOf('/'); return i < 0 ? '' : p.slice(0, i); };
export const posixJoin = (...parts) => parts.filter((x) => x != null && x !== '').join('/').replace(/\/{2,}/g, '/');
export const safeDecode = (s) => { try { return decodeURIComponent(s); } catch { return s; } };

export function posixRelative(fromDir, toPath) {
  const from = fromDir ? fromDir.split('/') : [];
  const to = toPath.split('/');
  let i = 0;
  while (i < from.length && i < to.length - 1 && from[i] === to[i]) i++;
  return [...Array(from.length - i).fill('..'), ...to.slice(i)].join('/');
}

export function escapeXml(s) {
  return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');
}

function unescapeXml(s) {
  return String(s)
    .replace(/&#x([0-9a-f]+);/gi, (_, h) => String.fromCodePoint(parseInt(h, 16)))
    .replace(/&#(\d+);/g, (_, d) => String.fromCodePoint(parseInt(d, 10)))
    .replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&amp;/g, '&');
}

/** Parse attributes out of a single XML start tag. */
export function parseAttrs(tag) {
  const attrs = {};
  const re = /([\w:.-]+)\s*=\s*(?:"([^"]*)"|'([^']*)')/g;
  let m;
  while ((m = re.exec(tag))) attrs[m[1]] = unescapeXml(m[2] ?? m[3] ?? '');
  return attrs;
}

const NAMED_ENTITIES = {
  nbsp: ' ', amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", mdash: '—', ndash: '–', hellip: '…',
  lsquo: '‘', rsquo: '’', ldquo: '“', rdquo: '”', copy: '©', reg: '®', trade: '™', times: '×',
  middot: '·', bull: '•', deg: '°', laquo: '«', raquo: '»', shy: '', zwnj: '', zwj: '', thinsp: ' ', ensp: ' ', emsp: ' ',
};

export function decodeEntities(s) {
  return s
    .replace(/&#x([0-9a-f]+);/gi, (_, h) => { try { return String.fromCodePoint(parseInt(h, 16)); } catch { return ' '; } })
    .replace(/&#(\d+);/g, (_, d) => { try { return String.fromCodePoint(parseInt(d, 10)); } catch { return ' '; } })
    .replace(/&([a-z]+);/gi, (m, name) => (name.toLowerCase() in NAMED_ENTITIES ? NAMED_ENTITIES[name.toLowerCase()] : ' '));
}

/** Visible text of an XHTML document (tags/scripts/styles removed, entities decoded, whitespace collapsed). */
export function htmlToText(xhtml) {
  return decodeEntities(
    xhtml
      .replace(/<\?xml[^>]*\?>/gi, ' ')
      .replace(/<!--[\s\S]*?-->/g, ' ')
      .replace(/<(script|style|head|title)\b[\s\S]*?<\/\1>/gi, ' ')
      .replace(/<[^>]+>/g, ' ')
  ).replace(/\s+/g, ' ').trim();
}

export function countWords(text) {
  const m = text.match(/[A-Za-z0-9]+(?:['’\-][A-Za-z0-9]+)*/g);
  return m ? m.length : 0;
}

export function countImages(xhtml) {
  return (xhtml.match(/<img\b/gi) || []).length + (xhtml.match(/<image\b/gi) || []).length;
}

// ---- OPF helpers ----------------------------------------------------------

export function manifestItems(opf) {
  const block = opf.match(/<manifest\b[^>]*>([\s\S]*?)<\/manifest>/);
  if (!block) return [];
  return (block[1].match(/<item\b[^>]*\/?>/g) || []).map(parseAttrs);
}

export function spineItems(opf) {
  const block = opf.match(/<spine\b[^>]*>([\s\S]*?)<\/spine>/);
  if (!block) return [];
  return (block[1].match(/<itemref\b[^>]*\/?>/g) || []).map(parseAttrs);
}

export function opfMeta(opf) {
  const pick = (name) => {
    const m = opf.match(new RegExp(`<dc:${name}\\b[^>]*>([\\s\\S]*?)</dc:${name}>`, 'i'));
    return m ? decodeEntities(m[1].replace(/<[^>]+>/g, '')).trim() : '';
  };
  return {
    title: pick('title'),
    creator: pick('creator'),
    language: pick('language'),
    publisher: pick('publisher'),
    date: pick('date'),
    rights: pick('rights'),
    description: pick('description'),
  };
}

/** Add (or replace by id/href) a manifest item in the OPF text. */
export function addManifestItem(opf, item) {
  const blockRe = /<manifest\b[^>]*>([\s\S]*?)<\/manifest>/;
  const m = opf.match(blockRe);
  if (!m) throw new Error('OPF has no <manifest> element.');
  const items = m[1].match(/<item\b[^>]*\/?>/g) || [];
  const kept = items.filter((tag) => {
    const a = parseAttrs(tag);
    return a.id !== item.id && a.href !== item.href;
  });
  const attrStr = Object.entries(item)
    .filter(([, v]) => v != null && v !== '')
    .map(([k, v]) => `${k}="${escapeXml(v)}"`)
    .join(' ');
  kept.push(`<item ${attrStr}/>`);
  const inner = `\n    ${kept.join('\n    ')}\n  `;
  return opf.replace(m[0], () => m[0].replace(m[1], () => inner));
}

/** Insert a stylesheet link as the last element of <head>. Returns null when the document has no <head>. */
export function injectStylesheet(xhtml, href, marker = 'paged') {
  const link = `<link rel="stylesheet" type="text/css" href="${escapeXml(href)}" data-epub-toolkit="${marker}"/>`;
  let out = xhtml.replace(new RegExp(`<link\\b[^>]*data-epub-toolkit="${marker}"[^>]*>\\s*`, 'gi'), '');
  if (/<\/head>/i.test(out)) return out.replace(/<\/head>/i, () => `${link}\n</head>`);
  if (/<head\b[^>]*>/i.test(out)) return out.replace(/<head\b[^>]*>/i, (m) => `${m}\n${link}`);
  return null;
}

// ---- Epub class -----------------------------------------------------------

export class Epub {
  /** @param {string} file path to an .epub */
  static read(file) {
    const buf = fs.readFileSync(file);
    const entries = readZip(buf);
    if (!entries.has('META-INF/container.xml')) throw new Error('Not an EPUB: META-INF/container.xml is missing.');
    const container = entries.get('META-INF/container.xml').data.toString('utf8');
    const rf = container.match(/<rootfile\b[^>]*>/i);
    const opfPath = rf ? parseAttrs(rf[0])['full-path'] : null;
    if (!opfPath || !entries.has(opfPath)) throw new Error('Could not locate the OPF package document.');
    return new Epub(entries, file, opfPath);
  }

  constructor(entries, sourcePath, opfPath) {
    this.entries = entries;
    this.sourcePath = sourcePath;
    this.opfPath = opfPath;
    this.base = posixDir(opfPath);
    this.opf = entries.get(opfPath).data.toString('utf8');
  }

  get firstEntryName() { return this.entries.keys().next().value; }
  has(name) { return this.entries.has(name); }
  text(name) { const e = this.entries.get(name); return e ? e.data.toString('utf8') : null; }
  buffer(name) { const e = this.entries.get(name); return e ? e.data : null; }
  set(name, text) { this.entries.set(name, { data: Buffer.from(text, 'utf8'), method: 8, isDir: false }); }
  setBuffer(name, buf) { this.entries.set(name, { data: buf, method: 8, isDir: false }); }
  delete(name) { this.entries.delete(name); }

  /** Resolve an href from the OPF against the OPF's directory. */
  resolveFromOpf(href) { return posixJoin(this.base, safeDecode(String(href).split('#')[0])); }
  resolveFromDoc(docPath, href) { return posixJoin(posixDir(docPath), safeDecode(String(href).split('#')[0])); }

  manifest() { return manifestItems(this.opf); }
  spine() { return spineItems(this.opf); }
  meta() { return opfMeta(this.opf); }

  /** Manifest idrefs from spine, resolved to { idref, href, path, item }. */
  spineDocs() {
    const byId = new Map(this.manifest().map((m) => [m.id, m]));
    return this.spine().map((ref) => {
      const item = byId.get(ref.idref) || null;
      return { ...ref, item, href: item?.href ?? null, path: item ? this.resolveFromOpf(item.href) : null };
    });
  }

  save(file) {
    const list = [...this.entries.entries()].map(([name, e]) => ({ name, data: e.data }));
    fs.writeFileSync(file, writeZip(list));
  }
}
