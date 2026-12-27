//! Direct PDF printing support: page info and page rendering to PNG.
//!
//! This is the "print the PDF as it is" path — the PDF is only read, never turned into an EPUB.
//! The host renders the requested pages with `hayro` (a pure-Rust PDF rasterizer) into a folder
//! chosen by the caller; the desktop shell then sends those page pictures to the printer.

use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::Path;

use hayro::hayro_interpret::InterpreterSettings;
use hayro::hayro_syntax::{LoadPdfError, Pdf};
use hayro::vello_cpu::color::palette::css::WHITE;
use hayro::{render, PixmapSettings, RenderCache, RenderSettings};
use serde::Serialize;

/// Print resolution used when the caller does not pick one (dots per inch).
pub const DEFAULT_DPI: u32 = 300;
pub const MIN_DPI: u32 = 72;
pub const MAX_DPI: u32 = 600;

const ENCRYPTED_MSG: &str = "This PDF is password-protected (encrypted). Remove the protection in a PDF reader first, then print it again.";
/// Safety caps for very large pages: the longest side in pixels and the total pixel count.
const MAX_SIDE: f32 = 10_000.0;
const MAX_PIXELS: f32 = 40_000_000.0;

/// What `pdf.info` reports about a PDF: page count, title and the size of every page in points.
#[derive(Serialize, Clone, Debug)]
pub struct PdfInfo {
    pub input: String,
    pub pages: usize,
    pub title: String,
    /// `[width, height]` of each page in PDF points (1/72 inch), already rotated upright.
    pub sizes: Vec<[f32; 2]>,
}

/// One page rendered to a PNG file: `out_dir/page-<page>.png` (page is 1-based).
#[derive(Serialize, Clone, Debug)]
pub struct RenderedPage {
    pub page: usize,
    pub path: String,
    pub width: u32,
    pub height: u32,
    pub bytes: u64,
}

#[derive(Serialize, Clone, Debug)]
pub struct RenderResult {
    pub input: String,
    pub out_dir: String,
    pub dpi: u32,
    pub pages: Vec<RenderedPage>,
    pub bytes: u64,
}

fn display(path: &Path) -> String {
    path.display().to_string()
}

/// Read the PDF file and parse it with hayro; user-facing errors for missing, non-PDF, damaged
/// and encrypted files.
fn open_pdf(input: &Path) -> Result<Pdf, String> {
    if !input.is_file() {
        return Err(format!("File not found: {}", display(input)));
    }
    let bytes = std::fs::read(input).map_err(|e| format!("Cannot read {}: {e}", display(input)))?;
    let head = &bytes[..bytes.len().min(1024)];
    if !head.windows(5).any(|w| w == b"%PDF-") {
        return Err(format!("Not a PDF file: {} (no %PDF- header).", display(input)));
    }
    // hayro is safe Rust, but a damaged file can still hit a panic deep in the parser; never let
    // that take the host down.
    catch_unwind(AssertUnwindSafe(|| Pdf::new(bytes))).unwrap_or(Err(LoadPdfError::Invalid)).map_err(|e| match e {
        LoadPdfError::Decryption(_) => ENCRYPTED_MSG.to_string(),
        LoadPdfError::Invalid => format!("This PDF is damaged or could not be read: {}", display(input)),
    })
}

/// Decode a PDF text string (UTF-16 with BOM, or PDFDocEncoding approximated by Latin-1).
fn decode_text_string(raw: &[u8]) -> String {
    let s = if raw.starts_with(&[0xFE, 0xFF]) {
        String::from_utf16_lossy(&raw[2..].chunks_exact(2).map(|c| u16::from_be_bytes([c[0], c[1]])).collect::<Vec<u16>>())
    } else if raw.starts_with(&[0xFF, 0xFE]) {
        String::from_utf16_lossy(&raw[2..].chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect::<Vec<u16>>())
    } else {
        raw.iter().map(|&b| b as char).collect()
    };
    s.trim().trim_matches('\0').to_string()
}

fn fallback_title(input: &Path) -> String {
    input.file_stem().map(|s| s.to_string_lossy().to_string()).filter(|s| !s.is_empty()).unwrap_or_else(|| "document".into())
}

/// Page count, title and page sizes of a PDF (nothing is rendered and no file is written).
pub fn pdf_info(input: &Path) -> Result<PdfInfo, String> {
    let pdf = open_pdf(input)?;
    let pages = pdf.pages();
    if pages.is_empty() {
        return Err(format!("This PDF has no pages: {}", display(input)));
    }
    let title = pdf.metadata().title.as_deref().map(decode_text_string).filter(|t| !t.is_empty()).unwrap_or_else(|| fallback_title(input));
    let sizes = pages.iter().map(|p| { let (w, h) = p.render_dimensions(); [w, h] }).collect();
    Ok(PdfInfo { input: display(input), pages: pages.len(), title, sizes })
}

/// Parse a page list like "1-3, 5, 8-" for a PDF with `page_count` pages into sorted, unique,
/// 1-based page numbers. Blank text yields an empty list. A trailing dash means "to the last page".
pub fn parse_page_list(text: &str, page_count: usize) -> Result<Vec<usize>, String> {
    let mut pages = Vec::new();
    for item in text.split(|c: char| c == ',' || c == ';' || c.is_whitespace()).filter(|s| !s.is_empty()) {
        let bad = || format!("“{item}” is not a page number or range (use e.g. 1-3, 5, 8-)");
        let (a, b) = match item.split_once('-') {
            None => {
                let n: usize = item.parse().map_err(|_| bad())?;
                (n, n)
            }
            Some((a, b)) => {
                let a: usize = a.trim().parse().map_err(|_| bad())?;
                let b = if b.trim().is_empty() { page_count } else { b.trim().parse().map_err(|_| bad())? };
                (a, b)
            }
        };
        if a == 0 || b == 0 || a > page_count || b > page_count {
            return Err(format!("“{item}” is outside this PDF (pages 1-{page_count})"));
        }
        if a > b {
            return Err(format!("“{item}” runs backwards ({a} comes after {b})"));
        }
        pages.extend(a..=b);
    }
    pages.sort_unstable();
    pages.dedup();
    Ok(pages)
}

/// Render `pages` (1-based; empty = every page) of the PDF to PNG files in `out_dir`
/// (`page-0001.png`, …) at `dpi` dots per inch. The PDF itself is never modified.
pub fn render_pdf_pages(input: &Path, pages: &[usize], out_dir: &Path, dpi: u32) -> Result<RenderResult, String> {
    if !(MIN_DPI..=MAX_DPI).contains(&dpi) {
        return Err(format!("dpi must be between {MIN_DPI} and {MAX_DPI} (got {dpi})"));
    }
    let pdf = open_pdf(input)?;
    let count = pdf.pages().len();
    if count == 0 {
        return Err(format!("This PDF has no pages: {}", display(input)));
    }
    for &p in pages {
        if p == 0 || p > count {
            return Err(format!("Page {p} is outside this PDF (pages 1-{count})."));
        }
    }
    let wanted: Vec<usize> = if pages.is_empty() { (1..=count).collect() } else { let mut v = pages.to_vec(); v.sort_unstable(); v.dedup(); v };
    std::fs::create_dir_all(out_dir).map_err(|e| format!("Cannot create {}: {e}", display(out_dir)))?;

    // Render inside catch_unwind: a malformed page must become an error, not a crash.
    let rendered = catch_unwind(AssertUnwindSafe(|| -> Result<Vec<RenderedPage>, String> {
        let settings = InterpreterSettings::default();
        let render_settings = RenderSettings::default();
        let cache = RenderCache::new();
        let mut out = Vec::new();
        for &n in &wanted {
            let page = &pdf.pages()[n - 1];
            let (pw, ph) = page.render_dimensions();
            // Scale for the requested dpi, capped so a huge page cannot exhaust memory.
            let base = dpi as f32 / 72.0;
            let scale = base
                .min(MAX_SIDE / pw.max(1.0))
                .min(MAX_SIDE / ph.max(1.0))
                .min((MAX_PIXELS / (pw.max(1.0) * ph.max(1.0))).sqrt());
            let opts = PixmapSettings { x_scale: scale, y_scale: scale, bg_color: WHITE };
            let pixmap = render(page, &cache, &settings, &render_settings, &opts);
            let (width, height) = (pixmap.width() as u32, pixmap.height() as u32);
            let png = pixmap.into_png().map_err(|e| format!("Page {n} could not be encoded as PNG: {e}"))?;
            let path = out_dir.join(format!("page-{n:04}.png"));
            std::fs::write(&path, &png).map_err(|e| format!("Cannot write {}: {e}", display(&path)))?;
            out.push(RenderedPage { page: n, path: display(&path), width, height, bytes: png.len() as u64 });
        }
        Ok(out)
    }));
    let pages = match rendered {
        Ok(Ok(v)) => v,
        Ok(Err(e)) => return Err(e),
        Err(_) => return Err(format!("This PDF could not be rendered: {}", display(input))),
    };
    let bytes = pages.iter().map(|p| p.bytes).sum();
    Ok(RenderResult { input: display(input), out_dir: display(out_dir), dpi, pages, bytes })
}

/// Plain-text report of a render for the CLI.
pub fn format_render(r: &RenderResult) -> String {
    let mut s = format!("Rendered {} page(s) at {} dpi → {}\n", r.pages.len(), r.dpi, r.out_dir);
    for p in &r.pages {
        s.push_str(&format!("  page {:>3}  {:>5} × {:<5} px  {:>6}  {}\n", p.page, p.width, p.height, crate::inspect::fmt_bytes(p.bytes), p.path));
    }
    s
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn page_list_parsing() {
        assert_eq!(parse_page_list("", 5).unwrap(), Vec::<usize>::new());
        assert_eq!(parse_page_list(" 3 , 1-2 ; 5- ", 5).unwrap(), vec![1, 2, 3, 5]);
        assert_eq!(parse_page_list("2-2 2", 5).unwrap(), vec![2]);
        assert!(parse_page_list("0", 5).unwrap_err().contains("outside"));
        assert!(parse_page_list("6", 5).unwrap_err().contains("outside"));
        assert!(parse_page_list("4-2", 5).unwrap_err().contains("backwards"));
        assert!(parse_page_list("1-x", 5).unwrap_err().contains("not a page number"));
    }

    #[test]
    fn text_strings_decode() {
        assert_eq!(decode_text_string(b"Plain title"), "Plain title");
        assert_eq!(decode_text_string(&[0xFE, 0xFF, 0x00, 0x41, 0x20, 0xAC]), "A€");
        assert_eq!(decode_text_string(&[0xFF, 0xFE, 0x41, 0x00]), "A");
    }
}
