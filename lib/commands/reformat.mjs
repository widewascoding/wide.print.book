// reformat: inject an A5 (or custom) page-layout stylesheet into every spine document.
import { addManifestItem, injectStylesheet, posixDir, posixJoin, posixRelative } from '../epub.mjs';
import { buildPageCss, resolveSpec } from '../paged.mjs';

export const PRINT_CSS_NAME = 'epub-toolkit-print.css';
export const PRINT_CSS_ID = 'epub-toolkit-print-css';

export function reformatEpub(epub, opts = {}) {
  const spec = resolveSpec(opts);
  const cssPath = posixJoin(epub.base, PRINT_CSS_NAME);

  epub.set(cssPath, buildPageCss(spec));
  epub.opf = addManifestItem(epub.opf, { id: PRINT_CSS_ID, href: PRINT_CSS_NAME, 'media-type': 'text/css' });

  const touched = [];
  const skipped = [];
  const seen = new Set();
  for (const d of epub.spineDocs()) {
    if (!d.path || seen.has(d.path) || !epub.has(d.path)) continue;
    seen.add(d.path);
    if (!/\.(x?html?|xml)$/i.test(d.path)) { skipped.push(`${d.path} (not XHTML)`); continue; }
    const xhtml = epub.text(d.path);
    const rel = posixRelative(posixDir(d.path), cssPath);
    const out = injectStylesheet(xhtml, rel);
    if (out == null) { skipped.push(`${d.path} (no <head> element)`); continue; }
    epub.set(d.path, out);
    touched.push(d.path);
  }

  epub.set(epub.opfPath, epub.opf);
  return { spec, cssPath, touched, skipped };
}
