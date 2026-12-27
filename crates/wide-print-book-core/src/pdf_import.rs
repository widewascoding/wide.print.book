//! PDF import: turn a PDF's text layer into a reflowable EPUB copy.
//!
//! There is no PDF renderer in this toolkit, so "import PDF" means: read the text with its
//! position and font size (`pdf_extract` drives the page content streams), group the glyphs
//! into lines, paragraphs and headings, drop running headers and page numbers, and write a
//! fresh EPUB 3. Pages without any text (scanned books) keep their embedded page image instead
//! (JPEG as-is, or raw RGB/Gray pixels re-encoded as PNG).
//!
//! What is *not* preserved: the original page size, fonts, colours, tables, footnotes,
//! multi-column reading order, vector drawings and illustrations on text pages.

use std::collections::HashMap;
use std::path::Path;

use pdf_extract::{decode_text_string, output_doc, Dictionary, Document, MediaBox, Object, OutputDev, OutputError, Transform};
use serde::{Deserialize, Serialize};

use crate::text::{count_words, escape_xml};
use crate::zip::{write_zip, ZipEntry};

/// Written into `dc:description` of every imported book.
pub const IMPORT_NOTE: &str =
    "Reflowable copy converted from a PDF by wide.print.book: the text is kept; the original page layout, fonts and vector artwork are not.";

/// PDFs without any detected headings are split into chapters of about this many pages.
const PAGES_PER_PART: usize = 10;

const ENCRYPTED_MSG: &str = "This PDF is password-protected (encrypted). Remove the protection in a PDF reader first, then import it again.";

#[derive(Debug, Clone, Default, Serialize, Deserialize)]
pub struct PdfImportSummary {
    /// Path of the EPUB that was written.
    pub output: String,
    pub title: String,
    pub author: String,
    pub language: String,
    /// Pages in the PDF.
    pub pages: usize,
    /// Pages that contributed text.
    pub text_pages: usize,
    /// Pages without text that were imported as their embedded page image (scans).
    pub image_pages: usize,
    /// Pages without text and without a usable image.
    pub empty_pages: usize,
    pub chapters: usize,
    pub paragraphs: usize,
    pub headings: usize,
    pub images: usize,
    pub words: usize,
    pub bytes: usize,
    pub warnings: Vec<String>,
}

#[derive(Debug, Clone, Default)]
pub struct PdfImportOptions {
    /// Overrides the PDF's `/Title` (default: Info title, then the file name).
    pub title: Option<String>,
    /// Overrides the PDF's `/Author`.
    pub author: Option<String>,
    /// Overrides the PDF's catalog `/Lang` (default "en").
    pub language: Option<String>,
}

// ---- glyph collection ------------------------------------------------------

#[derive(Debug, Clone)]
struct Glyph {
    x: f64,
    y: f64, // y grows downwards (flipped from PDF user space)
    size: f64,
    w: f64,
    ch: String,
}

#[derive(Default)]
struct GlyphCollector {
    height: f64,
    current: Vec<Glyph>,
    pages: Vec<Vec<Glyph>>,
}

impl OutputDev for GlyphCollector {
    fn begin_page(&mut self, _page_num: u32, media_box: &MediaBox, _art_box: Option<(f64, f64, f64, f64)>) -> Result<(), OutputError> {
        self.height = (media_box.ury - media_box.lly).abs();
        self.current.clear();
        Ok(())
    }

    fn end_page(&mut self) -> Result<(), OutputError> {
        self.pages.push(std::mem::take(&mut self.current));
        Ok(())
    }

    fn output_character(&mut self, trm: &Transform, width: f64, _spacing: f64, font_size: f64, ch: &str) -> Result<(), OutputError> {
        let x = trm.m31;
        let y = self.height - trm.m32;
        let scale = (trm.m11 * trm.m22).abs().sqrt();
        let size = font_size * if scale.is_finite() { scale } else { 1.0 };
        if !(x.is_finite() && y.is_finite() && size.is_finite()) || size <= 0.1 || size > 500.0 {
            return Ok(());
        }
        let mut clean = String::new();
        for c in ch.chars() {
            if c == '\u{a0}' || c == '\u{2007}' || c == '\u{202f}' {
                clean.push(' ');
            } else if c.is_control() || c == '\u{feff}' || c == '\u{fffd}' {
                continue;
            } else {
                clean.push(c);
            }
        }
        if clean.is_empty() {
            return Ok(());
        }
        self.current.push(Glyph { x, y, size, w: width.max(0.0) * size, ch: clean });
        Ok(())
    }

    fn begin_word(&mut self) -> Result<(), OutputError> {
        Ok(())
    }

    fn end_word(&mut self) -> Result<(), OutputError> {
        Ok(())
    }

    fn end_line(&mut self) -> Result<(), OutputError> {
        Ok(())
    }
}

// ---- lines -----------------------------------------------------------------

#[derive(Debug, Clone)]
struct Line {
    text: String,
    x0: f64,
    x1: f64,
    y: f64,
    size: f64,
}

struct Cluster<'a> {
    y: f64,
    size: f64,
    glyphs: Vec<&'a Glyph>,
}

/// Group a page's glyphs into text lines (baseline clusters) with their extent and size.
fn build_lines(glyphs: &[Glyph]) -> Vec<Line> {
    let mut order: Vec<&Glyph> = glyphs.iter().collect();
    order.sort_by(|a, b| a.y.total_cmp(&b.y).then(a.x.total_cmp(&b.x)));

    let mut clusters: Vec<Cluster> = Vec::new();
    for g in order {
        if let Some(c) = clusters.last_mut() {
            let tol = 0.4 * c.size.max(g.size);
            if (g.y - c.y).abs() <= tol {
                c.glyphs.push(g);
                if g.size > c.size {
                    c.size = g.size;
                    c.y = g.y;
                }
                continue;
            }
        }
        clusters.push(Cluster { y: g.y, size: g.size, glyphs: vec![g] });
    }

    let mut lines: Vec<Line> = clusters.into_iter().filter_map(|c| line_from_cluster(c.glyphs)).collect();
    lines.retain(|l| !l.text.is_empty());
    lines.sort_by(|a, b| a.y.total_cmp(&b.y).then(a.x0.total_cmp(&b.x0)));
    lines
}

fn line_from_cluster(mut glyphs: Vec<&Glyph>) -> Option<Line> {
    glyphs.sort_by(|a, b| a.x.total_cmp(&b.x));
    let mut text = String::new();
    let mut x0 = f64::INFINITY;
    let mut x1 = f64::NEG_INFINITY;
    let mut last_end = f64::NEG_INFINITY;
    let mut last_size = 0.0f64;
    let mut pending_space = false;
    let mut count = 0usize;
    let mut size = 0.0f64;
    let mut y_sum = 0.0f64;
    let mut y_n = 0usize;
    let mut prev: Option<&Glyph> = None;

    for g in glyphs {
        if g.ch.chars().all(|c| c.is_whitespace()) {
            if !text.is_empty() {
                pending_space = true;
            }
            // a real space glyph advances the pen; remember where it ended so the following
            // word does not also trigger a gap-based space
            last_end = last_end.max(g.x + g.w);
            prev = None;
            continue;
        }
        // fake bold / shadow copies paint the same glyph twice at (almost) the same spot
        if let Some(p) = prev {
            if p.ch == g.ch && (g.x - p.x).abs() < 0.2 * g.size && (g.y - p.y).abs() < 0.2 * g.size {
                continue;
            }
        }
        let zero_width = g.w <= 0.05 * g.size; // combining marks and zero-width glyphs
        if !zero_width {
            let gap = g.x - last_end;
            let threshold = 0.18 * g.size.max(last_size);
            if !text.is_empty() && (pending_space || gap > threshold) && !text.ends_with(' ') {
                text.push(' ');
            }
            pending_space = false;
            x0 = x0.min(g.x);
            x1 = x1.max(g.x + g.w);
            last_end = g.x + g.w;
            last_size = g.size;
            count += 1;
            if g.size > size + 0.01 {
                size = g.size;
                y_sum = g.y;
                y_n = 1;
            } else if (g.size - size).abs() <= 0.01 {
                y_sum += g.y;
                y_n += 1;
            }
        }
        text.push_str(&g.ch);
        prev = Some(g);
    }

    while text.ends_with(' ') {
        text.pop();
    }
    while text.starts_with(' ') {
        text.remove(0);
    }
    if text.is_empty() || count == 0 {
        return None;
    }
    Some(Line { text, x0, x1, y: y_sum / y_n.max(1) as f64, size })
}

// ---- page furniture (running headers, footers, page numbers) ---------------

fn collapse_ws(s: &str) -> String {
    s.split_whitespace().collect::<Vec<_>>().join(" ")
}

/// Key that ignores page numbers, so "12 / 240" and "13 / 240" count as the same footer.
fn furniture_key(text: &str) -> String {
    let mut out = String::new();
    let mut in_digits = false;
    for c in collapse_ws(text).chars() {
        if c.is_ascii_digit() {
            if !in_digits {
                out.push('#');
                in_digits = true;
            }
        } else {
            in_digits = false;
            out.push(c);
        }
    }
    out
}

fn valid_roman(s: &str) -> bool {
    // m{0,3}(cm|cd|d?c{0,3})(xc|xl|l?x{0,3})(ix|iv|v?i{0,3})
    fn take<'a>(s: &'a str, opts: &[&str]) -> &'a str {
        for o in opts {
            if let Some(rest) = s.strip_prefix(o) {
                return rest;
            }
        }
        s
    }
    let mut s = s;
    for o in ["mmmm", "mmm", "mm", "m"] {
        if let Some(r) = s.strip_prefix(o) {
            s = r;
            break;
        }
    }
    s = take(s, &["cm", "cd", "dccc", "dcc", "dc", "d", "ccc", "cc", "c"]);
    s = take(s, &["xc", "xl", "lxxx", "lxx", "lx", "l", "xxx", "xx", "x"]);
    s = take(s, &["ix", "iv", "viii", "vii", "vi", "v", "iii", "ii", "i"]);
    s.is_empty()
}

/// A line that is nothing but a page number ("12", "- 12 -", "12 / 240", "Page 12", "xii").
fn looks_like_page_number(text: &str) -> bool {
    let t = collapse_ws(text);
    if t.is_empty() || t.len() > 24 {
        return false;
    }
    let lower = t.to_ascii_lowercase();
    let body = lower.strip_prefix("page ").or_else(|| lower.strip_prefix("p. ")).unwrap_or(&lower).trim();
    let trimmed = body.trim_matches(|c: char| c.is_whitespace() || matches!(c, '-' | '–' | '—' | '·' | '.' | '|'));
    if !trimmed.is_empty() && trimmed.chars().all(|c| c.is_ascii_digit()) {
        return true;
    }
    // "12 / 240", "12 of 240", "12-240"
    let parts: Vec<&str> = trimmed.split(|c: char| c == '/' || c == '-' || c == '–').flat_map(|p| p.split(" of ")).map(str::trim).filter(|p| !p.is_empty()).collect();
    if parts.len() == 2 && parts.iter().all(|p| p.chars().all(|c| c.is_ascii_digit())) {
        return true;
    }
    // lower-case roman numeral ("xii") — only when it really is a valid Roman number and not
    // an ordinary word that happens to use the same letters ("mix", "mid", "mill", "mild")
    const ROMAN_WORDS: [&str; 12] = ["mix", "mid", "mill", "mild", "mi", "di", "vi", "mm", "cd", "dc", "cm", "lcd"];
    if !trimmed.is_empty() && trimmed.len() <= 8 && trimmed.chars().all(|c| "ivxlcdm".contains(c)) && valid_roman(trimmed) && !ROMAN_WORDS.contains(&trimmed) {
        return true;
    }
    false
}

/// Drop the first/last line of each page when it repeats on many pages (running header or
/// footer, page numbers normalised away) or when it is just a page number.
fn strip_running_lines(pages: &mut [Vec<Line>]) {
    let n = pages.len();
    let threshold = ((n as f64) * 0.4).ceil() as usize;
    let mut counts: HashMap<String, usize> = HashMap::new();
    if n >= 3 {
        for p in pages.iter() {
            if p.len() < 2 {
                continue;
            }
            *counts.entry(furniture_key(&p[0].text)).or_default() += 1;
            *counts.entry(furniture_key(&p[p.len() - 1].text)).or_default() += 1;
        }
    }
    for p in pages.iter_mut() {
        if p.is_empty() {
            continue;
        }
        let last = p.len() - 1;
        let repeated_last = p.len() >= 2 && counts.get(&furniture_key(&p[last].text)).copied().unwrap_or(0) >= threshold.max(2);
        if repeated_last || (looks_like_page_number(&p[last].text) && (p.len() >= 2 || n > 1)) {
            p.pop();
        }
        if p.is_empty() {
            continue;
        }
        let repeated_first = p.len() >= 2 && counts.get(&furniture_key(&p[0].text)).copied().unwrap_or(0) >= threshold.max(2);
        if repeated_first || looks_like_page_number(&p[0].text) {
            p.remove(0);
        }
    }
    // a repeated header/footer could sit second-from-the-edge when the outermost line was a
    // page number that is already gone; one pass is enough for the common layouts.
}

// ---- paragraphs and headings -----------------------------------------------

#[derive(Debug, Clone)]
struct Block {
    text: String,
    level: Option<u8>,
    size: f64,
    x0: f64,
    x1: f64,
    left: f64,
    right: f64,
}

/// Font size that carries the most glyphs across the whole document.
fn body_size(pages: &[Vec<Glyph>]) -> f64 {
    let mut hist: HashMap<i32, usize> = HashMap::new();
    for g in pages.iter().flatten() {
        if g.ch.chars().all(|c| c.is_whitespace()) {
            continue;
        }
        *hist.entry((g.size * 2.0).round() as i32).or_default() += 1;
    }
    hist.into_iter().max_by_key(|(size, count)| (*count, *size)).map(|(s, _)| s as f64 / 2.0).unwrap_or(11.0)
}

fn heading_level(size: f64, body: f64) -> Option<u8> {
    let ratio = size / body.max(1.0);
    if ratio >= 1.5 {
        Some(1)
    } else if ratio >= 1.2 {
        Some(2)
    } else if ratio >= 1.08 {
        Some(3)
    } else {
        None
    }
}

fn mode_rounded(values: impl Iterator<Item = f64>) -> Option<f64> {
    let mut hist: HashMap<i64, usize> = HashMap::new();
    for v in values {
        *hist.entry((v * 2.0).round() as i64).or_default() += 1;
    }
    hist.into_iter().max_by_key(|(v, c)| (*c, *v)).map(|(v, _)| v as f64 / 2.0)
}

fn median(mut values: Vec<f64>) -> Option<f64> {
    if values.is_empty() {
        return None;
    }
    values.sort_by(|a, b| a.total_cmp(b));
    let mid = values.len() / 2;
    Some(if values.len() % 2 == 0 { (values[mid - 1] + values[mid]) / 2.0 } else { values[mid] })
}

enum Join {
    Soft,      // drop the hyphen (`-`, `‐`, `­`) and glue the next line on
    Space,     // separate with a single space
}

fn decide_join(text: &str, next: &str) -> Join {
    let last = text.chars().last();
    let first = next.chars().next();
    match (last, first) {
        (Some('\u{00ad}'), _) => Join::Soft,
        (Some('-'), Some(c)) if c.is_lowercase() => Join::Soft,
        (Some('\u{2010}'), Some(c)) if c.is_lowercase() => Join::Soft,
        _ => Join::Space,
    }
}

fn append_line(text: &mut String, next: &str) {
    match decide_join(text, next) {
        Join::Soft => {
            text.pop();
            text.push_str(next);
        }
        Join::Space => {
            text.push(' ');
            text.push_str(next);
        }
    }
}

/// Turn one page's lines into heading and paragraph blocks.
fn page_blocks(lines: &[Line], body: f64) -> Vec<Block> {
    let clean: Vec<(&Line, String)> = lines.iter().map(|l| (l, collapse_ws(&l.text))).filter(|(_, t)| !t.is_empty()).collect();
    if clean.is_empty() {
        return Vec::new();
    }

    let is_body = |l: &Line| (l.size - body).abs() <= 0.08 * body;
    let left = mode_rounded(clean.iter().filter(|(l, _)| is_body(l)).map(|(l, _)| l.x0)).or_else(|| mode_rounded(clean.iter().map(|(l, _)| l.x0))).unwrap_or(0.0);
    let right = mode_rounded(clean.iter().filter(|(l, _)| is_body(l)).map(|(l, _)| l.x1)).unwrap_or_else(|| clean.iter().map(|(l, _)| l.x1).fold(f64::NEG_INFINITY, f64::max));

    let mut gaps: Vec<f64> = Vec::new();
    let mut prev_body: Option<&Line> = None;
    for (l, _) in &clean {
        if !is_body(l) {
            continue;
        }
        if let Some(p) = prev_body {
            let d = l.y - p.y;
            if d > 0.7 * body && d < 3.0 * body {
                gaps.push(d);
            }
        }
        prev_body = Some(l);
    }
    let leading = median(gaps).filter(|m| *m >= 0.85 * body && *m <= 2.4 * body).unwrap_or(1.3 * body);

    let mut out: Vec<Block> = Vec::new();
    let mut text = String::new();
    let mut level: Option<u8> = None;
    let mut size = 0.0f64;
    let mut last_y = 0.0f64;
    let mut last_x0 = 0.0f64;
    let mut last_size = 0.0f64;
    let mut x0 = 0.0f64;
    let mut x1 = 0.0f64;
    let mut open = false;

    let flush = |text: &mut String, level: Option<u8>, size: f64, x0: f64, x1: f64, out: &mut Vec<Block>| {
        let t = collapse_ws(text);
        if !t.is_empty() {
            out.push(Block { text: t, level, size, x0, x1, left, right });
        }
        text.clear();
    };

    for (l, t) in &clean {
        let lv = heading_level(l.size, body);
        let mut start = !open;
        if open {
            let gap = l.y - last_y;
            match (level, lv) {
                (None, None) => {
                    let size_jump = (l.size - last_size).abs() > 0.09 * last_size.max(body);
                    // first-line indent: indented relative to the line before it, so the
                    // continuation lines of an indented block (quotes, verse) stay together
                    let indented = l.x0 - last_x0 > 0.7 * l.size;
                    let gapped = gap > leading + 0.3 * body || gap > 2.2 * leading;
                    start = size_jump || indented || gapped;
                }
                (Some(a), Some(b)) => {
                    start = a != b || gap > 1.5 * l.size || (l.size - last_size).abs() > 0.08 * last_size;
                }
                _ => start = true,
            }
        }
        if start {
            flush(&mut text, level, size, x0, x1, &mut out);
            level = lv;
            size = l.size;
            x0 = l.x0;
            x1 = l.x1;
            text.clear();
            text.push_str(t);
            open = true;
        } else if let Some(lv) = lv {
            // a heading that wraps onto a second line: keep the bigger of the two sizes
            if l.size > size {
                size = l.size;
                level = Some(lv);
            } else {
                size = size.max(l.size);
            }
            append_line(&mut text, t);
            x1 = x1.max(l.x1);
        } else {
            append_line(&mut text, t);
            x1 = l.x1;
        }
        last_y = l.y;
        last_x0 = l.x0;
        last_size = l.size;
    }
    if open {
        flush(&mut text, level, size, x0, x1, &mut out);
    }
    out
}

// ---- page images (scanned pages) -------------------------------------------

struct ImageAsset {
    /// Path relative to the chapter documents ("images/page-0007.jpg").
    href: String,
    mime: &'static str,
    data: Vec<u8>,
}

fn encode_png(width: u32, height: u32, rgb: &[u8]) -> Option<Vec<u8>> {
    let mut out = Vec::new();
    {
        let mut encoder = png::Encoder::new(&mut out, width, height);
        encoder.set_color(png::ColorType::Rgb);
        encoder.set_depth(png::BitDepth::Eight);
        let mut writer = encoder.write_header().ok()?;
        writer.write_image_data(rgb).ok()?;
        writer.finish().ok()?;
    }
    Some(out)
}

/// The largest embedded image of a page, when it can be used as-is or re-encoded as PNG.
fn page_image(doc: &Document, page_id: (u32, u16), page_no: usize) -> Option<ImageAsset> {
    let images = doc.get_page_images(page_id).ok()?;
    let best = images.into_iter().filter(|i| i.width >= 64 && i.height >= 64).max_by_key(|i| i.width.saturating_mul(i.height))?;
    let (w, h) = (best.width as usize, best.height as usize);
    let filters: Vec<String> = best.filters.clone().unwrap_or_default();
    let name = |ext: &str| format!("images/page-{:04}.{ext}", page_no);

    if filters.len() == 1 && filters[0] == "DCTDecode" {
        // JPEG streams are valid JPEG files already
        if best.content.len() > 4 && best.content[0] == 0xFF && best.content[1] == 0xD8 {
            return Some(ImageAsset { href: name("jpg"), mime: "image/jpeg", data: best.content.to_vec() });
        }
        return None;
    }
    let only_flate = filters.iter().all(|f| f == "FlateDecode");
    if !only_flate || best.bits_per_component != Some(8) {
        return None;
    }
    let space = best.color_space.clone().unwrap_or_default();
    let channels = match space.as_str() {
        "DeviceRGB" | "CalRGB" | "RGB" => 3,
        "DeviceGray" | "CalGray" | "G" => 1,
        "DeviceCMYK" | "CMYK" => 4,
        _ => return None,
    };
    let stream = doc.get_object(best.id).ok()?.as_stream().ok()?;
    let raw = stream.decompressed_content().ok()?;
    let need = w.checked_mul(h)?.checked_mul(channels)?;
    if raw.len() < need {
        return None;
    }
    let rgb: Vec<u8> = match channels {
        1 => raw[..need].iter().flat_map(|&g| [g, g, g]).collect(),
        3 => raw[..need].to_vec(),
        _ => {
            let mut v = Vec::with_capacity(w * h * 3);
            for px in raw[..need].chunks_exact(4) {
                let k = 255 - px[3] as u32;
                for &c in &px[..3] {
                    v.push(((255 - c as u32) * k / 255) as u8);
                }
            }
            v
        }
    };
    let png = encode_png(w as u32, h as u32, &rgb)?;
    Some(ImageAsset { href: name("png"), mime: "image/png", data: png })
}

// ---- document structure ----------------------------------------------------

#[derive(Debug, Clone)]
enum Item {
    Text(Block),
    Image { href: String, page: usize },
}

#[derive(Debug, Clone)]
struct PagedItem {
    page: usize,
    item: Item,
}

#[derive(Debug, Clone)]
struct Chapter {
    title: String,
    items: Vec<PagedItem>,
}

fn split_into_chapters(items: Vec<PagedItem>, total_pages: usize, doc_title: &str) -> Vec<Chapter> {
    let has = |lv: u8| items.iter().any(|it| matches!(&it.item, Item::Text(b) if b.level == Some(lv)));
    let split_level = if has(1) {
        Some(1)
    } else if has(2) {
        Some(2)
    } else {
        None
    };

    if let Some(lv) = split_level {
        let mut chapters: Vec<Chapter> = Vec::new();
        let mut cur: Option<Chapter> = None;
        let mut front: Vec<PagedItem> = Vec::new();
        for it in items {
            let is_split = matches!(&it.item, Item::Text(b) if b.level == Some(lv));
            if is_split {
                if let Some(c) = cur.take() {
                    if !c.items.is_empty() {
                        chapters.push(c);
                    }
                }
                let title = match &it.item {
                    Item::Text(b) => chapter_title(&b.text),
                    Item::Image { .. } => unreachable!(),
                };
                cur = Some(Chapter { title, items: vec![it] });
            } else if let Some(c) = cur.as_mut() {
                c.items.push(it);
            } else {
                front.push(it);
            }
        }
        if let Some(c) = cur {
            if !c.items.is_empty() {
                chapters.push(c);
            }
        }
        if !front.is_empty() {
            chapters.insert(0, Chapter { title: "Front matter".into(), items: front });
        }
        return chapters;
    }

    // No headings at all: short PDFs become one chapter, longer ones are grouped by page range.
    if total_pages <= PAGES_PER_PART {
        return if items.is_empty() { Vec::new() } else { vec![Chapter { title: doc_title.to_string(), items }] };
    }
    let mut chapters: Vec<Chapter> = Vec::new();
    let mut cur: Option<Chapter> = None;
    for it in items {
        let part = (it.page.saturating_sub(1)) / PAGES_PER_PART; // 0-based part index
        let same_part = cur.as_ref().and_then(|c| c.items.first()).map(|f| (f.page.saturating_sub(1)) / PAGES_PER_PART == part).unwrap_or(false);
        if !same_part {
            if let Some(c) = cur.take() {
                if !c.items.is_empty() {
                    chapters.push(c);
                }
            }
            let first = part * PAGES_PER_PART + 1;
            let last = ((part + 1) * PAGES_PER_PART).min(total_pages);
            cur = Some(Chapter { title: format!("Pages {first}–{last}"), items: Vec::new() });
        }
        if let Some(c) = cur.as_mut() {
            c.items.push(it);
        }
    }
    if let Some(c) = cur {
        if !c.items.is_empty() {
            chapters.push(c);
        }
    }
    chapters
}

/// Heading text used as a chapter title (single line, not too long).
fn chapter_title(text: &str) -> String {
    let t = collapse_ws(text);
    if t.chars().count() <= 90 {
        return t;
    }
    let cut: String = t.chars().take(87).collect();
    format!("{}…", cut.trim_end())
}

// ---- EPUB assembly ---------------------------------------------------------

fn same_file(input: &Path, output: &Path) -> bool {
    let canon = |p: &Path| std::fs::canonicalize(p).ok();
    if let (Some(a), Some(b)) = (canon(input), canon(output)) {
        if a == b {
            return true;
        }
    }
    let norm = |p: &Path| {
        let abs = if p.is_absolute() { p.to_path_buf() } else { std::env::current_dir().map(|d| d.join(p)).unwrap_or_else(|_| p.to_path_buf()) };
        let parent = abs.parent().map(|d| canon(d).unwrap_or_else(|| d.to_path_buf())).unwrap_or_default();
        match abs.file_name() {
            // Windows paths are case-insensitive
            Some(n) => parent.join(n.to_string_lossy().to_lowercase()),
            None => abs,
        }
    };
    norm(input) == norm(output)
}

/// Deterministic `urn:uuid:` derived from the input bytes, so re-importing the same PDF gives
/// the same identifier.
fn uuid_urn(data: &[u8]) -> String {
    let mut a: u64 = 0xcbf2_9ce4_8422_2325;
    let mut b: u64 = 0x9e37_79b9_7f4a_7c15;
    for (i, &x) in data.iter().enumerate() {
        a = (a ^ x as u64).wrapping_mul(0x0000_0100_0000_01b3);
        b = b.rotate_left(9) ^ (x as u64).wrapping_mul(0x9e37_79b9_7f4a_7c15) ^ (i as u64) << 3;
    }
    a ^= a >> 33;
    a = a.wrapping_mul(0xff51_afd7_ed55_8ccd);
    a ^= a >> 33;
    b ^= b >> 29;
    b = b.wrapping_mul(0xc4ce_b9fe_1a85_ec53);
    b ^= b >> 32;
    let mut s: Vec<char> = format!("{a:016x}{b:016x}").chars().collect();
    s[12] = '4'; // version 4
    s[16] = ['8', '9', 'a', 'b'][(s[16] as u8 as usize) & 3];
    let s: String = s.into_iter().collect();
    format!("urn:uuid:{}-{}-{}-{}-{}", &s[0..8], &s[8..12], &s[12..16], &s[16..20], &s[20..32])
}

fn utc_now_iso() -> String {
    let secs = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0);
    let days = secs.div_euclid(86_400);
    let rem = secs.rem_euclid(86_400);
    // civil date from days since 1970-01-01 (Howard Hinnant's algorithm)
    let z = days + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = if m <= 2 { y + 1 } else { y };
    format!("{y:04}-{m:02}-{d:02}T{:02}:{:02}:{:02}Z", rem / 3600, (rem % 3600) / 60, rem % 60)
}

const CSS: &str = "body { margin: 0 0.5em; line-height: 1.5; }\nh1, h2, h3 { text-align: center; margin: 1.2em 0 0.8em; line-height: 1.25; }\np { margin: 0; text-indent: 1.2em; text-align: justify; }\nh1 + p, h2 + p, h3 + p { text-indent: 0; }\ndiv.page-image { text-align: center; margin: 0.6em 0; page-break-after: always; }\nimg { max-width: 100%; height: auto; }\n";

fn chapter_xhtml(lang: &str, ch: &Chapter) -> String {
    let mut body = String::new();
    let starts_with_title_heading = matches!(ch.items.first(), Some(PagedItem { item: Item::Text(b), .. }) if b.level.is_some() && b.text == ch.title);
    if !starts_with_title_heading {
        body.push_str(&format!("<h2>{}</h2>\n", escape_xml(&ch.title)));
    }
    for it in &ch.items {
        match &it.item {
            Item::Text(b) => match b.level {
                Some(lv) => body.push_str(&format!("<h{lv}>{}</h{lv}>\n", escape_xml(&b.text))),
                None => body.push_str(&format!("<p>{}</p>\n", escape_xml(&b.text))),
            },
            Item::Image { href, page } => {
                body.push_str(&format!("<div class=\"page-image\"><img src=\"{}\" alt=\"Page {page}\"/></div>\n", escape_xml(href)));
            }
        }
    }
    format!(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE html>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" xml:lang=\"{lang}\" lang=\"{lang}\">\n<head>\n<meta charset=\"utf-8\"/>\n<title>{title}</title>\n<link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/>\n</head>\n<body>\n{body}</body>\n</html>\n",
        lang = escape_xml(lang),
        title = escape_xml(&ch.title),
        body = body
    )
}

fn build_epub(
    source_name: &str,
    source_bytes: &[u8],
    title: &str,
    author: &str,
    lang: &str,
    chapters: &[Chapter],
    images: &[ImageAsset],
) -> Result<Vec<u8>, String> {
    let mut entries: Vec<ZipEntry> = Vec::new();
    let mut add = |name: String, data: Vec<u8>| entries.push(ZipEntry { name, data, stored: false });

    let container = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n  <rootfiles>\n    <rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/>\n  </rootfiles>\n</container>\n";
    add("META-INF/container.xml".into(), container.as_bytes().to_vec());

    // manifest + spine
    let mut manifest = String::new();
    let mut spine = String::new();
    manifest.push_str("    <item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/>\n");
    manifest.push_str("    <item id=\"css\" href=\"style.css\" media-type=\"text/css\"/>\n");
    for (i, img) in images.iter().enumerate() {
        manifest.push_str(&format!("    <item id=\"img{}\" href=\"{}\" media-type=\"{}\"/>\n", i + 1, escape_xml(&img.href), img.mime));
        add(format!("OEBPS/{}", img.href), img.data.clone());
    }
    for (i, ch) in chapters.iter().enumerate() {
        let n = i + 1;
        let file = format!("ch{n:03}.xhtml");
        manifest.push_str(&format!("    <item id=\"ch{n}\" href=\"{file}\" media-type=\"application/xhtml+xml\"/>\n"));
        spine.push_str(&format!("    <itemref idref=\"ch{n}\"/>\n"));
        add(format!("OEBPS/{file}"), chapter_xhtml(lang, ch).into_bytes());
    }

    // nav document
    let mut ol = String::new();
    for (i, ch) in chapters.iter().enumerate() {
        ol.push_str(&format!("  <li><a href=\"ch{:03}.xhtml\">{}</a></li>\n", i + 1, escape_xml(&ch.title)));
    }
    let nav = format!(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE html>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" xml:lang=\"{lang}\" lang=\"{lang}\">\n<head>\n<meta charset=\"utf-8\"/>\n<title>Contents</title>\n<link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/>\n</head>\n<body>\n<nav epub:type=\"toc\" id=\"toc\">\n<h1>Contents</h1>\n<ol>\n{ol}</ol>\n</nav>\n</body>\n</html>\n",
        lang = escape_xml(lang),
        ol = ol
    );
    add("OEBPS/nav.xhtml".into(), nav.into_bytes());
    add("OEBPS/style.css".into(), CSS.as_bytes().to_vec());

    // package document
    let mut metadata = format!(
        "    <dc:identifier id=\"pub-id\">{}</dc:identifier>\n    <dc:title>{}</dc:title>\n",
        uuid_urn(source_bytes),
        escape_xml(title)
    );
    if !author.is_empty() {
        metadata.push_str(&format!("    <dc:creator>{}</dc:creator>\n", escape_xml(author)));
    }
    metadata.push_str(&format!(
        "    <dc:language>{}</dc:language>\n    <dc:source>{}</dc:source>\n    <dc:description>{}</dc:description>\n    <meta property=\"dcterms:modified\">{}</meta>\n",
        escape_xml(lang),
        escape_xml(source_name),
        escape_xml(IMPORT_NOTE),
        utc_now_iso()
    ));
    let opf = format!(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"pub-id\" xml:lang=\"{lang}\">\n  <metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">\n{metadata}  </metadata>\n  <manifest>\n{manifest}  </manifest>\n  <spine>\n{spine}  </spine>\n</package>\n",
        lang = escape_xml(lang),
        metadata = metadata,
        manifest = manifest,
        spine = spine
    );
    add("OEBPS/content.opf".into(), opf.into_bytes());

    // mimetype must be the first entry and stored
    entries.insert(0, ZipEntry { name: "mimetype".into(), data: b"application/epub+zip".to_vec(), stored: true });
    write_zip(&entries)
}

// ---- PDF metadata ----------------------------------------------------------

fn deref<'a>(doc: &'a Document, obj: &'a Object) -> Option<&'a Object> {
    match obj {
        Object::Reference(id) => doc.get_object(*id).ok(),
        other => Some(other),
    }
}

fn dict_text(dict: &Dictionary, key: &[u8]) -> String {
    dict.get(key).ok().and_then(|o| decode_text_string(o).ok()).map(|s| collapse_ws(&s)).unwrap_or_default()
}

/// (title, author) from the Info dictionary, cleaned up; either may be empty.
fn pdf_info(doc: &Document) -> (String, String) {
    let Some(info) = doc.trailer.get(b"Info").ok().and_then(|o| deref(doc, o)).and_then(|o| o.as_dict().ok()) else {
        return (String::new(), String::new());
    };
    let clean = |s: String| -> String {
        let s = s.trim_matches(|c: char| c == '\0' || c == '\u{feff}').to_string();
        // some producers write the file name or "untitled" as the title
        let lower = s.to_ascii_lowercase();
        if lower.is_empty() || lower == "untitled" || lower.ends_with(".pdf") || lower.ends_with(".doc") || lower.ends_with(".docx") || lower.ends_with(".indd") || lower.ends_with(".tex") {
            String::new()
        } else {
            s
        }
    };
    let mut title = clean(dict_text(info, b"Title"));
    let mut author = dict_text(info, b"Author");
    // Producer tools sometimes stuff "Author; Title" in one field — leave that alone.
    if author.chars().count() > 120 {
        author = String::new();
    }
    if title.chars().count() > 200 {
        title = String::new();
    }
    (title, author)
}

fn pdf_language(doc: &Document) -> Option<String> {
    let lang = doc.catalog().ok().and_then(|c| c.get(b"Lang").ok()).and_then(|o| decode_text_string(o).ok())?;
    let l = collapse_ws(&lang);
    if !l.is_empty() && l.len() <= 20 && l.chars().all(|c| c.is_ascii_alphanumeric() || c == '-') {
        Some(l)
    } else {
        None
    }
}

// ---- entry point -----------------------------------------------------------

/// Import `input` (a PDF) into a new reflowable EPUB at `output`.
pub fn import_pdf(input: &Path, output: &Path, opts: &PdfImportOptions) -> Result<PdfImportSummary, String> {
    if !input.is_file() {
        return Err(format!("File not found: {}", input.display()));
    }
    if same_file(input, output) {
        return Err("output path must differ from the input PDF".into());
    }
    let bytes = std::fs::read(input).map_err(|e| format!("Cannot read {}: {e}", input.display()))?;
    let head = &bytes[..bytes.len().min(1024)];
    if !head.windows(5).any(|w| w == b"%PDF-") {
        return Err(format!("Not a PDF file: {} (no %PDF- header).", input.display()));
    }

    // pdf-extract (through lopdf) can panic on damaged files; never let that take the host down.
    let extracted = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| -> Result<(Document, Vec<Vec<Glyph>>), String> {
        let mut doc = Document::load_mem(&bytes).map_err(|e| format!("Cannot read the PDF: {e}"))?;
        if doc.is_encrypted() {
            doc.decrypt("").map_err(|_| ENCRYPTED_MSG.to_string())?;
        }
        let mut dev = GlyphCollector::default();
        output_doc(&doc, &mut dev).map_err(|e| format!("Cannot read the text of the PDF: {e}"))?;
        Ok((doc, dev.pages))
    }));
    let (doc, glyph_pages) = match extracted {
        Ok(Ok(v)) => v,
        Ok(Err(e)) => return Err(e),
        Err(_) => return Err("This PDF is damaged or uses features the importer cannot read.".into()),
    };
    if glyph_pages.is_empty() {
        return Err("The PDF has no pages.".into());
    }

    // metadata
    let (info_title, info_author) = pdf_info(&doc);
    let file_stem = input.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "book".into());
    let title = opts.title.as_ref().map(|s| collapse_ws(s)).filter(|s| !s.is_empty()).unwrap_or_else(|| if info_title.is_empty() { file_stem } else { info_title });
    let author = match &opts.author {
        Some(a) => collapse_ws(a),
        None => info_author,
    };
    let lang = opts.language.as_ref().map(|s| collapse_ws(s)).filter(|s| !s.is_empty()).or_else(|| pdf_language(&doc)).unwrap_or_else(|| "en".into());

    // text layout
    let mut page_lines: Vec<Vec<Line>> = glyph_pages.iter().map(|g| build_lines(g)).collect();
    strip_running_lines(&mut page_lines);
    let body = body_size(&glyph_pages);
    let page_ids: Vec<(u32, u16)> = doc.get_pages().into_values().collect();

    let mut items: Vec<PagedItem> = Vec::new();
    let mut images: Vec<ImageAsset> = Vec::new();
    let (mut text_pages, mut image_pages, mut empty_pages) = (0usize, 0usize, 0usize);
    let mut cid_placeholders = 0usize;

    for (i, lines) in page_lines.iter().enumerate() {
        let page_no = i + 1;
        let blocks = page_blocks(lines, body);
        if blocks.is_empty() {
            match page_ids.get(i).and_then(|id| page_image(&doc, *id, page_no)) {
                Some(img) => {
                    image_pages += 1;
                    items.push(PagedItem { page: page_no, item: Item::Image { href: img.href.clone(), page: page_no } });
                    images.push(img);
                }
                None => empty_pages += 1,
            }
            continue;
        }
        text_pages += 1;
        let mut skip_first = false;

        // A paragraph that runs from one page onto the next: the last paragraph of the previous
        // page ended at the right margin without closing punctuation (or with a broken word),
        // and this page continues at the left margin without a heading or indentation.
        if let Some(PagedItem { item: Item::Text(prev), .. }) = items.last_mut() {
            let first = &blocks[0];
            if prev.level.is_none() && first.level.is_none() {
                let hyphen_end = prev.text.ends_with('-') || prev.text.ends_with('\u{2010}') || prev.text.ends_with('\u{00ad}');
                let sentence_end = prev.text.chars().last().map(|c| ".!?:;\"”’)]»…".contains(c)).unwrap_or(true);
                let full_line = prev.x1 > prev.right - 1.2 * prev.size;
                let continues_at_margin = first.x0 - first.left < 0.6 * body;
                if (hyphen_end || (full_line && !sentence_end)) && continues_at_margin {
                    append_line(&mut prev.text, &first.text);
                    prev.x1 = first.x1;
                    skip_first = true;
                }
            }
        }

        for b in blocks.into_iter().skip(if skip_first { 1 } else { 0 }) {
            cid_placeholders += b.text.matches("(cid:").count();
            items.push(PagedItem { page: page_no, item: Item::Text(b) });
        }
    }

    if items.is_empty() {
        return Err("This PDF has no text layer and no page images that could be extracted (scanned PDFs need embedded JPEG or RGB/Gray page images).".into());
    }

    let chapters = split_into_chapters(items, glyph_pages.len(), &title);
    if chapters.is_empty() {
        return Err("Nothing to import: the PDF produced no text or images.".into());
    }

    let mut paragraphs = 0usize;
    let mut headings = 0usize;
    let mut words = 0usize;
    for ch in &chapters {
        for it in &ch.items {
            if let Item::Text(b) = &it.item {
                if b.level.is_some() {
                    headings += 1;
                } else {
                    paragraphs += 1;
                }
                words += count_words(&b.text);
            }
        }
    }

    let mut warnings: Vec<String> = Vec::new();
    if text_pages == 0 && image_pages > 0 {
        warnings.push(format!("No text layer: the book was imported as {} page image(s); it can be read and printed but not reflowed, searched or spell-checked.", image_pages));
    } else if image_pages > 0 {
        warnings.push(format!("{} of {} pages had no text layer and were imported as page images.", image_pages, glyph_pages.len()));
    }
    if empty_pages > 0 {
        warnings.push(format!("{} page(s) had neither text nor an extractable image and were left out.", empty_pages));
    }
    if cid_placeholders > 0 {
        warnings.push(format!("{cid_placeholders} glyph(s) had no Unicode mapping and appear as (cid:…) placeholders — the PDF uses fonts without a character map.", ));
    }

    let source_name = input.file_name().map(|s| s.to_string_lossy().to_string()).unwrap_or_default();
    let epub_bytes = build_epub(&source_name, &bytes, &title, &author, &lang, &chapters, &images)?;

    if let Some(parent) = output.parent().filter(|p| !p.as_os_str().is_empty()) {
        if !parent.is_dir() {
            std::fs::create_dir_all(parent).map_err(|e| format!("Cannot create {}: {e}", parent.display()))?;
        }
    }
    std::fs::write(output, &epub_bytes).map_err(|e| format!("Cannot write {}: {e}", output.display()))?;

    Ok(PdfImportSummary {
        output: output.to_string_lossy().to_string(),
        title,
        author,
        language: lang,
        pages: glyph_pages.len(),
        text_pages,
        image_pages,
        empty_pages,
        chapters: chapters.len(),
        paragraphs,
        headings,
        images: images.len(),
        words,
        bytes: epub_bytes.len(),
        warnings,
    })
}

/// Human-readable summary for the CLI.
pub fn format_summary(s: &PdfImportSummary) -> String {
    let mut out = String::new();
    out.push_str(&format!("Imported \"{}\"{} from {} page(s)\n", s.title, if s.author.is_empty() { String::new() } else { format!(" by {}", s.author) }, s.pages));
    out.push_str(&format!(
        "  text      {} page(s) with text, {} page image(s), {} empty → {} chapter(s), {} heading(s), {} paragraph(s), {} word(s)\n",
        s.text_pages, s.image_pages, s.empty_pages, s.chapters, s.headings, s.paragraphs, s.words
    ));
    out.push_str(&format!("  written   {} ({})\n", s.output, crate::inspect::fmt_bytes(s.bytes as u64)));
    for w in &s.warnings {
        out.push_str(&format!("  note      {w}\n"));
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn page_number_detection() {
        for yes in ["12", " 12 ", "- 12 -", "12 / 240", "12 of 240", "Page 12", "p. 7", "xii", "xiv", "| 3 |", "· 9 ·"] {
            assert!(looks_like_page_number(yes), "{yes:?} should be a page number");
        }
        for no in ["", "Chapter 12", "In 1984", "mix", "mid", "mill", "mild", "12 apples", "civil", "The 7 habits", "xvx", "vivid", "lid"] {
            assert!(!looks_like_page_number(no), "{no:?} should not be a page number");
        }
        assert_eq!(furniture_key("The Book · 12 / 240"), "The Book · # / #");
        assert_eq!(furniture_key("  The   Book "), "The Book");
    }

    #[test]
    fn line_joining_rules() {
        assert!(matches!(decide_join("exam-", "ple"), Join::Soft));
        assert!(matches!(decide_join("exam\u{00ad}", "ple"), Join::Soft));
        assert!(matches!(decide_join("well-", "Known"), Join::Space));
        assert!(matches!(decide_join("word", "next"), Join::Space));
        let mut s = String::from("extra-");
        append_line(&mut s, "ordinary");
        assert_eq!(s, "extraordinary");
        append_line(&mut s, "things");
        assert_eq!(s, "extraordinary things");
    }

    #[test]
    fn identifier_and_time_are_well_formed() {
        let a = uuid_urn(b"same bytes");
        assert_eq!(a, uuid_urn(b"same bytes"));
        assert_ne!(a, uuid_urn(b"other bytes"));
        assert!(a.starts_with("urn:uuid:") && a.len() == 45, "{a}");
        // RFC 4122 layout: xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx (y is 8, 9, a or b)
        let u = a.strip_prefix("urn:uuid:").unwrap();
        assert_eq!((u.len(), &u[8..9], &u[13..14], &u[18..19], &u[23..24]), (36, "-", "-", "-", "-"), "{a}");
        assert_eq!(&u[14..15], "4", "version nibble: {a}");
        assert!(u[19..20].chars().all(|c| "89ab".contains(c)), "variant nibble: {a}");
        let t = utc_now_iso();
        assert!(t.len() == 20 && t.ends_with('Z') && t.as_bytes()[4] == b'-' && t.as_bytes()[10] == b'T', "{t}");
    }

    fn glyphs(chars: &[(f64, &str, f64)]) -> Vec<Glyph> {
        // (x, text, size) with a nominal advance of 0.5 × the character width per byte
        let mut x = 0.0;
        let mut out = Vec::new();
        for (at, text, size) in chars {
            let _ = x;
            out.push(Glyph { x: *at, y: 100.0, size: *size, w: text.chars().count() as f64 * 0.5 * size, ch: text.to_string() });
            x = at + size;
        }
        out
    }

    #[test]
    fn lines_gain_spaces_from_gaps_and_skip_fake_bold() {
        // "The" then a wide gap then "end" -> a space is inserted from the gap alone
        let g = glyphs(&[(10.0, "The", 10.0), (35.0, "end", 10.0)]);
        let lines = build_lines(&g);
        assert_eq!(lines.len(), 1);
        assert_eq!(lines[0].text, "The end");
        assert_eq!((lines[0].x0, lines[0].x1), (10.0, 50.0));

        // an explicit space glyph followed closely by a word must not double the space
        let g = glyphs(&[(10.0, "a", 10.0), (15.0, " ", 10.0), (20.0, "b", 10.0)]);
        assert_eq!(build_lines(&g)[0].text, "a b");

        // fake bold: the same glyph painted twice at nearly the same place counts once
        let mk = |x: f64, w: f64, ch: &str| Glyph { x, y: 100.0, size: 12.0, w, ch: ch.into() };
        let g = vec![mk(10.0, 8.0, "B"), mk(10.15, 8.0, "B"), mk(18.1, 6.7, "o"), mk(24.9, 2.8, "l"), mk(27.9, 6.7, "d")];
        let lines = build_lines(&g);
        assert_eq!(lines[0].text, "Bold");

        // combining marks (zero width) stay attached to the letter before them
        let g = vec![mk(10.0, 8.0, "e"), mk(13.6, 0.1, "\u{0301}"), mk(18.1, 6.7, "x")];
        assert_eq!(build_lines(&g)[0].text, "e\u{0301}x");

        // two baselines far apart are two lines, ordered top to bottom
        let g = vec![
            Glyph { x: 10.0, y: 140.0, size: 10.0, w: 15.0, ch: "second".into() },
            Glyph { x: 10.0, y: 100.0, size: 10.0, w: 15.0, ch: "first".into() },
        ];
        let lines = build_lines(&g);
        assert_eq!(lines.iter().map(|l| l.text.as_str()).collect::<Vec<_>>(), vec!["first", "second"]);
    }

    #[test]
    fn heading_levels_follow_size_ratio() {
        assert_eq!(heading_level(11.0, 11.0), None);
        assert_eq!(heading_level(11.6, 11.0), None);
        assert_eq!(heading_level(12.2, 11.0), Some(3));
        assert_eq!(heading_level(15.0, 11.0), Some(2));
        assert_eq!(heading_level(22.0, 11.0), Some(1));
    }
}
