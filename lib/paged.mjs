// Trim sizes, margin parsing and the generated print stylesheet.

export const TRIM_SIZES = {
  A3: [297, 420], A4: [210, 297], A5: [148, 210], A6: [105, 148],
  B5: [176, 250], B6: [125, 176], B7: [88, 125],
  'US-Trade': [152.4, 228.6], Digest: [139.7, 215.9], 'Mass-Market': [107.95, 174.63],
  'Royal': [156, 234], 'Crown-Quarto': [189, 246], 'Square-8': [203.2, 203.2],
  Letter: [215.9, 279.4], Legal: [215.9, 355.6],
};

/** Parse a CSS-like length into millimetres. Bare numbers are treated as mm. */
export function toMm(value, fallback) {
  if (value == null || value === '') return fallback;
  const m = String(value).trim().toLowerCase().match(/^(-?\d+(?:\.\d+)?)\s*(mm|cm|in|pt|px)?$/);
  if (!m) throw new Error(`Cannot parse length "${value}". Use e.g. 18mm, 1.5cm, 0.7in.`);
  const n = parseFloat(m[1]);
  const unit = m[2] || 'mm';
  return n * { mm: 1, cm: 10, in: 25.4, pt: 25.4 / 72, px: 25.4 / 96 }[unit];
}

export function resolveSize(name) {
  const key = String(name || 'A5').trim();
  const preset = Object.keys(TRIM_SIZES).find((k) => k.toLowerCase() === key.toLowerCase());
  if (preset) return { sizeName: preset, w: TRIM_SIZES[preset][0], h: TRIM_SIZES[preset][1] };
  // Custom "WxH". Units: mm by default, or in/cm via suffix. Bare small numbers (both <= 20)
  // are read as inches, so "6x9" means the classic 6 x 9 inch US Trade trim.
  const m = key.toLowerCase().match(/^(\d+(?:\.\d+)?)\s*(mm|cm|in)?\s*[x×]\s*(\d+(?:\.\d+)?)\s*(mm|cm|in)?$/);
  if (m) {
    const a = parseFloat(m[1]);
    const b = parseFloat(m[3]);
    const unitOf = (u, n) => (u ? { mm: 1, cm: 10, in: 25.4 }[u] : n <= 20 ? 25.4 : 1);
    const w = r(a * unitOf(m[2], a));
    const h = r(b * unitOf(m[4], b));
    return { sizeName: `${key}mm`, w, h };
  }
  throw new Error(`Unknown trim size "${name}". Presets: ${Object.keys(TRIM_SIZES).join(', ')} — or give WxH, e.g. 135x216 (mm), 135mmx216mm, or 6x9 (inches).`);
}

export function resolveSpec(opts = {}) {
  const { sizeName, w, h } = resolveSize(opts.size);
  const num = (v, fb) => (v == null || v === '' ? fb : parseFloat(v));
  const spec = {
    sizeName, w, h,
    bleed: toMm(opts.bleed, 0),
    inside: toMm(opts.inside, 18),
    outside: toMm(opts.outside, 15),
    top: toMm(opts.top, 18),
    bottom: toMm(opts.bottom, 20),
    fontSize: num(opts['font-size'], 11),
    lineHeight: num(opts['line-height'], 1.5),
    font: opts.font || 'Georgia, "Times New Roman", Times, serif',
    align: opts.align === 'left' ? 'left' : 'justify',
    chapters: opts.chapters === undefined ? 'h1' : opts.chapters,
  };
  for (const k of ['inside', 'outside', 'top', 'bottom', 'bleed']) {
    if (!(spec[k] >= 0)) throw new Error(`Margin "${k}" must be zero or a positive length.`);
  }
  return spec;
}

const r = (n) => Math.round(n * 100) / 100;
const mm = (n) => `${r(n)}mm`;

/**
 * Stylesheet injected last into every spine document. Reflowable readers ignore @page size,
 * while print renderers (browsers, PDF engines) honour it.
 */
export function buildPageCss(s) {
  const b = s.bleed;
  const pageW = s.w + 2 * b;
  const pageH = s.h + 2 * b;
  const L = [];
  L.push(`/* epub-toolkit · page layout: trim ${s.sizeName} ${r(s.w)}x${r(s.h)}mm${b ? ` + ${b}mm bleed` : ''} · ${s.fontSize}pt/${s.lineHeight} */`);
  L.push(`@page {`);
  L.push(`  size: ${mm(pageW)} ${mm(pageH)};`);
  L.push(`  margin: ${mm(s.top + b)} ${mm(s.outside + b)} ${mm(s.bottom + b)} ${mm(s.inside + b)};`);
  L.push(`}`);
  L.push(`@page :left  { margin-left: ${mm(s.outside + b)}; margin-right: ${mm(s.inside + b)}; }`);
  L.push(`@page :right { margin-left: ${mm(s.inside + b)}; margin-right: ${mm(s.outside + b)}; }`);
  L.push(`@page :first { margin-left: ${mm(s.inside + b)}; margin-right: ${mm(s.outside + b)}; }`);
  L.push(``);
  L.push(`html { font-size: ${s.fontSize}pt; }`);
  L.push(`body {`);
  L.push(`  font-family: ${s.font};`);
  L.push(`  font-size: ${s.fontSize}pt !important;`);
  L.push(`  line-height: ${s.lineHeight} !important;`);
  L.push(`  text-align: ${s.align} !important;`);
  L.push(`  margin: 0 !important;`);
  L.push(`  padding: 0 !important;`);
  L.push(`  hyphens: auto;`);
  L.push(`  -webkit-hyphens: auto;`);
  L.push(`  widows: 2;`);
  L.push(`  orphans: 2;`);
  L.push(`}`);
  L.push(`p { margin: 0; widows: 2; orphans: 2; }`);
  if (s.align === 'justify') L.push(`p + p { text-indent: 1.25em; }`);
  L.push(`h1, h2, h3, h4, h5, h6 {`);
  L.push(`  text-indent: 0;`);
  L.push(`  text-align: left;`);
  L.push(`  line-height: 1.25;`);
  L.push(`  page-break-after: avoid;`);
  L.push(`  break-after: avoid-page;`);
  L.push(`  page-break-inside: avoid;`);
  L.push(`  break-inside: avoid;`);
  L.push(`}`);
  L.push(`h1 { font-size: 1.7em; margin: 0 0 1.4em; text-align: center; }`);
  L.push(`h2 { font-size: 1.3em; margin: 1.4em 0 0.6em; }`);
  L.push(`h3 { font-size: 1.1em; margin: 1.2em 0 0.4em; }`);
  if (s.chapters) {
    L.push(`${s.chapters} { page-break-before: always !important; break-before: page !important; margin-top: 0; }`);
  } else {
    L.push(`h1, h2, h3 { margin-top: 1.4em; }`);
  }
  L.push(`img, svg, image { max-width: 100% !important; height: auto !important; }`);
  L.push(`img { page-break-inside: avoid; break-inside: avoid; }`);
  L.push(`figure, table, pre, blockquote { page-break-inside: avoid; break-inside: avoid; }`);
  L.push(`blockquote { margin: 1em 1.8em; }`);
  L.push(`table { width: 100%; max-width: 100%; border-collapse: collapse; font-size: 0.9em; }`);
  L.push(`pre { white-space: pre-wrap; overflow-wrap: anywhere; font-size: 0.82em; line-height: 1.35; }`);
  L.push(`code, kbd, samp, tt { font-family: "Courier New", Courier, monospace; font-size: 0.9em; }`);
  L.push(`a { color: inherit; text-decoration: none; }`);
  L.push(`hr { border: 0; border-top: 1px solid #999; width: 30%; margin: 1.4em auto; }`);
  L.push(`p:empty, div:empty { display: none; }`);
  return L.join('\n') + '\n';
}
