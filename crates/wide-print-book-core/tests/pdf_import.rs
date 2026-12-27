//! PDF import tests over small hand-built PDFs (no external fixture files).

use wide_print_book_core::epub::Epub;
use wide_print_book_core::inspect::{analyze, validate_with_report, Level};
use wide_print_book_core::pdf_import::{format_summary, import_pdf, PdfImportOptions, IMPORT_NOTE};
use std::path::{Path, PathBuf};

// ---- minimal PDF writer -------------------------------------------------------

struct Image {
    w: u32,
    h: u32,
    rgb: Vec<u8>,
}

#[derive(Default)]
struct Page {
    /// (x, distance from the top of the page, font size, text)
    texts: Vec<(f64, f64, f64, String)>,
    image: Option<Image>,
}

fn page(texts: &[(f64, f64, f64, &str)]) -> Page {
    Page { texts: texts.iter().map(|(x, top, size, t)| (*x, *top, *size, t.to_string())).collect(), image: None }
}

fn esc(s: &str) -> String {
    s.replace('\\', "\\\\").replace('(', "\\(").replace(')', "\\)")
}

fn adler32(data: &[u8]) -> u32 {
    let (mut a, mut b) = (1u32, 0u32);
    for &x in data {
        a = (a + x as u32) % 65521;
        b = (b + a) % 65521;
    }
    (b << 16) | a
}

/// zlib stream made of uncompressed ("stored") deflate blocks — good enough for /FlateDecode.
fn zlib_stored(data: &[u8]) -> Vec<u8> {
    let mut out = vec![0x78, 0x01];
    let mut chunks: Vec<&[u8]> = data.chunks(65535).collect();
    if chunks.is_empty() {
        chunks.push(&[]);
    }
    let n = chunks.len();
    for (i, c) in chunks.iter().enumerate() {
        out.push(if i + 1 == n { 1 } else { 0 });
        let len = c.len() as u16;
        out.extend_from_slice(&len.to_le_bytes());
        out.extend_from_slice(&(!len).to_le_bytes());
        out.extend_from_slice(c);
    }
    out.extend_from_slice(&adler32(data).to_be_bytes());
    out
}

fn build_pdf(pages: &[Page], info: Option<(&str, &str)>) -> Vec<u8> {
    // object 1 = catalog, 2 = pages, 3 = font; the rest are appended in order
    let mut objs: Vec<Vec<u8>> = vec![
        Vec::new(),
        Vec::new(),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>".to_vec(),
    ];
    let mut kids: Vec<u32> = Vec::new();
    for p in pages {
        let mut content = String::new();
        for (x, top, size, text) in &p.texts {
            content.push_str(&format!("BT /F1 {size} Tf 1 0 0 1 {x} {y:.2} Tm ({}) Tj ET\n", esc(text), y = 792.0 - top));
        }
        let mut res = String::from("<< /Font << /F1 3 0 R >>");
        if p.image.is_some() {
            let img_id = (objs.len() + 3) as u32;
            content.push_str("q 200 0 0 200 50 300 cm /Im0 Do Q\n");
            res.push_str(&format!(" /XObject << /Im0 {img_id} 0 R >>"));
        }
        res.push_str(" >>");
        let page_id = (objs.len() + 1) as u32;
        let content_id = page_id + 1;
        objs.push(format!("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources {res} /Contents {content_id} 0 R >>").into_bytes());
        objs.push(format!("<< /Length {} >>\nstream\n{content}endstream", content.len()).into_bytes());
        if let Some(img) = &p.image {
            let data = zlib_stored(&img.rgb);
            let mut s = format!(
                "<< /Type /XObject /Subtype /Image /Width {} /Height {} /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length {} >>\nstream\n",
                img.w, img.h, data.len()
            )
            .into_bytes();
            s.extend_from_slice(&data);
            s.extend_from_slice(b"\nendstream");
            objs.push(s);
        }
        kids.push(page_id);
    }
    let info_id = if info.is_some() {
        let (title, author) = info.unwrap();
        objs.push(format!("<< /Title ({}) /Author ({}) >>", esc(title), esc(author)).into_bytes());
        Some(objs.len() as u32)
    } else {
        None
    };
    let kids_str: Vec<String> = kids.iter().map(|k| format!("{k} 0 R")).collect();
    objs[0] = b"<< /Type /Catalog /Pages 2 0 R >>".to_vec();
    objs[1] = format!("<< /Type /Pages /Kids [{}] /Count {} >>", kids_str.join(" "), kids.len()).into_bytes();

    let mut out: Vec<u8> = b"%PDF-1.4\n%\xE2\xE3\xCF\xD3\n".to_vec();
    let mut offsets: Vec<usize> = Vec::new();
    for (i, body) in objs.iter().enumerate() {
        offsets.push(out.len());
        out.extend_from_slice(format!("{} 0 obj\n", i + 1).as_bytes());
        out.extend_from_slice(body);
        out.extend_from_slice(b"\nendobj\n");
    }
    let xref_at = out.len();
    out.extend_from_slice(format!("xref\n0 {}\n0000000000 65535 f \n", objs.len() + 1).as_bytes());
    for off in &offsets {
        out.extend_from_slice(format!("{off:010} 00000 n \n").as_bytes());
    }
    let info_part = info_id.map(|id| format!(" /Info {id} 0 R")).unwrap_or_default();
    out.extend_from_slice(format!("trailer\n<< /Size {} /Root 1 0 R{info_part} >>\nstartxref\n{xref_at}\n%%EOF\n", objs.len() + 1).as_bytes());
    out
}

// ---- helpers -------------------------------------------------------------------

fn tmp_dir(tag: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("wpb-pdf-{tag}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).unwrap();
    dir
}

fn write_pdf(dir: &Path, name: &str, bytes: &[u8]) -> PathBuf {
    let p = dir.join(name);
    std::fs::write(&p, bytes).unwrap();
    p
}

fn no_warnings(epub: &Epub) {
    let r = analyze(epub);
    let v = validate_with_report(epub, &r);
    let bad: Vec<String> = v.checks.iter().filter(|c| !matches!(c.level, Level::Pass)).map(|c| format!("{}: {}", c.name, c.detail)).collect();
    assert!(v.ok && bad.is_empty(), "validation problems: {bad:?}");
    assert!(r.broken_refs.is_empty(), "{:?}", r.broken_refs);
}

// ---- tests ---------------------------------------------------------------------

/// Three pages: a running header and page numbers that must disappear, two chapters,
/// two paragraphs on page 1 (the second one indented), and a paragraph running from page 2
/// onto page 3.
fn book() -> Vec<u8> {
    let p1 = page(&[
        (72.0, 40.0, 9.0, "THE TEST BOOK"),
        (72.0, 100.0, 22.0, "Chapter One"),
        (72.0, 140.0, 11.0, "This is the first paragraph of the book and it begins at the left margin"),
        (72.0, 155.5, 11.0, "with a short second line that ends here."),
        (90.0, 171.0, 11.0, "This second paragraph is indented and therefore it must start a new block"),
        (72.0, 186.5, 11.0, "on its own in the finished electronic book file with all of its words kept."),
        (300.0, 770.0, 9.0, "1"),
    ]);
    let p2 = page(&[
        (72.0, 40.0, 9.0, "THE TEST BOOK"),
        (72.0, 100.0, 22.0, "Chapter Two"),
        (72.0, 140.0, 11.0, "The third paragraph crosses the page boundary and keeps going"),
        (72.0, 155.5, 11.0, "on the next page of the document and this long line fills the whole width until the"),
        (300.0, 770.0, 9.0, "2"),
    ]);
    let p3 = page(&[(72.0, 40.0, 9.0, "THE TEST BOOK"), (72.0, 72.0, 11.0, "next page and ends the third paragraph right here."), (300.0, 770.0, 9.0, "3")]);
    build_pdf(&[p1, p2, p3], Some(("The Test Book", "Ada Tester")))
}

#[test]
fn imports_text_pdf_into_valid_epub() {
    let dir = tmp_dir("book");
    let input = write_pdf(&dir, "novel.pdf", &book());
    let out = dir.join("sub").join("novel.epub");
    let s = import_pdf(&input, &out, &PdfImportOptions::default()).unwrap();
    assert_eq!((s.pages, s.text_pages, s.image_pages, s.empty_pages), (3, 3, 0, 0));
    assert_eq!((s.chapters, s.headings, s.paragraphs, s.images), (2, 2, 3, 0));
    assert_eq!((s.title.as_str(), s.author.as_str(), s.language.as_str()), ("The Test Book", "Ada Tester", "en"));
    assert!(s.warnings.is_empty(), "{:?}", s.warnings);
    assert_eq!(s.bytes, std::fs::metadata(&out).unwrap().len() as usize);

    let epub = Epub::read(&out).unwrap();
    no_warnings(&epub);
    let m = epub.meta();
    assert_eq!((m.title.as_str(), m.creator.as_str(), m.language.as_str()), ("The Test Book", "Ada Tester", "en"));
    assert!(epub.opf.contains("<dc:description>") && epub.opf.contains(IMPORT_NOTE));
    assert!(epub.opf.contains("<dc:source>novel.pdf</dc:source>"));
    let nav = epub.text("OEBPS/nav.xhtml").unwrap();
    assert!(nav.contains(">Chapter One</a>") && nav.contains(">Chapter Two</a>"), "{nav}");

    let ch1 = epub.text("OEBPS/ch001.xhtml").unwrap();
    assert!(ch1.contains("<h1>Chapter One</h1>"), "{ch1}");
    assert!(ch1.contains("<p>This is the first paragraph of the book and it begins at the left margin with a short second line that ends here.</p>"), "{ch1}");
    assert!(ch1.contains("<p>This second paragraph is indented and therefore it must start a new block on its own in the finished electronic book file with all of its words kept.</p>"), "{ch1}");
    // no double title heading: the chapter already starts with its h1
    assert!(ch1.matches("<h1>Chapter One</h1>").count() == 1 && !ch1.contains("<h2>Chapter One</h2>"), "{ch1}");
    assert!(!ch1.contains("THE TEST BOOK"), "{ch1}");
    assert!(!ch1.contains(">1<") && !ch1.contains(">2<") && !ch1.contains(">3<"), "{ch1}");

    // the paragraph that runs over the page break is one paragraph, not two
    let ch2 = epub.text("OEBPS/ch002.xhtml").unwrap();
    assert!(ch2.contains("<p>The third paragraph crosses the page boundary and keeps going on the next page of the document and this long line fills the whole width until the next page and ends the third paragraph right here.</p>"), "{ch2}");

    // preview_content (what the reader shows) sees both chapters with real text
    let content = wide_print_book_core::content::preview_content(&epub);
    assert_eq!(content.chapters.len(), 2);
    assert_eq!(content.chapters[0].title, "Chapter One");
    assert!(content.chapters[0].words > 20 && content.chapters[1].words > 15);
    assert_eq!(content.title, "The Test Book");

    // re-importing the same bytes gives the same identifier (deterministic), new modified time is fine
    let out2 = dir.join("novel-again.epub");
    import_pdf(&input, &out2, &PdfImportOptions::default()).unwrap();
    let again = Epub::read(&out2).unwrap();
    let id_of = |e: &Epub| e.opf.split("<dc:identifier id=\"pub-id\">").nth(1).and_then(|s| s.split('<').next()).unwrap_or("").to_string();
    assert!(id_of(&epub).starts_with("urn:uuid:"), "{}", id_of(&epub));
    assert_eq!(id_of(&again), id_of(&epub));
    assert!(format_summary(&s).contains("2 chapter(s)"));
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn heading_levels_indent_and_hyphen_join() {
    let p = page(&[
        (72.0, 80.0, 24.0, "Big Heading"),
        (72.0, 115.0, 15.0, "Small Heading"),
        (72.0, 140.0, 12.2, "Tiny Heading"),
        (72.0, 170.0, 11.0, "First paragraph starts here and the next line is hyphen-"),
        (72.0, 185.0, 11.0, "ated across two lines but should be joined without a gap."),
        (90.0, 200.0, 11.0, "Second paragraph is indented so it starts a fresh paragraph and"),
        (72.0, 215.0, 11.0, "its continuation line sits at the margin again."),
    ]);
    let dir = tmp_dir("levels");
    let input = write_pdf(&dir, "levels.pdf", &build_pdf(&[p], None));
    let out = dir.join("levels.epub");
    let opts = PdfImportOptions { title: Some("Custom Title".into()), author: Some("Nobody".into()), language: Some("fr".into()) };
    let s = import_pdf(&input, &out, &opts).unwrap();
    assert_eq!((s.chapters, s.headings, s.paragraphs), (1, 3, 2));
    assert_eq!((s.title.as_str(), s.author.as_str(), s.language.as_str()), ("Custom Title", "Nobody", "fr"));
    let epub = Epub::read(&out).unwrap();
    no_warnings(&epub);
    let ch = epub.text("OEBPS/ch001.xhtml").unwrap();
    assert!(ch.contains("<h1>Big Heading</h1>"), "{ch}");
    assert!(ch.contains("<h2>Small Heading</h2>"), "{ch}");
    assert!(ch.contains("<h3>Tiny Heading</h3>"), "{ch}");
    assert!(ch.contains("<p>First paragraph starts here and the next line is hyphenated across two lines but should be joined without a gap.</p>"), "{ch}");
    assert!(ch.contains("<p>Second paragraph is indented so it starts a fresh paragraph and its continuation line sits at the margin again.</p>"), "{ch}");
    assert!(ch.contains("xml:lang=\"fr\""), "{ch}");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn scanned_page_keeps_its_image_as_png() {
    let mut p = Page::default();
    let (w, h) = (64u32, 64u32);
    let mut rgb = Vec::with_capacity((w * h * 3) as usize);
    for y in 0..h {
        for x in 0..w {
            rgb.extend_from_slice(&[(x * 4) as u8, (y * 5) as u8, 128]);
        }
    }
    p.image = Some(Image { w, h, rgb });
    let dir = tmp_dir("scan");
    let input = write_pdf(&dir, "scan.pdf", &build_pdf(&[page(&[]), p], None));
    let out = dir.join("scan.epub");
    let s = import_pdf(&input, &out, &PdfImportOptions::default()).unwrap();
    assert_eq!((s.pages, s.text_pages, s.image_pages, s.empty_pages, s.images), (2, 0, 1, 1, 1));
    assert_eq!(s.chapters, 1);
    assert!(s.warnings.iter().any(|w| w.contains("No text layer")), "{:?}", s.warnings);
    assert!(s.warnings.iter().any(|w| w.contains("left out")), "{:?}", s.warnings);
    let epub = Epub::read(&out).unwrap();
    let r = analyze(&epub);
    let v = validate_with_report(&epub, &r);
    assert!(v.ok, "{v:?}");
    assert!(r.broken_refs.is_empty(), "{:?}", r.broken_refs);
    let png = epub.buffer("OEBPS/images/page-0002.png").expect("png page image");
    assert!(png.starts_with(&[0x89, b'P', b'N', b'G', 0x0D, 0x0A, 0x1A, 0x0A]), "not a PNG");
    assert!(epub.opf.contains("href=\"images/page-0002.png\" media-type=\"image/png\""), "{}", epub.opf);
    let ch = epub.text("OEBPS/ch001.xhtml").unwrap();
    assert!(ch.contains("<div class=\"page-image\"><img src=\"images/page-0002.png\" alt=\"Page 2\"/></div>"), "{ch}");
    let content = wide_print_book_core::content::preview_content(&epub);
    assert_eq!(content.chapters.len(), 1);
    assert!(content.chapters[0].words > 0, "image-only chapter keeps its title text for the reader");
    assert!(content.chapters[0].html.contains("<img"), "{}", content.chapters[0].html);
    assert!(content.assets.iter().any(|a| a.mime == "image/png" && a.path == "OEBPS/images/page-0002.png"));
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn long_pdf_without_headings_is_split_into_parts() {
    // 12 pages of plain body text, no headings -> "Pages 1–10" and "Pages 11–12"
    let pages: Vec<Page> = (0..12).map(|_| page(&[(72.0, 72.0, 11.0, "Just a line of ordinary body text on this page of the document."), (300.0, 770.0, 9.0, "x")])).collect();
    let dir = tmp_dir("parts");
    let input = write_pdf(&dir, "plain.pdf", &build_pdf(&pages, None));
    let out = dir.join("plain.epub");
    let s = import_pdf(&input, &out, &PdfImportOptions::default()).unwrap();
    assert_eq!((s.pages, s.chapters, s.headings), (12, 2, 0));
    assert_eq!(s.title, "plain");
    let epub = Epub::read(&out).unwrap();
    no_warnings(&epub);
    let nav = epub.text("OEBPS/nav.xhtml").unwrap();
    assert!(nav.contains(">Pages 1–10</a>") && nav.contains(">Pages 11–12</a>"), "{nav}");
    let ch1 = epub.text("OEBPS/ch001.xhtml").unwrap();
    assert!(ch1.contains("<h2>Pages 1–10</h2>"), "{ch1}");
    assert_eq!(ch1.matches("<p>").count(), 10, "{ch1}");
    let ch2 = epub.text("OEBPS/ch002.xhtml").unwrap();
    assert_eq!(ch2.matches("<p>").count(), 2, "{ch2}");
    // the one-letter "x" footer was treated as a page number and dropped
    assert!(!ch1.contains("<p>x</p>"), "{ch1}");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn bad_inputs_are_refused_with_clear_messages() {
    let dir = tmp_dir("bad");
    let out = dir.join("out.epub");
    let missing = dir.join("nope.pdf");
    assert!(import_pdf(&missing, &out, &PdfImportOptions::default()).unwrap_err().contains("File not found"));

    let text = write_pdf(&dir, "fake.pdf", b"hello, I am not a PDF");
    let err = import_pdf(&text, &out, &PdfImportOptions::default()).unwrap_err();
    assert!(err.contains("Not a PDF file"), "{err}");
    assert!(!out.exists());

    // output == input (also with different case on Windows) is refused and the file stays untouched
    let input = write_pdf(&dir, "Book.PDF", &book());
    let before = std::fs::read(&input).unwrap();
    let same = import_pdf(&input, &input, &PdfImportOptions::default()).unwrap_err();
    assert!(same.contains("must differ"), "{same}");
    let upper = dir.join("book.pdf");
    if upper.exists() {
        let err = import_pdf(&input, &upper, &PdfImportOptions::default()).unwrap_err();
        assert!(err.contains("must differ"), "{err}");
    }
    assert_eq!(std::fs::read(&input).unwrap(), before);

    // a blank PDF (no text layer, no image) is refused too
    let blank = write_pdf(&dir, "blank.pdf", &build_pdf(&[page(&[])], None));
    let err = import_pdf(&blank, &out, &PdfImportOptions::default()).unwrap_err();
    assert!(err.contains("no text layer"), "{err}");
    assert!(!out.exists());

    // damaged PDF bytes never panic, they come back as an error
    let mut damaged = book();
    let cut = damaged.len() * 2 / 3;
    damaged.truncate(cut);
    let damaged_path = write_pdf(&dir, "damaged.pdf", &damaged);
    assert!(import_pdf(&damaged_path, &out, &PdfImportOptions::default()).is_err());
    let _ = std::fs::remove_dir_all(&dir);
}
