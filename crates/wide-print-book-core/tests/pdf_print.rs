//! Direct PDF printing tests: page info and page rendering over small hand-built PDFs
//! (no external fixture files).

use wide_print_book_core::pdf_print::{pdf_info, render_pdf_pages, DEFAULT_DPI, MAX_DPI, MIN_DPI};
use std::path::{Path, PathBuf};

// ---- minimal PDF writer -------------------------------------------------------

/// A PDF with 200 × 300 pt pages. Object 1 = catalog, 2 = pages, 3 = Helvetica; then each page
/// with its content stream, an optional Info dictionary and an optional (locked) Encrypt dict.
fn build_pdf(contents: &[&str], title: Option<&str>, encrypt: bool) -> Vec<u8> {
    let mut objs: Vec<Vec<u8>> = vec![
        b"<< /Type /Catalog /Pages 2 0 R >>".to_vec(),
        Vec::new(),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>".to_vec(),
    ];
    let mut kids = Vec::new();
    for content in contents {
        let page_id = objs.len() + 1;
        objs.push(format!("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] /Resources << /Font << /F1 3 0 R >> >> /Contents {} 0 R >>", page_id + 1).into_bytes());
        objs.push(format!("<< /Length {} >>\nstream\n{content}\nendstream", content.len()).into_bytes());
        kids.push(format!("{page_id} 0 R"));
    }
    let mut extra = String::new();
    if let Some(t) = title {
        objs.push(format!("<< /Title ({t}) >>").into_bytes());
        extra.push_str(&format!(" /Info {} 0 R", objs.len()));
    }
    if encrypt {
        // A user password the empty password cannot satisfy: reading must fail as "encrypted".
        objs.push(b"<< /Filter /Standard /V 1 /R 2 /O <0000000000000000000000000000000000000000000000000000000000000000> /U <0000000000000000000000000000000000000000000000000000000000000000> /P -4 >>".to_vec());
        extra.push_str(&format!(" /Encrypt {} 0 R", objs.len()));
    }
    objs[1] = format!("<< /Type /Pages /Kids [{}] /Count {} >>", kids.join(" "), contents.len()).into_bytes();

    let mut out: Vec<u8> = b"%PDF-1.4\n".to_vec();
    let mut offsets = Vec::new();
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
    out.extend_from_slice(format!("trailer\n<< /Size {} /Root 1 0 R{extra} >>\nstartxref\n{xref_at}\n%%EOF\n", objs.len() + 1).as_bytes());
    out
}

// ---- helpers -------------------------------------------------------------------

fn tmp_dir(tag: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("wpb-pdfprint-{tag}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    std::fs::create_dir_all(&dir).unwrap();
    dir
}

fn write_file(dir: &Path, name: &str, bytes: &[u8]) -> PathBuf {
    let p = dir.join(name);
    std::fs::write(&p, bytes).unwrap();
    p
}

/// Decode a PNG picture into (width, height, channels, pixel bytes).
fn decode_png(path: &Path) -> (u32, u32, usize, Vec<u8>) {
    let decoder = png::Decoder::new(std::io::BufReader::new(std::fs::File::open(path).unwrap()));
    let mut reader = decoder.read_info().unwrap();
    let mut buf = vec![0u8; reader.output_buffer_size()];
    let frame = reader.next_frame(&mut buf).unwrap();
    buf.truncate(frame.buffer_size());
    let channels = match frame.color_type {
        png::ColorType::Rgb => 3,
        png::ColorType::Rgba => 4,
        png::ColorType::Grayscale => 1,
        png::ColorType::GrayscaleAlpha => 2,
        png::ColorType::Indexed => panic!("unexpected indexed PNG"),
    };
    (frame.width, frame.height, channels, buf)
}

fn pixel(pixels: &[u8], channels: usize, width: u32, x: u32, y: u32) -> &[u8] {
    let i = (y * width + x) as usize * channels;
    &pixels[i..i + channels]
}

// Black rectangle over the whole page | text near the bottom edge of a white page.
const BLACK_PAGE: &str = "0 0 0 rg 0 0 200 300 re f";
const WHITE_PAGE: &str = "BT /F1 10 Tf 10 10 Td (Page 2) Tj ET";

#[test]
fn info_and_render_pages() {
    let dir = tmp_dir("render");
    let pdf = write_file(&dir, "two-pages.pdf", &build_pdf(&[BLACK_PAGE, WHITE_PAGE], Some("Two Pages"), false));

    // page info: page count, title and page sizes in points; nothing is rendered or written
    let info = pdf_info(&pdf).unwrap();
    assert_eq!(info.pages, 2);
    assert_eq!(info.title, "Two Pages");
    assert_eq!(info.sizes, vec![[200.0, 300.0], [200.0, 300.0]]);
    assert!(!dir.join("out").exists());

    // render only page 1 at 144 dpi: 200 × 300 pt → 400 × 600 px
    let out = dir.join("out");
    let res = render_pdf_pages(&pdf, &[1], &out, 144).unwrap();
    assert_eq!(res.pages.len(), 1);
    let p = &res.pages[0];
    assert_eq!((p.page, p.width, p.height), (1, 400, 600));
    assert_eq!(res.dpi, 144);
    assert!(p.path.ends_with("page-0001.png"), "{}", p.path);
    assert_eq!(p.bytes, std::fs::metadata(&p.path).unwrap().len());
    assert_eq!(res.bytes, p.bytes);
    assert!(!out.join("page-0002.png").exists(), "only the chosen page is rendered");
    let (w, h, ch, px) = decode_png(Path::new(&p.path));
    assert_eq!((w, h), (400, 600));
    assert_eq!(px.len(), (w * h) as usize * ch);
    // the page is painted opaque black (the rectangle covers the whole page)
    for (x, y) in [(0, 0), (200, 300), (399, 599)] {
        let c = pixel(&px, ch, w, x, y);
        assert!(c[0] < 40 && c[1] < 40 && c[2] < 40 && (ch < 4 || c[3] > 200), "pixel {x},{y} should be opaque black, got {c:?}");
    }

    // unsorted duplicates of both pages: rendered once each, in page order; the text page keeps a white background
    let res2 = render_pdf_pages(&pdf, &[2, 1, 2], &out, 144).unwrap();
    assert_eq!(res2.pages.iter().map(|p| p.page).collect::<Vec<_>>(), vec![1, 2]);
    let (w2, h2, ch2, px2) = decode_png(&out.join("page-0002.png"));
    let c = pixel(&px2, ch2, w2, w2 / 2, h2 / 2);
    assert!(c[0] > 200 && c[1] > 200 && c[2] > 200, "the middle of page 2 should be white, got {c:?}");
    assert_ne!(px2, px, "the two pages must not render the same");

    // an empty page list renders every page at the default resolution
    let all = render_pdf_pages(&pdf, &[], &dir.join("all"), DEFAULT_DPI).unwrap();
    assert_eq!(all.dpi, DEFAULT_DPI);
    // 200 × 300 pt at 300 dpi = 833.3 × 1250 px
    assert_eq!(all.pages.iter().map(|p| (p.page, p.width, p.height)).collect::<Vec<_>>(), vec![(1, 833, 1250), (2, 833, 1250)]);
}

#[test]
fn title_falls_back_to_the_file_name() {
    let dir = tmp_dir("title");
    let pdf = write_file(&dir, "no-title-here.pdf", &build_pdf(&[WHITE_PAGE], None, false));
    assert_eq!(pdf_info(&pdf).unwrap().title, "no-title-here");
    let titled = write_file(&dir, "other.pdf", &build_pdf(&[WHITE_PAGE], Some("Real Title"), false));
    assert_eq!(pdf_info(&titled).unwrap().title, "Real Title");
}

#[test]
fn bad_inputs_are_refused_with_clear_messages() {
    let dir = tmp_dir("bad");
    let good = write_file(&dir, "good.pdf", &build_pdf(&[BLACK_PAGE, WHITE_PAGE], None, false));
    let out = dir.join("out");

    // missing file
    let missing = dir.join("no-such.pdf");
    let e = render_pdf_pages(&missing, &[], &out, 72).unwrap_err();
    assert!(e.starts_with("File not found: "), "{e}");
    assert!(pdf_info(&missing).unwrap_err().starts_with("File not found: "));

    // not a PDF at all
    let junk = write_file(&dir, "junk.pdf", b"this is not a PDF");
    let e = render_pdf_pages(&junk, &[], &out, 72).unwrap_err();
    assert!(e.contains("Not a PDF file") && e.contains("junk.pdf"), "{e}");
    assert!(pdf_info(&junk).unwrap_err().contains("Not a PDF file"));

    // a truncated / damaged PDF
    let damaged = write_file(&dir, "damaged.pdf", b"%PDF-1.4\n1 0 obj\n<< /Type /Catalog /Pages 9 0 R >>\nendobj\n");
    let e = render_pdf_pages(&damaged, &[], &out, 72).unwrap_err();
    assert!(e.contains("damaged or could not be read"), "{e}");
    assert!(pdf_info(&damaged).unwrap_err().contains("damaged or could not be read"));

    // an encrypted (password-protected) PDF: no password prompt, a clear explanation instead
    let locked = write_file(&dir, "locked.pdf", &build_pdf(&[BLACK_PAGE], None, true));
    let e = render_pdf_pages(&locked, &[], &out, 72).unwrap_err();
    assert!(e.contains("password-protected") && e.contains("encrypted"), "{e}");
    assert!(pdf_info(&locked).unwrap_err().contains("password-protected"));

    // page numbers and dpi are checked before anything is rendered or written
    let e = render_pdf_pages(&good, &[1, 5], &out, 72).unwrap_err();
    assert_eq!(e, "Page 5 is outside this PDF (pages 1-2).");
    let e = render_pdf_pages(&good, &[0], &out, 72).unwrap_err();
    assert_eq!(e, "Page 0 is outside this PDF (pages 1-2).");
    let e = render_pdf_pages(&good, &[1], &out, MIN_DPI - 1).unwrap_err();
    assert_eq!(e, "dpi must be between 72 and 600 (got 71)");
    let e = render_pdf_pages(&good, &[1], &out, MAX_DPI + 1).unwrap_err();
    assert_eq!(e, "dpi must be between 72 and 600 (got 601)");
    assert!(!out.exists(), "a refused render writes nothing");

    // a PDF with no pages
    let empty = write_file(&dir, "empty.pdf", &build_pdf(&[], None, false));
    assert!(pdf_info(&empty).unwrap_err().contains("no pages"), "{}", pdf_info(&empty).unwrap_err());
}
