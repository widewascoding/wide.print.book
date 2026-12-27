//! print HTML: unroll the spine into one file with A5 `@page` rules and copied assets,
//! then (optionally) render it to PDF with an installed Chromium-based browser.

use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::OnceLock;

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::epub::Epub;
use crate::text::escape_xml;
use crate::paged::{build_page_css, resolve, LayoutOptions, Spec};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PrintBuild {
    pub html_path: String,
    pub assets_dir: String,
    pub assets: Vec<String>,
    pub stylesheets: Vec<String>,
    pub sections: usize,
    pub warnings: Vec<String>,
    pub slug: String,
    pub spec: Spec,
}

fn skip_url(url: &str) -> bool {
    let u = url.trim().to_ascii_lowercase();
    u.starts_with('#') || u.starts_with("data:") || u.starts_with("http:") || u.starts_with("https:") || u.starts_with("mailto:") || u.starts_with("tel:") || u.starts_with("javascript:") || u.starts_with("//")
}

pub fn slugify(name: &str) -> String {
    let mut out = String::new();
    for c in name.chars() {
        if c.is_ascii_alphanumeric() || c == '_' || c == '-' || c == '.' {
            out.push(c);
        } else {
            out.push('_');
        }
    }
    out.trim_matches('_').to_string()
}

fn encode_path_segment(s: &str) -> String {
    let mut out = String::new();
    for b in s.as_bytes() {
        match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => out.push(*b as char),
            _ => out.push_str(&format!("%{b:02X}")),
        }
    }
    out
}

/// Build `<out_dir>/<slug>-print.html` plus `<out_dir>/<slug>-assets/`.
pub fn build_print_html(epub: &Epub, out_dir: &Path, opts: &LayoutOptions, slug_override: Option<&str>) -> Result<PrintBuild, String> {
    let spec = resolve(opts)?;
    let base_name = std::path::Path::new(&epub.source_path)
        .file_stem()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or_default();
    let slug = slugify(slug_override.unwrap_or(&base_name));
    let slug = if slug.is_empty() { "book".to_string() } else { slug };
    let assets_name = format!("{slug}-assets");
    let assets_dir = out_dir.join(&assets_name);
    let html_path = out_dir.join(format!("{slug}-print.html"));

    std::fs::create_dir_all(out_dir).map_err(|e| format!("Cannot create {}: {e}", out_dir.display()))?;
    if assets_dir.exists() {
        std::fs::remove_dir_all(&assets_dir).map_err(|e| format!("Cannot clear {}: {e}", assets_dir.display()))?;
    }
    std::fs::create_dir_all(&assets_dir).map_err(|e| format!("Cannot create {}: {e}", assets_dir.display()))?;

    let mut assets: Vec<String> = Vec::new(); // relative URLs
    let mut stylesheets: Vec<String> = Vec::new();
    let mut sections: Vec<String> = Vec::new();
    let mut warnings: Vec<String> = Vec::new();

    let mut copy_asset = |epub_path: &str| -> Option<String> {
        let url = format!("{assets_name}/{}", epub_path.split('/').map(encode_path_segment).collect::<Vec<_>>().join("/"));
        if assets.contains(&url) {
            return Some(url);
        }
        let buf = epub.buffer(epub_path)?;
        let dest = assets_dir.join(epub_path.replace('/', std::path::MAIN_SEPARATOR_STR));
        if let Some(parent) = dest.parent() {
            let _ = std::fs::create_dir_all(parent);
        }
        if std::fs::write(&dest, buf).is_err() {
            return None;
        }
        assets.push(url.clone());
        Some(url)
    };

    static LINK_RE: OnceLock<Regex> = OnceLock::new();
    static ASSET_RE: OnceLock<Regex> = OnceLock::new();
    static URL_ATTR_RE: OnceLock<Regex> = OnceLock::new();
    static REL_RE: OnceLock<Regex> = OnceLock::new();
    static HREF_RE: OnceLock<Regex> = OnceLock::new();
    let link_re = LINK_RE.get_or_init(|| Regex::new(r"(?i)<link\b[^>]*>").unwrap());
    let asset_re = ASSET_RE.get_or_init(|| Regex::new(r"(?i)<(img|image|source|video|audio|object|embed|input)\b[^>]*>").unwrap());
    let url_attr_re = URL_ATTR_RE.get_or_init(|| Regex::new(r#"(?i)\b(src|xlink:href|href|poster|data)\s*=\s*(?:"([^"]*)"|'([^']*)')"#).unwrap());
    let rel_re = REL_RE.get_or_init(|| Regex::new(r#"(?i)\brel\s*=\s*(?:"([^"]*)"|'([^']*)')"#).unwrap());
    let href_re = HREF_RE.get_or_init(|| Regex::new(r#"(?i)\bhref\s*=\s*(?:"([^"]*)"|'([^']*)')"#).unwrap());

    static XML_DECL: OnceLock<Regex> = OnceLock::new();
    static DOCTYPE: OnceLock<Regex> = OnceLock::new();
    static COMMENT: OnceLock<Regex> = OnceLock::new();
    static SCRIPT_STYLE: OnceLock<Regex> = OnceLock::new();
    static BODY: OnceLock<Regex> = OnceLock::new();
    let xml_decl = XML_DECL.get_or_init(|| Regex::new(r"(?is)<\?xml[^>]*\?>").unwrap());
    let doctype = DOCTYPE.get_or_init(|| Regex::new(r"(?is)<!DOCTYPE[^>]*>").unwrap());
    let comment = COMMENT.get_or_init(|| Regex::new(r"(?s)<!--.*?-->").unwrap());
    let script_style = SCRIPT_STYLE.get_or_init(|| Regex::new(r"(?is)<script\b[^>]*>.*?</script\s*>|<style\b[^>]*>.*?</style\s*>").unwrap());
    let body_re = BODY.get_or_init(|| Regex::new(r"(?is)<body\b[^>]*>(.*?)</body\s*>").unwrap());

    for d in epub.spine_docs() {
        let doc_path = match &d.path {
            Some(p) => p.clone(),
            None => continue,
        };
        let lower = doc_path.to_ascii_lowercase();
        if !(lower.ends_with(".xhtml") || lower.ends_with(".html") || lower.ends_with(".htm") || lower.ends_with(".xml")) || !epub.has(&doc_path) {
            continue;
        }
        let xhtml = epub.text(&doc_path).unwrap_or_default();
        let mut html = xml_decl.replace_all(&xhtml, "").into_owned();
        html = doctype.replace_all(&html, "").into_owned();
        html = comment.replace_all(&html, "").into_owned();
        html = script_style.replace_all(&html, "").into_owned();

        // Gather <link rel="stylesheet"> from the head first: they become @import rules.
        let mut link_warnings: Vec<String> = Vec::new();
        let html_after_links = link_re.replace_all(&html, |caps: &regex::Captures| -> String {
            let tag = caps.get(0).unwrap().as_str();
            let rel = rel_re.captures(tag).and_then(|c| c.get(1).or_else(|| c.get(2))).map(|m| m.as_str()).unwrap_or("");
            if !rel.eq_ignore_ascii_case("stylesheet") {
                return tag.to_string();
            }
            let raw = href_re.captures(tag).and_then(|c| c.get(1).or_else(|| c.get(2))).map(|m| m.as_str().trim().to_string()).unwrap_or_default();
            if raw.is_empty() || skip_url(&raw) {
                return String::new();
            }
            let bare = raw.split(['#', '?']).next().unwrap_or("");
            let target = epub.resolve_from_doc(&doc_path, bare);
            match copy_asset(&target) {
                Some(url) => {
                    if !stylesheets.contains(&url) {
                        stylesheets.push(url);
                    }
                }
                None => link_warnings.push(format!("{doc_path}: stylesheet not found ({raw})")),
            }
            String::new()
        }).into_owned();
        html = html_after_links;
        warnings.extend(link_warnings);

        let html = match body_re.captures(&html).and_then(|c| c.get(1)) {
            Some(m) => m.as_str().to_string(),
            None => html,
        };

        let rewritten = asset_re.replace_all(&html, |caps: &regex::Captures| -> String {
            let tag = caps.get(0).unwrap().as_str();
            let mut touched = false;
            let mut miss: Vec<String> = Vec::new();
            let next = url_attr_re.replace_all(tag, |a: &regex::Captures| -> String {
                let attr = a.get(0).unwrap().as_str();
                let name = a.get(1).unwrap().as_str();
                let raw = a.get(2).or_else(|| a.get(3)).map(|m| m.as_str()).unwrap_or("").trim().to_string();
                if raw.is_empty() || skip_url(&raw) {
                    return attr.to_string();
                }
                let bare = raw.split(['#', '?']).next().unwrap_or("");
                let target = epub.resolve_from_doc(&doc_path, bare);
                match copy_asset(&target) {
                    Some(url) => {
                        touched = true;
                        format!("{name}=\"{}\"", escape_xml(&url))
                    }
                    None => {
                        miss.push(format!("{doc_path}: asset not found ({raw})"));
                        attr.to_string()
                    }
                }
            }).into_owned();
            let _ = &mut miss;
            if touched { next } else { tag.to_string() }
        }).into_owned();
        let trimmed = rewritten.trim();
        if trimmed.is_empty() {
            continue;
        }
        sections.push(format!("<section class=\"et-chapter\" epub:path=\"{}\">\n{}\n</section>", escape_xml(&doc_path), trimmed));
    }

    let chapter_sel = spec.chapters.clone();
    let mut css_parts: Vec<String> = Vec::new();
    for u in &stylesheets {
        css_parts.push(format!("@import url(\"{u}\");"));
    }
    css_parts.push(build_page_css(&spec));
    css_parts.push("/* page breaks are driven by section wrappers in this single-file view */".into());
    css_parts.push(".et-chapter { page-break-before: always; break-before: page; }".into());
    css_parts.push(".et-chapter:first-of-type { page-break-before: auto; break-before: auto; }".into());
    if !chapter_sel.is_empty() {
        css_parts.push(format!(".et-chapter {chapter_sel}:first-child {{ page-break-before: auto !important; break-before: auto !important; }}"));
    }
    let css = css_parts.join("\n");

    let lang_full = if epub.meta().language.is_empty() { "en".to_string() } else { epub.meta().language.clone() };
    let lang: String = lang_full.chars().take(12).filter(|c| c.is_ascii_alphanumeric() || *c == '-').collect();
    let lang = if lang.is_empty() { "en".to_string() } else { lang };
    let title = if epub.meta().title.is_empty() { slug.clone() } else { epub.meta().title.clone() };

    let html_out = format!(
        "<!DOCTYPE html>\n<html lang=\"{}\">\n<head>\n<meta charset=\"utf-8\"/>\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"/>\n<title>{}</title>\n<style>\n{}\n</style>\n</head>\n<body>\n{}\n</body>\n</html>\n",
        escape_xml(&lang),
        escape_xml(&title),
        css,
        sections.join("\n")
    );
    std::fs::write(&html_path, html_out).map_err(|e| format!("Cannot write {}: {e}", html_path.display()))?;

    Ok(PrintBuild {
        html_path: html_path.to_string_lossy().to_string(),
        assets_dir: assets_dir.to_string_lossy().to_string(),
        assets,
        stylesheets,
        sections: sections.len(),
        warnings,
        slug,
        spec,
    })
}

/// Locate an installed Chromium-based browser for headless PDF rendering.
pub fn find_browser() -> Option<PathBuf> {
    let mut candidates: Vec<PathBuf> = Vec::new();
    for var in ["CHROME_PATH", "BROWSER_PATH"] {
        if let Ok(p) = std::env::var(var) {
            if !p.is_empty() {
                candidates.push(PathBuf::from(p));
            }
        }
    }
    let roots: Vec<PathBuf> = ["PROGRAMFILES", "PROGRAMFILES(X86)", "LOCALAPPDATA", "PROGRAMW6432"]
        .iter()
        .filter_map(|v| std::env::var(v).ok())
        .map(PathBuf::from)
        .collect();
    let rels: &[&[&str]] = &[
        &["Google", "Chrome", "Application", "chrome.exe"],
        &["Microsoft", "Edge", "Application", "msedge.exe"],
        &["Chromium", "Application", "chrome.exe"],
        &["BraveSoftware", "Brave-Browser", "Application", "brave.exe"],
    ];
    for root in &roots {
        for rel in rels {
            let mut p = root.clone();
            for part in *rel {
                p.push(part);
            }
            candidates.push(p);
        }
    }
    for p in &candidates {
        if p.is_file() {
            return Some(p.clone());
        }
    }
    for name in ["chrome", "chrome.exe", "msedge", "msedge.exe", "chromium", "chromium-browser", "brave-browser"] {
        if let Ok(out) = Command::new(if cfg!(windows) { "where" } else { "which" }).arg(name).output() {
            if out.status.success() {
                let first = String::from_utf8_lossy(&out.stdout).lines().next().unwrap_or("").trim().to_string();
                if !first.is_empty() {
                    return Some(PathBuf::from(first));
                }
            }
        }
    }
    None
}

/// Turn a local path into a `file:///` URL. Every byte that is not safe in a URL path is
/// percent-encoded, so spaces, `#`, `%`, `?` and non-ASCII characters in the folder name work.
fn file_url(path: &Path) -> String {
    let raw = path.to_string_lossy().replace('\\', "/");
    let mut out = String::from("file:///");
    for &b in raw.trim_start_matches('/').as_bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'.' | b'_' | b'~' | b'/' | b':') {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

/// Render the print HTML to PDF with headless Chrome/Edge. Returns the browser used.
pub fn render_pdf(html_path: &Path, pdf_path: &Path, browser: &Path) -> Result<String, String> {
    if let Some(parent) = pdf_path.parent() {
        std::fs::create_dir_all(parent).map_err(|e| format!("Cannot create {}: {e}", parent.display()))?;
    }
    let _ = std::fs::remove_file(pdf_path);
    let html_url = file_url(html_path);
    let status = Command::new(browser)
        .args([
            "--headless=new",
            "--disable-gpu",
            "--no-first-run",
            "--no-default-browser-check",
            "--disable-extensions",
            "--no-pdf-header-footer",
            "--print-to-pdf-no-header",
            "--run-all-compositor-stages-before-draw",
            "--virtual-time-budget=15000",
        ])
        .arg(format!("--print-to-pdf={}", pdf_path.to_string_lossy()))
        .arg(&html_url)
        .output()
        .map_err(|e| format!("cannot start {}: {e}", browser.display()))?;
    match std::fs::metadata(pdf_path) {
        Ok(m) if m.len() > 0 => Ok(browser.file_name().map(|s| s.to_string_lossy().to_string()).unwrap_or_default()),
        _ => {
            let err = String::from_utf8_lossy(&status.stderr);
            let tail: Vec<&str> = err.lines().rev().take(3).collect();
            Err(format!("browser could not render the PDF ({})", if tail.is_empty() { format!("exit {:?}", status.status.code()) } else { tail.join(" | ") }))
        }
    }
}

/// Build print HTML in `out_dir`, render to `pdf_path` if a browser is available.
pub struct PdfOutcome {
    pub build: PrintBuild,
    pub pdf_path: Option<String>,
    pub browser: Option<String>,
    pub error: Option<String>,
}

pub fn export_pdf(epub: &Epub, out_dir: &Path, pdf_path: &Path, opts: &LayoutOptions, slug_override: Option<&str>) -> Result<PdfOutcome, String> {
    let build = build_print_html(epub, out_dir, opts, slug_override)?;
    let browser = find_browser();
    let mut outcome = PdfOutcome { build, pdf_path: None, browser: None, error: None };
    match browser {
        None => outcome.error = Some("No Chrome/Edge/Chromium found for automatic PDF rendering.".into()),
        Some(b) => {
            let html = PathBuf::from(&outcome.build.html_path);
            match render_pdf(&html, pdf_path, &b) {
                Ok(name) => {
                    outcome.pdf_path = Some(pdf_path.to_string_lossy().to_string());
                    outcome.browser = Some(name);
                }
                Err(e) => outcome.error = Some(e),
            }
        }
    }
    Ok(outcome)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn file_url_encodes_special_characters() {
        assert_eq!(
            file_url(Path::new("C:/Users/A B/Book #1 50%/print.html")),
            "file:///C:/Users/A%20B/Book%20%231%2050%25/print.html"
        );
        assert_eq!(file_url(Path::new("/tmp/a?b.html")), "file:///tmp/a%3Fb.html");
    }
}
