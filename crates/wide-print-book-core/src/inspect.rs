//! inspect + validate: structure report and integrity checks for an EPUB.

use std::collections::HashSet;
use std::sync::OnceLock;

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::epub::{Epub, Meta};
use crate::text::{count_images, count_words, html_to_text};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ChapterInfo {
    pub idref: String,
    pub path: String,
    pub exists: bool,
    pub missing: bool,
    pub words: usize,
    pub images: usize,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct BrokenRef {
    pub from: String,
    pub reference: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Report {
    pub file: String,
    pub size_bytes: u64,
    pub file_size_on_disk: u64,
    pub version: String,
    pub opf_path: String,
    pub meta: Meta,
    pub mimetype_ok: bool,
    pub text_files: usize,
    pub image_files: usize,
    pub css_files: usize,
    pub font_files: usize,
    pub other_files: usize,
    pub file_count: usize,
    pub manifest_count: usize,
    pub spine_count: usize,
    pub chapters: Vec<ChapterInfo>,
    pub total_words: usize,
    pub total_images_in_spine: usize,
    pub total_images: usize,
    pub missing_from_zip: Vec<String>,
    pub unreferenced: Vec<String>,
    pub broken_refs: Vec<BrokenRef>,
    pub toc_entries: usize,
    pub toc_kind: String,
    pub stylesheets: Vec<String>,
    pub warnings: Vec<String>,
}

pub fn fmt_bytes(n: u64) -> String {
    if n >= 1_048_576 {
        format!("{:.1} MB", n as f64 / 1_048_576.0)
    } else if n >= 1024 {
        format!("{} KB", (n + 512) / 1024)
    } else {
        format!("{n} B")
    }
}

pub fn thousands(n: usize) -> String {
    let s = n.to_string();
    let mut out = String::new();
    for (i, c) in s.chars().enumerate() {
        if i > 0 && (s.len() - i) % 3 == 0 {
            out.push(',');
        }
        out.push(c);
    }
    out
}

fn skip_ref(url: &str) -> bool {
    let u = url.trim().to_ascii_lowercase();
    u.starts_with('#') || u.starts_with("data:") || u.starts_with("http:") || u.starts_with("https:") || u.starts_with("mailto:") || u.starts_with("tel:") || u.starts_with("javascript:") || u.starts_with("//")
}

fn broken_refs_in(epub: &Epub, doc_path: &str, xhtml: &str) -> Vec<BrokenRef> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r#"(?i)\b(?:src|href|xlink:href)\s*=\s*(?:"([^"]*)"|'([^']*)')"#).unwrap());
    let mut out = Vec::new();
    for c in re.captures_iter(xhtml) {
        let raw = c.get(1).or_else(|| c.get(2)).map(|m| m.as_str()).unwrap_or("").trim();
        if raw.is_empty() || skip_ref(raw) {
            continue;
        }
        let bare = raw.split(['#', '?']).next().unwrap_or("");
        let target = epub.resolve_from_doc(doc_path, bare);
        if !target.is_empty() && !epub.has(&target) {
            out.push(BrokenRef { from: doc_path.to_string(), reference: raw.to_string() });
        }
    }
    out
}

pub fn analyze(epub: &Epub) -> Report {
    let manifest = epub.manifest();
    let spine = epub.spine();

    let mut text_files = 0;
    let mut image_files = 0;
    let mut css_files = 0;
    let mut font_files = 0;
    let mut other_files = 0;
    let mut total_bytes = 0u64;
    let mut all_names: Vec<String> = Vec::new();
    for e in epub.entries() {
        total_bytes += e.data.len() as u64;
        all_names.push(e.name.clone());
        let ext = e.name.rsplit('.').next().unwrap_or("").to_ascii_lowercase();
        match ext.as_str() {
            "xhtml" | "html" | "htm" | "xml" | "ncx" | "opf" => text_files += 1,
            "jpg" | "jpeg" | "png" | "gif" | "svg" | "webp" | "bmp" | "avif" => image_files += 1,
            "css" => css_files += 1,
            "ttf" | "otf" | "woff" | "woff2" => font_files += 1,
            _ => other_files += 1,
        }
    }
    let file_count = all_names.len();

    let manifest_paths: Vec<String> = manifest.iter().filter_map(|m| m.get("href")).map(|h| epub.resolve_from_opf(h)).collect();
    let missing_from_zip: Vec<String> = manifest_paths.iter().filter(|p| !epub.has(p)).cloned().collect();
    let mut declared: HashSet<String> = manifest_paths.iter().cloned().collect();
    declared.insert(epub.opf_path.clone());
    declared.insert("mimetype".into());
    let unreferenced: Vec<String> = all_names
        .iter()
        .filter(|n| !declared.contains(*n) && !n.starts_with("META-INF/"))
        .cloned()
        .collect();

    let xhtml_items: Vec<&std::collections::BTreeMap<String, String>> = manifest
        .iter()
        .filter(|m| {
            let mt = m.get("media-type").map(|s| s.as_str()).unwrap_or("");
            let href = m.get("href").map(|s| s.as_str()).unwrap_or("");
            mt.eq_ignore_ascii_case("application/xhtml+xml") || mt.eq_ignore_ascii_case("text/html") || href.ends_with(".xhtml") || href.ends_with(".html") || href.ends_with(".htm")
        })
        .collect();
    let mut broken_refs: Vec<BrokenRef> = Vec::new();
    for item in &xhtml_items {
        if let Some(href) = item.get("href") {
            let p = epub.resolve_from_opf(href);
            if let Some(t) = epub.text(&p) {
                broken_refs.extend(broken_refs_in(epub, &p, &t));
            }
        }
    }

    let mut chapters: Vec<ChapterInfo> = Vec::new();
    for s in &spine {
        let idref = s.get("idref").cloned().unwrap_or_default();
        match manifest.iter().find(|m| m.get("id").map(|s| s.as_str()) == Some(idref.as_str())) {
            None => chapters.push(ChapterInfo { idref, path: "(not in manifest)".into(), exists: false, missing: true, words: 0, images: 0 }),
            Some(item) => {
                let p = item.get("href").map(|h| epub.resolve_from_opf(h)).unwrap_or_default();
                match epub.text(&p) {
                    Some(t) => {
                        let text = html_to_text(&t);
                        chapters.push(ChapterInfo { idref, path: p, exists: true, missing: false, words: count_words(&text), images: count_images(&t) });
                    }
                    None => chapters.push(ChapterInfo { idref, path: p, exists: false, missing: false, words: 0, images: 0 }),
                }
            }
        }
    }

    let total_words: usize = chapters.iter().map(|c| c.words).sum();
    let total_images_in_spine: usize = chapters.iter().map(|c| c.images).sum();

    static VER: OnceLock<Regex> = OnceLock::new();
    let version = VER
        .get_or_init(|| Regex::new(r#"(?i)<package\b[^>]*version\s*=\s*["']([^"']+)["']"#).unwrap())
        .captures(&epub.opf)
        .and_then(|c| c.get(1))
        .map(|m| m.as_str().to_string())
        .unwrap_or_else(|| "?".into());

    let nav_item = manifest.iter().find(|m| m.get("properties").map(|p| p.split_whitespace().any(|x| x == "nav")).unwrap_or(false));
    static TOC_ATTR: OnceLock<Regex> = OnceLock::new();
    let spine_toc = TOC_ATTR
        .get_or_init(|| Regex::new(r#"(?i)<spine\b[^>]*toc\s*=\s*["']([^"']+)["']"#).unwrap())
        .captures(&epub.opf)
        .and_then(|c| c.get(1))
        .map(|m| m.as_str().to_string());
    let ncx_item = manifest.iter().find(|m| {
        m.get("media-type").map(|t| t.eq_ignore_ascii_case("application/x-dtbncx+xml")).unwrap_or(false)
            || spine_toc.is_some() && m.get("id") == spine_toc.as_ref()
    });
    let mut toc_entries = 0usize;
    if let Some(nav) = nav_item {
        let nav_text = nav.get("href").and_then(|h| epub.text(&epub.resolve_from_opf(h))).unwrap_or_default();
        static NAV_RE: OnceLock<Regex> = OnceLock::new();
        static A_RE: OnceLock<Regex> = OnceLock::new();
        let nav_re = NAV_RE.get_or_init(|| Regex::new(r#"(?is)<nav\b[^>]*epub:type\s*=\s*["'][^"']*toc[^"']*["'][^>]*>(.*?)</nav\s*>"#).unwrap());
        let a_re = A_RE.get_or_init(|| Regex::new(r"(?i)<a\b").unwrap());
        let block = nav_re.captures(&nav_text).and_then(|c| c.get(1)).map(|m| m.as_str()).unwrap_or(&nav_text);
        toc_entries = a_re.find_iter(block).count();
    } else if let Some(ncx) = ncx_item {
        let ncx_text = ncx.get("href").and_then(|h| epub.text(&epub.resolve_from_opf(h))).unwrap_or_default();
        toc_entries = Regex::new(r"(?i)<navPoint\b").unwrap().find_iter(&ncx_text).count();
    }

    let mimetype_ok = epub.mimetype_ok();
    let mut warnings = Vec::new();
    if !mimetype_ok {
        warnings.push("mimetype entry is missing, not first, not stored, or has the wrong value.".to_string());
    }
    if !missing_from_zip.is_empty() {
        warnings.push(format!("{} manifest item(s) are missing from the archive.", missing_from_zip.len()));
    }
    if !broken_refs.is_empty() {
        warnings.push(format!("{} internal reference(s) point at files that do not exist.", broken_refs.len()));
    }
    if total_words == 0 {
        warnings.push("No text found in the spine — this is an image-only or fixed-layout book. Spell-check and reflow formatting have nothing to work on.".to_string());
    }
    if toc_entries == 0 {
        warnings.push("No table of contents entries found (nav document or NCX).".to_string());
    }
    if !unreferenced.is_empty() {
        warnings.push(format!("{} file(s) in the archive are not listed in the manifest.", unreferenced.len()));
    }

    Report {
        file: epub.source_path.clone(),
        size_bytes: total_bytes,
        file_size_on_disk: std::fs::metadata(&epub.source_path).map(|m| m.len()).unwrap_or(total_bytes),
        version,
        opf_path: epub.opf_path.clone(),
        meta: epub.meta(),
        mimetype_ok,
        text_files,
        image_files,
        css_files,
        font_files,
        other_files,
        file_count,
        manifest_count: manifest.len(),
        spine_count: spine.len(),
        chapters,
        total_words,
        total_images_in_spine,
        total_images: image_files,
        missing_from_zip,
        unreferenced,
        broken_refs,
        toc_entries,
        toc_kind: if nav_item.is_some() { "EPUB3 nav".into() } else if ncx_item.is_some() { "NCX".into() } else { "none".into() },
        stylesheets: manifest
            .iter()
            .filter(|m| m.get("media-type").map(|t| t.eq_ignore_ascii_case("text/css")).unwrap_or(false))
            .filter_map(|m| m.get("href"))
            .map(|h| epub.resolve_from_opf(h))
            .collect(),
        warnings,
    }
}

pub fn format_inspect(r: &Report) -> String {
    let mut l: Vec<String> = Vec::new();
    let row = |l: &mut Vec<String>, k: &str, v: &str| l.push(format!("  {k:<18} {v}"));
    l.push(format!("EPUB report — {}", r.file));
    l.push(String::new());
    l.push("METADATA".into());
    row(&mut l, "Title", if r.meta.title.is_empty() { "(none)" } else { &r.meta.title });
    row(&mut l, "Author", if r.meta.creator.is_empty() { "(none)" } else { &r.meta.creator });
    row(&mut l, "Language", if r.meta.language.is_empty() { "(none)" } else { &r.meta.language });
    row(&mut l, "Publisher", if r.meta.publisher.is_empty() { "(none)" } else { &r.meta.publisher });
    row(&mut l, "Rights", if r.meta.rights.is_empty() { "(none)" } else { &r.meta.rights });
    row(&mut l, "EPUB version", &r.version);
    row(&mut l, "Package file", &r.opf_path);
    l.push(String::new());
    l.push("ARCHIVE".into());
    row(&mut l, "Size", &format!("{} ({} files)", fmt_bytes(r.file_size_on_disk), r.file_count));
    row(
        &mut l,
        "Text / images",
        &format!("{} text/xml · {} images · {} css · {} fonts", r.text_files, r.total_images, r.css_files, r.font_files),
    );
    row(&mut l, "mimetype", if r.mimetype_ok { "OK (first entry, stored, correct value)" } else { "INVALID" });
    row(&mut l, "Spine", &format!("{} document(s)", r.spine_count));
    row(&mut l, "Words in spine", &thousands(r.total_words));
    row(
        &mut l,
        "Table of contents",
        &if r.toc_entries > 0 { format!("{} entries ({})", r.toc_entries, r.toc_kind) } else { format!("none ({})", r.toc_kind) },
    );
    row(&mut l, "Stylesheets", &if r.stylesheets.is_empty() { "(none)".into() } else { r.stylesheets.join(", ") });
    l.push(String::new());
    l.push("SPINE DOCUMENTS".into());
    for c in r.chapters.iter().take(40) {
        let title = c.path.rsplit('/').next().unwrap_or(&c.path);
        let state = if c.missing {
            "MISSING FROM MANIFEST".to_string()
        } else if !c.exists {
            "FILE MISSING".to_string()
        } else if c.words == 0 {
            "no text".to_string()
        } else {
            format!("{} words", c.words)
        };
        let img = if c.images > 0 { format!(" · {} img", c.images) } else { String::new() };
        l.push(format!("  {:<32} {}{}", title, state, img));
    }
    if r.chapters.len() > 40 {
        l.push(format!("  … {} more", r.chapters.len() - 40));
    }
    l.push(String::new());
    l.push("WARNINGS".into());
    if r.warnings.is_empty() {
        l.push("  None — structure looks clean.".into());
    } else {
        for w in &r.warnings {
            l.push(format!("  ! {w}"));
        }
    }
    if !r.broken_refs.is_empty() {
        l.push("  Broken references (first 10):".into());
        for b in r.broken_refs.iter().take(10) {
            l.push(format!("    {} → {}", b.from, b.reference));
        }
    }
    if !r.missing_from_zip.is_empty() {
        let names: Vec<&str> = r.missing_from_zip.iter().take(10).map(|s| s.as_str()).collect();
        l.push(format!("  Missing from archive: {}", names.join(", ")));
    }
    l.join("\n")
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq)]
#[serde(rename_all = "lowercase")]
pub enum Level {
    Pass,
    Warn,
    Fail,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Check {
    pub level: Level,
    pub name: String,
    pub detail: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Validation {
    pub ok: bool,
    pub checks: Vec<Check>,
}

pub fn validate_with_report(epub: &Epub, r: &Report) -> Validation {
    let mut checks: Vec<Check> = Vec::new();
    let mut add = |level: Level, name: &str, detail: String| checks.push(Check { level, name: name.into(), detail });

    add(
        if r.mimetype_ok { Level::Pass } else { Level::Fail },
        "mimetype",
        if r.mimetype_ok {
            "first entry, stored, value \"application/epub+zip\"".into()
        } else {
            "must be the first entry, stored uncompressed, and equal \"application/epub+zip\"".into()
        },
    );
    add(Level::Pass, "container → OPF", r.opf_path.clone());
    let ids: HashSet<String> = epub.manifest().iter().filter_map(|m| m.get("id").cloned()).collect();
    let bad_spine: Vec<String> = epub.spine().iter().filter_map(|s| s.get("idref")).filter(|id| !ids.contains(*id)).cloned().collect();
    add(
        if bad_spine.is_empty() { Level::Pass } else { Level::Fail },
        "spine idrefs",
        if bad_spine.is_empty() { format!("{} item(s) resolve in manifest", r.spine_count) } else { format!("unknown idref(s): {}", bad_spine.join(", ")) },
    );
    add(
        if r.missing_from_zip.is_empty() { Level::Pass } else { Level::Fail },
        "manifest files exist",
        if r.missing_from_zip.is_empty() { format!("{} item(s) present", r.manifest_count) } else { r.missing_from_zip.join(", ") },
    );
    let bad_docs: Vec<&str> = r.chapters.iter().filter(|c| !c.exists || c.missing).map(|c| c.path.as_str()).collect();
    add(
        if bad_docs.is_empty() { Level::Pass } else { Level::Fail },
        "spine files readable",
        if bad_docs.is_empty() { "all spine documents open".into() } else { bad_docs.join(", ") },
    );
    add(
        if r.broken_refs.is_empty() { Level::Pass } else { Level::Fail },
        "internal references",
        if r.broken_refs.is_empty() {
            "no broken local links".into()
        } else {
            format!("{} broken (first: {} → {})", r.broken_refs.len(), r.broken_refs[0].from, r.broken_refs[0].reference)
        },
    );
    add(
        if !r.meta.title.is_empty() { Level::Pass } else { Level::Warn },
        "title",
        if r.meta.title.is_empty() { "missing dc:title".into() } else { r.meta.title.clone() },
    );
    add(
        if !r.meta.language.is_empty() { Level::Pass } else { Level::Warn },
        "language",
        if r.meta.language.is_empty() { "missing dc:language".into() } else { r.meta.language.clone() },
    );
    add(
        if r.toc_entries > 0 { Level::Pass } else { Level::Warn },
        "table of contents",
        if r.toc_entries > 0 { format!("{} entries ({})", r.toc_entries, r.toc_kind) } else { "no nav document or NCX entries".into() },
    );
    add(
        if r.unreferenced.is_empty() { Level::Pass } else { Level::Warn },
        "unreferenced files",
        if r.unreferenced.is_empty() { "none".into() } else { format!("{} file(s) not in manifest", r.unreferenced.len()) },
    );

    Validation { ok: checks.iter().all(|c| c.level != Level::Fail), checks }
}

pub fn validate(epub: &Epub) -> Validation {
    let report = analyze(epub);
    validate_with_report(epub, &report)
}

pub fn format_validate(v: &Validation) -> String {
    let icon = |lv: &Level| match lv {
        Level::Pass => "PASS",
        Level::Warn => "WARN",
        Level::Fail => "FAIL",
    };
    let mut l = vec![format!("Validation — {}", if v.ok { "no blocking problems" } else { "FAILED" }), String::new()];
    for c in &v.checks {
        l.push(format!("  [{}] {:<22} {}", icon(&c.level), c.name, c.detail));
    }
    l.join("\n")
}
