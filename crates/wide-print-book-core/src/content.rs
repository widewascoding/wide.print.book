//! Book content for the desktop viewer / built-in printer.
//!
//! Produces one simplified HTML fragment per spine document that Qt's rich-text engine
//! can lay out: scripts and styles are dropped, inline SVG artwork becomes a placeholder,
//! and `<img>` references to images that exist in the archive are emitted as
//! `wpb-img:///img/<n>` with the image bytes attached (base64) in `assets`.

use std::collections::HashMap;
use std::sync::OnceLock;

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::epub::Epub;
use crate::text::{count_words, escape_xml, html_to_text, parse_attrs};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PreviewChapter {
    pub path: String,
    pub title: String,
    pub html: String,
    pub words: usize,
}

/// An image referenced by the preview HTML. `data` is base64 of the original file bytes.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct BookAsset {
    pub path: String,
    pub mime: String,
    pub data: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct BookContent {
    pub title: String,
    pub author: String,
    pub chapters: Vec<PreviewChapter>,
    #[serde(default)]
    pub assets: Vec<BookAsset>,
}

fn base64(data: &[u8]) -> String {
    const TABLE: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(data.len().div_ceil(3) * 4);
    for chunk in data.chunks(3) {
        let b0 = chunk[0] as u32;
        let b1 = *chunk.get(1).unwrap_or(&0) as u32;
        let b2 = *chunk.get(2).unwrap_or(&0) as u32;
        let n = (b0 << 16) | (b1 << 8) | b2;
        out.push(TABLE[((n >> 18) & 63) as usize] as char);
        out.push(TABLE[((n >> 12) & 63) as usize] as char);
        out.push(if chunk.len() > 1 { TABLE[((n >> 6) & 63) as usize] as char } else { '=' });
        out.push(if chunk.len() > 2 { TABLE[(n & 63) as usize] as char } else { '=' });
    }
    out
}

fn mime_for(path: &str) -> Option<&'static str> {
    let lower = path.to_ascii_lowercase();
    if lower.ends_with(".png") {
        Some("image/png")
    } else if lower.ends_with(".jpg") || lower.ends_with(".jpeg") {
        Some("image/jpeg")
    } else if lower.ends_with(".gif") {
        Some("image/gif")
    } else if lower.ends_with(".webp") {
        Some("image/webp")
    } else if lower.ends_with(".bmp") {
        Some("image/bmp")
    } else if lower.ends_with(".svg") {
        Some("image/svg+xml")
    } else {
        None
    }
}

fn placeholder(alt: &str) -> String {
    let alt = alt.trim();
    if alt.is_empty() {
        "<p align=\"center\"><span style=\"color:#8f8f8f\">[ image ]</span></p>".to_string()
    } else {
        format!(
            "<p align=\"center\"><span style=\"color:#8f8f8f\">[ image: {} ]</span></p>",
            escape_xml(alt)
        )
    }
}

#[derive(Default)]
struct Assets {
    list: Vec<BookAsset>,
    index: HashMap<String, usize>,
}

impl Assets {
    /// Registers the archive entry `path` once and returns its `wpb-img:///img/<n>` index.
    fn add(&mut self, path: &str, raw: &[u8]) -> Option<usize> {
        if let Some(i) = self.index.get(path) {
            return Some(*i);
        }
        let mime = mime_for(path)?;
        let i = self.list.len();
        self.list.push(BookAsset { path: path.to_string(), mime: mime.to_string(), data: base64(raw) });
        self.index.insert(path.to_string(), i);
        Some(i)
    }
}

/// Turns an `<img ...>` tag (or an SVG `<image ...>` tag, which uses `xlink:href` / `href`)
/// into real-image markup when the file exists in the archive (returns None so the caller can
/// fall back to a placeholder).
fn image_tag(epub: &Epub, doc_path: &str, tag: &str, assets: &mut Assets) -> Option<String> {
    let attrs = parse_attrs(tag);
    let src = attrs.get("src").or_else(|| attrs.get("xlink:href")).or_else(|| attrs.get("href"))?.trim();
    if src.is_empty() || src.starts_with("data:") || src.starts_with("http:") || src.starts_with("https:") || src.starts_with("//") {
        return None;
    }
    let resolved = epub.resolve_from_doc(doc_path, src);
    let raw = epub.buffer(&resolved)?;
    let idx = assets.add(&resolved, raw)?;
    let alt = attrs.get("alt").map(|s| s.as_str()).unwrap_or("");
    let alt_attr = if alt.trim().is_empty() { String::new() } else { format!(" alt=\"{}\"", escape_xml(alt.trim())) };
    Some(format!("<p align=\"center\"><img src=\"wpb-img:///img/{idx}\"{alt_attr}/></p>"))
}

fn first_heading(xhtml: &str) -> Option<String> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"(?is)<h[1-3]\b[^>]*>(.*?)</h[1-3]\s*>").unwrap());
    for c in re.captures_iter(xhtml) {
        let text = html_to_text(c.get(1).map(|m| m.as_str()).unwrap_or(""));
        if !text.is_empty() {
            return Some(text);
        }
    }
    None
}

fn simplify_body(epub: &Epub, doc_path: &str, xhtml: &str, assets: &mut Assets) -> String {
    static XML_DECL: OnceLock<Regex> = OnceLock::new();
    static PROCESSING: OnceLock<Regex> = OnceLock::new();
    static COMMENT: OnceLock<Regex> = OnceLock::new();
    static SCRIPT_STYLE: OnceLock<Regex> = OnceLock::new();
    static BODY: OnceLock<Regex> = OnceLock::new();
    static SVG: OnceLock<Regex> = OnceLock::new();
    static SVG_TAGS: OnceLock<Regex> = OnceLock::new();
    static IMG: OnceLock<Regex> = OnceLock::new();
    static DEFS: OnceLock<Regex> = OnceLock::new();
    static IMAGE_TAG: OnceLock<Regex> = OnceLock::new();
    static BR: OnceLock<Regex> = OnceLock::new();

    let s = XML_DECL.get_or_init(|| Regex::new(r"(?is)<\?xml[^>]*\?>").unwrap()).replace_all(xhtml, "");
    let s = PROCESSING.get_or_init(|| Regex::new(r"(?s)<\?.*?\?>").unwrap()).replace_all(&s, "");
    let s = COMMENT.get_or_init(|| Regex::new(r"(?s)<!--.*?-->").unwrap()).replace_all(&s, "");
    let s = SCRIPT_STYLE
        .get_or_init(|| Regex::new(r"(?is)<script\b[^>]*>.*?</script\s*>|<style\b[^>]*>.*?</style\s*>").unwrap())
        .replace_all(&s, "");
    let body = BODY
        .get_or_init(|| Regex::new(r"(?is)<body\b[^>]*>(.*?)</body\s*>").unwrap())
        .captures(&s)
        .and_then(|c| c.get(1))
        .map(|m| m.as_str().to_string())
        .unwrap_or_else(|| s.into_owned());

    let img = IMG.get_or_init(|| Regex::new(r"(?is)<img\b[^>]*>").unwrap());
    let body = img
        .replace_all(&body, |caps: &regex::Captures| -> String {
            let tag = caps.get(0).map(|m| m.as_str()).unwrap_or("");
            if let Some(real) = image_tag(epub, doc_path, tag, assets) {
                return real;
            }
            let alt = parse_attrs(tag).get("alt").cloned().unwrap_or_default();
            placeholder(&alt)
        })
        .into_owned();
    // SVG <defs> only holds definitions (templates, gradients): it is never drawn in place, so
    // an <image> inside it must not turn into a visible picture.
    let defs = DEFS.get_or_init(|| Regex::new(r"(?is)<defs\b[^>]*/>|<defs\b[^>]*>.*?</defs\s*>").unwrap());
    let body = defs.replace_all(&body, "").into_owned();
    // `<image>` inside inline SVG (typical cover pages and comics): show the real picture when
    // the referenced file exists in the archive, otherwise a placeholder. This runs before the
    // SVG wrapper is replaced, so a wrapper around a real picture can keep the picture.
    let image_tag_re = IMAGE_TAG.get_or_init(|| Regex::new(r"(?is)<image\b[^>]*/?>").unwrap());
    let body = image_tag_re
        .replace_all(&body, |caps: &regex::Captures| -> String {
            let tag = caps.get(0).map(|m| m.as_str()).unwrap_or("");
            image_tag(epub, doc_path, tag, assets).unwrap_or_else(|| placeholder(""))
        })
        .into_owned();
    // Remaining inline SVG artwork (drawn with paths, not a linked picture) becomes a placeholder;
    // an SVG that only wrapped a real picture loses just its wrapper tags.
    // The self-closing form comes first: in the other order "<svg .../>" matches the opening tag
    // and the regex then swallows everything up to the next "</svg>".
    let svg = SVG.get_or_init(|| Regex::new(r"(?is)<svg\b[^>]*/>|<svg\b[^>]*>.*?</svg\s*>").unwrap());
    let svg_tags = SVG_TAGS.get_or_init(|| Regex::new(r"(?is)</?svg\b[^>]*>").unwrap());
    let body = svg
        .replace_all(&body, |caps: &regex::Captures| -> String {
            let whole = caps.get(0).map(|m| m.as_str()).unwrap_or("");
            if whole.trim_end().ends_with("/>") {
                return String::new(); // an empty self-closing <svg/> draws nothing
            }
            if whole.contains("<img ") {
                return svg_tags.replace_all(whole, "").into_owned();
            }
            "<p align=\"center\"><span style=\"color:#8f8f8f\">[ illustration ]</span></p>".to_string()
        })
        .into_owned();
    let br = BR.get_or_init(|| Regex::new(r"(?is)<br\s*>").unwrap());
    br.replace_all(&body, "<br/>").into_owned()
}

/// Extract the reading content of the book: title, author, one HTML fragment per spine
/// document that shows something (in spine order) and the image assets those fragments
/// reference. A document counts as showing something when it has readable text in any script,
/// or pictures / illustrations — so picture-only books (comics, photo books, a lone cover page)
/// and books whose text is not Latin still get a preview and can be printed.
pub fn preview_content(epub: &Epub) -> BookContent {
    let meta = epub.meta();
    let mut chapters: Vec<PreviewChapter> = Vec::new();
    let mut assets = Assets::default();
    let mut index = 0usize;
    for d in epub.spine_docs() {
        let Some(path) = d.path else { continue };
        let lower = path.to_ascii_lowercase();
        if !(lower.ends_with(".xhtml") || lower.ends_with(".html") || lower.ends_with(".htm") || lower.ends_with(".xml")) || !epub.has(&path) {
            continue;
        }
        let xhtml = epub.text(&path).unwrap_or_default();
        let text = html_to_text(&xhtml);
        let words = count_words(&text); // Latin words only; `text` decides whether anything is readable
        let html = simplify_body(epub, &path, &xhtml, &mut assets);
        // Look for media in the simplified result, not the raw file: an "<img>" or "<svg>" inside
        // a comment or script is not on the page and must not keep an otherwise empty chapter.
        let has_media = html.contains("<img ") || html.contains("[ image") || html.contains("[ illustration ]");
        if html.trim().is_empty() || (text.trim().is_empty() && !has_media) {
            continue;
        }
        index += 1;
        let title = first_heading(&xhtml).unwrap_or_else(|| format!("Section {index}"));
        chapters.push(PreviewChapter { path, title, html: html.trim().to_string(), words });
    }
    BookContent { title: meta.title, author: meta.creator, chapters, assets: assets.list }
}

/// True when `selector` is a plain tag name (e.g. `h1`) that occurs in `html`, or when it is a
/// more complex selector (which the preview cannot evaluate reliably and therefore assumes true).
pub fn selector_may_match(selector: &str, html: &str) -> bool {
    let sel = selector.trim();
    if sel.is_empty() {
        return false;
    }
    let plain = !sel.is_empty() && sel.chars().enumerate().all(|(i, c)| if i == 0 { c.is_ascii_alphabetic() } else { c.is_ascii_alphanumeric() });
    if !plain {
        return true;
    }
    static CACHE: OnceLock<std::sync::Mutex<HashMap<String, Regex>>> = OnceLock::new();
    let map = CACHE.get_or_init(|| std::sync::Mutex::new(HashMap::new()));
    let mut guard = map.lock().unwrap();
    let re = guard.entry(sel.to_ascii_lowercase()).or_insert_with(|| Regex::new(&format!(r"(?i)<{}\b", regex::escape(sel))).unwrap());
    re.is_match(html)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn base64_matches_rfc4648_vectors() {
        assert_eq!(base64(b""), "");
        assert_eq!(base64(b"f"), "Zg==");
        assert_eq!(base64(b"fo"), "Zm8=");
        assert_eq!(base64(b"foo"), "Zm9v");
        assert_eq!(base64(b"foobar"), "Zm9vYmFy");
    }

    #[test]
    fn selector_matching_is_conservative() {
        assert!(selector_may_match("h1", "<p>x</p><h1>Title</h1>"));
        assert!(!selector_may_match("h2", "<h1>Title</h1>"));
        assert!(!selector_may_match("", "<h1>Title</h1>"));
        assert!(selector_may_match("section.chapter h1", "<p>x</p>"));
    }

    #[test]
    fn image_attrs_are_read_from_tags() {
        let tag = r#"<img src="a.png" alt='A lamp'/>"#;
        let attrs = parse_attrs(tag);
        assert_eq!(attrs.get("alt").map(|s| s.as_str()), Some("A lamp"));
        assert_eq!(mime_for("OEBPS/images/pic.JPEG"), Some("image/jpeg"));
        assert_eq!(mime_for("cover.svg"), Some("image/svg+xml"));
        assert_eq!(mime_for("notes.txt"), None);
    }
}
