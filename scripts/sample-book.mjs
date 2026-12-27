// Builds samples/sample-book.epub — a small ORIGINAL demo book used to exercise the toolkit.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { writeZip } from '../lib/zip.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const outFile = path.join(root, 'samples', 'sample-book.epub');

const CSS = `body { font-family: serif; margin: 0 5%; line-height: 1.4; }
h1 { text-align: center; font-size: 1.6em; margin: 1.2em 0 1em; }
p { text-indent: 1.2em; margin: 0; }
blockquote { margin: 1em 2em; font-style: italic; }
figure { text-align: center; margin: 1.2em 0; }
`;

const chapters = [
  {
    file: 'ch1.xhtml', id: 'ch1', title: 'The Lamplight',
    body: `<p>The lighthouse at Marrow Bay had been dark for eleven winters, and teh village had learned to read the night without it. Boats came home by the shape of the cliffs, by the smell of kelp, by habit.</p>
<p>Elin Voss was the first to say the lamp should burn again. She had recieved a letter from the harbor master that morning, and the letter sat in her coat pocket like a coal.</p>
<blockquote>“A light is a promise made in public,” her grandmother used to say.</blockquote>
<p>That evening she climbed the hundred and forty steps with a jar of oil in each hand.</p>`,
  },
  {
    file: 'ch2.xhtml', id: 'ch2', title: 'A Letter from Ostrey',
    body: `<p>The letter was short and the ink had run. Ostrey wanted the lantern room swept, the brass polished, and the great lens inspected before the spring tides.</p>
<p>Elin read it three times. Then she found her grandmother's old logbook behind the stove, its cover soft as cloth.</p>
<figure><img src="images/lamp.svg" alt="A sketch of the lantern"/><figcaption>The lamp, sketched from memory.</figcaption></figure>
<p>Every gardian of the bay had kept the same log, page after page of weather, and fear, and small acts of care.</p>`,
  },
  {
    file: 'ch3.xhtml', id: 'ch3', title: 'Low Tide',
    body: `<p>On the night the lamp first burned again, the fog came in thick and low, and the whole village stood along the seawall to watch.</p>
<p>The beam turned once, twice, and somewhere out past the breakwater a horn answered.</p>
<p>Elin wrote one line in the logbook before she slept: <em>Light kept. All well.</em></p>`,
  },
];

const coverSvg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 600 800" width="600" height="800">
  <rect width="600" height="800" fill="#14324a"/>
  <circle cx="300" cy="250" r="70" fill="#f6d67a"/>
  <rect x="250" y="320" width="100" height="330" fill="#f3efe6"/>
  <rect x="235" y="300" width="130" height="24" fill="#c9c2b4"/>
  <rect x="240" y="212" width="120" height="12" fill="#c9c2b4"/>
  <rect x="260" y="224" width="80" height="76" fill="#f6d67a" opacity="0.9"/>
  <path d="M0 650 Q150 610 300 646 T600 650 L600 800 L0 800 Z" fill="#0b2233"/>
  <text x="300" y="735" font-family="Georgia, serif" font-size="44" fill="#f3efe6" text-anchor="middle">The Lantern Keeper</text>
  <text x="300" y="778" font-family="Georgia, serif" font-size="26" fill="#c9c2b4" text-anchor="middle">of Marrow Bay</text>
</svg>`;

const lampSvg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 240 180" width="240" height="180">
  <rect width="240" height="180" fill="#f7f3ea"/>
  <rect x="95" y="60" width="50" height="80" fill="#d9d2c2"/>
  <rect x="86" y="52" width="68" height="10" fill="#8a8375"/>
  <rect x="100" y="24" width="40" height="30" fill="#f2c95c"/>
  <rect x="95" y="22" width="50" height="6" fill="#8a8375"/>
  <path d="M100 140 h40 l14 22 h-68 z" fill="#8a8375"/>
</svg>`;

const META_INF = `<?xml version="1.0" encoding="utf-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles>
    <rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>
  </rootfiles>
</container>
`;

const xhtml = (title, body) => `<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" xml:lang="en" lang="en">
<head>
  <meta charset="utf-8"/>
  <title>${title}</title>
  <link rel="stylesheet" type="text/css" href="style.css"/>
</head>
<body>
<h1>${title}</h1>
${body}
</body>
</html>
`;

const nav = `<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" xml:lang="en" lang="en">
<head><meta charset="utf-8"/><title>Contents</title><link rel="stylesheet" type="text/css" href="style.css"/></head>
<body>
<nav epub:type="toc" id="toc">
<h1>Contents</h1>
<ol>
${chapters.map((c) => `  <li><a href="${c.file}">${c.title}</a></li>`).join('\n')}
</ol>
</nav>
</body>
</html>
`;

const ncx = `<?xml version="1.0" encoding="utf-8"?>
<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1" xml:lang="en">
  <head><meta name="dtb:uid" content="urn:uuid:11111111-2222-3333-4444-555555555555"/><meta name="dtb:depth" content="1"/></head>
  <docTitle><text>The Lantern Keeper of Marrow Bay</text></docTitle>
  <navMap>
${chapters.map((c, i) => `    <navPoint id="nav-${c.id}" playOrder="${i + 1}"><navLabel><text>${c.title}</text></navLabel><content src="${c.file}"/></navPoint>`).join('\n')}
  </navMap>
</ncx>
`;

const opf = `<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="pub-id" xml:lang="en">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="pub-id">urn:uuid:11111111-2222-3333-4444-555555555555</dc:identifier>
    <dc:title>The Lantern Keeper of Marrow Bay</dc:title>
    <dc:creator>A. Writer</dc:creator>
    <dc:language>en</dc:language>
    <dc:publisher>Sample Press</dc:publisher>
    <dc:rights>Public domain dedication (sample text written for this toolkit)</dc:rights>
    <meta property="dcterms:modified">2026-01-01T00:00:00Z</meta>
  </metadata>
  <manifest>
    <item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
    <item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>
    <item id="css" href="style.css" media-type="text/css"/>
    <item id="cover-img" href="cover.svg" media-type="image/svg+xml" properties="cover-image"/>
    <item id="lamp-img" href="images/lamp.svg" media-type="image/svg+xml"/>
${chapters.map((c) => `    <item id="${c.id}" href="${c.file}" media-type="application/xhtml+xml"/>`).join('\n')}
  </manifest>
  <spine toc="ncx">
${chapters.map((c) => `    <itemref idref="${c.id}"/>`).join('\n')}
  </spine>
</package>
`;

const files = [
  { name: 'mimetype', data: 'application/epub+zip' },
  { name: 'META-INF/container.xml', data: META_INF },
  { name: 'OEBPS/content.opf', data: opf },
  { name: 'OEBPS/nav.xhtml', data: nav },
  { name: 'OEBPS/toc.ncx', data: ncx },
  { name: 'OEBPS/style.css', data: CSS },
  { name: 'OEBPS/cover.svg', data: coverSvg },
  { name: 'OEBPS/images/lamp.svg', data: lampSvg },
  ...chapters.map((c) => ({ name: `OEBPS/${c.file}`, data: xhtml(c.title, c.body) })),
];

fs.mkdirSync(path.dirname(outFile), { recursive: true });
fs.writeFileSync(outFile, writeZip(files));
console.log(`Sample written: ${outFile} (${files.length} files)`);
