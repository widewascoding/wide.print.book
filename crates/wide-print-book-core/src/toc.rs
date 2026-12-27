//! toc: regenerate the EPUB 3 navigation document (table of contents) from the headings
//! found in the spine documents.
//!
//! Headings without an `id` get one (`wpb-<document>-<n>`) so the generated links point at
//! the right place. Headings nest by level: an `<h2>` becomes a child of the open `<h1>`,
//! an `<h1>` at the same or a higher level closes it.

use std::collections::HashSet;
use std::sync::OnceLock;

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::epub::{add_manifest_item, posix_dir, posix_join, posix_relative, Epub};
use crate::text::{escape_xml, html_to_text, parse_attrs};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct TocResult {
    pub nav_path: String,
    pub entries: usize,
    pub updated_docs: usize,
    pub title: String,
}

#[derive(Debug, Clone)]
struct Heading {
    level: u8,
    text: String,
    doc: String,
    id: String,
}

#[derive(Debug, Clone)]
struct NavNode {
    text: String,
    href: String,
    children: Vec<NavNode>,
}

/// Scan one XHTML document for headings up to `max_level`. Headings that had no `id` get
/// one inserted into the opening tag, returned as the updated document text.
fn scan_doc(path: &str, xhtml: &str, max_level: u8) -> (Vec<Heading>, Option<String>) {
    static H: OnceLock<Regex> = OnceLock::new();
    static ID: OnceLock<Regex> = OnceLock::new();
    static WS: OnceLock<Regex> = OnceLock::new();
    let re = H.get_or_init(|| Regex::new(r"(?is)<h([1-6])\b([^>]*)>(.*?)</h[1-6]\s*>").unwrap());
    let id_re = ID.get_or_init(|| Regex::new(r#"(?i)\bid\s*=\s*["']([^"']*)["']"#).unwrap());
    let ws = WS.get_or_init(|| Regex::new(r"[^A-Za-z0-9_-]+").unwrap());
    let file = path.rsplit('/').next().unwrap_or(path);
    let stem = ws.replace_all(file.rsplit_once('.').map(|(a, _)| a).unwrap_or(file), "-").into_owned();
    let stem = if stem.is_empty() { "doc".to_string() } else { stem };

    let mut used: HashSet<String> = id_re.captures_iter(xhtml).filter_map(|c| c.get(1)).map(|m| m.as_str().to_string()).collect();
    let mut headings: Vec<Heading> = Vec::new();
    let mut inserts: Vec<(usize, String)> = Vec::new();
    let mut counter = 0usize;
    for c in re.captures_iter(xhtml) {
        let level: u8 = c[1].parse().unwrap_or(1);
        if level > max_level {
            continue;
        }
        let text = html_to_text(c.get(3).map(|m| m.as_str()).unwrap_or(""));
        if text.is_empty() {
            continue;
        }
        let attrs = parse_attrs(c.get(2).map(|m| m.as_str()).unwrap_or(""));
        let mut id = attrs.get("id").map(|s| s.trim().to_string()).unwrap_or_default();
        if id.is_empty() {
            loop {
                counter += 1;
                let cand = format!("wpb-{stem}-{counter}");
                if used.insert(cand.clone()) {
                    id = cand;
                    break;
                }
            }
            // c.get(2) ends right before the '>' of the opening tag.
            inserts.push((c.get(2).map(|m| m.end()).unwrap_or(0), id.clone()));
        }
        headings.push(Heading { level, text, doc: path.to_string(), id });
    }
    let updated = if inserts.is_empty() {
        None
    } else {
        let mut s = xhtml.to_string();
        inserts.sort_by(|a, b| b.0.cmp(&a.0));
        for (pos, id) in inserts {
            s.insert_str(pos, &format!(" id=\"{id}\""));
        }
        Some(s)
    };
    (headings, updated)
}

/// Flat list of headings (document order) → nested outline.
fn nest(headings: &[Heading], nav_dir: &str) -> Vec<NavNode> {
    fn attach(root: &mut Vec<NavNode>, stack: &mut Vec<(u8, NavNode)>, node: NavNode) {
        match stack.last_mut() {
            Some((_, parent)) => parent.children.push(node),
            None => root.push(node),
        }
    }
    let mut root: Vec<NavNode> = Vec::new();
    let mut stack: Vec<(u8, NavNode)> = Vec::new();
    for h in headings {
        let href = format!("{}#{}", posix_relative(nav_dir, &h.doc), h.id);
        let node = NavNode { text: h.text.clone(), href, children: Vec::new() };
        while let Some((lvl, open)) = stack.pop() {
            if lvl >= h.level {
                attach(&mut root, &mut stack, open);
            } else {
                stack.push((lvl, open));
                break;
            }
        }
        stack.push((h.level, node));
    }
    while let Some((_, open)) = stack.pop() {
        attach(&mut root, &mut stack, open);
    }
    root
}

fn render_list(nodes: &[NavNode], indent: usize, out: &mut String) {
    let pad = "  ".repeat(indent);
    out.push_str(&format!("{pad}<ol>\n"));
    for n in nodes {
        let a = format!("<a href=\"{}\">{}</a>", escape_xml(&n.href), escape_xml(&n.text));
        if n.children.is_empty() {
            out.push_str(&format!("{pad}  <li>{a}</li>\n"));
        } else {
            out.push_str(&format!("{pad}  <li>{a}\n"));
            render_list(&n.children, indent + 2, out);
            out.push_str(&format!("{pad}  </li>\n"));
        }
    }
    out.push_str(&format!("{pad}</ol>\n"));
}

fn render_nav(title: &str, lang: &str, nodes: &[NavNode]) -> String {
    let mut ol = String::new();
    render_list(nodes, 0, &mut ol);
    let t = escape_xml(title);
    let lang = escape_xml(lang);
    format!(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE html>\n<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" lang=\"{lang}\" xml:lang=\"{lang}\">\n<head>\n<meta charset=\"utf-8\"/>\n<title>{t}</title>\n</head>\n<body>\n<nav epub:type=\"toc\" id=\"toc\">\n<h1>{t}</h1>\n{ol}</nav>\n</body>\n</html>\n"
    )
}

/// Regenerate the navigation document of the in-memory book from its spine headings
/// (the caller saves it). `max_level` is clamped to 1–6.
pub fn rebuild_toc(epub: &mut Epub, max_level: u8) -> Result<TocResult, String> {
    let max_level = max_level.clamp(1, 6);
    let meta = epub.meta();
    let title = if meta.title.trim().is_empty() { "Contents".to_string() } else { meta.title.trim().to_string() };
    let lang = if meta.language.trim().is_empty() { "en".to_string() } else { meta.language.trim().to_string() };

    let manifest = epub.manifest();
    let nav_item = manifest
        .iter()
        .find(|m| m.get("properties").map(|p| p.split_whitespace().any(|x| x == "nav")).unwrap_or(false));
    let (nav_path, has_nav_item) = match nav_item.and_then(|m| m.get("href")) {
        Some(href) => (epub.resolve_from_opf(href), true),
        None => (posix_join(&[epub.base(), "nav.xhtml"]), false),
    };
    let nav_dir = posix_dir(&nav_path).to_string();

    let mut headings: Vec<Heading> = Vec::new();
    let mut updated_docs = 0usize;
    let mut seen: Vec<String> = Vec::new();
    for d in epub.spine_docs() {
        let Some(path) = d.path else { continue };
        if path == nav_path || seen.contains(&path) {
            continue;
        }
        seen.push(path.clone());
        let lower = path.to_ascii_lowercase();
        if !(lower.ends_with(".xhtml") || lower.ends_with(".html") || lower.ends_with(".htm")) || !epub.has(&path) {
            continue;
        }
        let xhtml = epub.text(&path).unwrap_or_default();
        let (hs, updated) = scan_doc(&path, &xhtml, max_level);
        if let Some(s) = updated {
            epub.set_text(&path, s);
            updated_docs += 1;
        }
        headings.extend(hs);
    }
    if headings.is_empty() {
        return Err(format!("No headings (h1–h{max_level}) were found in the spine, so there is nothing to build a table of contents from."));
    }

    let nodes = nest(&headings, &nav_dir);
    epub.set_text(&nav_path, render_nav(&title, &lang, &nodes));

    if !has_nav_item {
        let mut id = "nav".to_string();
        let existing: HashSet<String> = manifest.iter().filter_map(|m| m.get("id").cloned()).collect();
        let mut n = 1;
        while existing.contains(&id) {
            n += 1;
            id = format!("nav-{n}");
        }
        let href = posix_relative(epub.base(), &nav_path);
        epub.opf = add_manifest_item(
            &epub.opf,
            &[("id", &id), ("href", &href), ("media-type", "application/xhtml+xml"), ("properties", "nav")],
        )?;
    }

    Ok(TocResult { nav_path, entries: headings.len(), updated_docs, title })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn h(level: u8, text: &str) -> Heading {
        Heading { level, text: text.into(), doc: "OEBPS/ch1.xhtml".into(), id: format!("id-{}", text) }
    }

    #[test]
    fn headings_without_ids_get_unique_ones() {
        let doc = r#"<body><h1>One</h1><h1 id="keep">Two</h1><h2>Three</h2><h4>Deep</h4><h3 id="wpb-ch2-1">Four</h3></body>"#;
        let (hs, updated) = scan_doc("OEBPS/ch2.xhtml", doc, 3);
        // "wpb-ch2-1" already exists in the document (on "Four"), so new ids skip it
        assert_eq!(hs.iter().map(|x| (x.level, x.text.as_str(), x.id.as_str())).collect::<Vec<_>>(), vec![(1, "One", "wpb-ch2-2"), (1, "Two", "keep"), (2, "Three", "wpb-ch2-3"), (3, "Four", "wpb-ch2-1")]);
        let updated = updated.unwrap();
        assert!(updated.contains(r#"<h1 id="wpb-ch2-2">One</h1>"#), "{updated}");
        assert!(updated.contains(r#"<h2 id="wpb-ch2-3">Three</h2>"#), "{updated}");
        assert!(updated.contains(r#"<h1 id="keep">Two</h1>"#), "{updated}");
        assert!(updated.contains("<h4>Deep</h4>"), "{updated}");
        assert!(!updated.contains("wpb-ch2-4"), "{updated}");
    }

    #[test]
    fn headings_nest_by_level() {
        let levels = [h(1, "A"), h(2, "B"), h(3, "C"), h(2, "D"), h(1, "E"), h(3, "F"), h(2, "G")];
        let roots = nest(&levels, "OEBPS");
        assert_eq!(roots.len(), 2);
        assert_eq!(roots[0].text, "A");
        let a: Vec<&str> = roots[0].children.iter().map(|n| n.text.as_str()).collect();
        assert_eq!(a, vec!["B", "D"]);
        assert_eq!(roots[0].children[0].children.iter().map(|n| n.text.as_str()).collect::<Vec<_>>(), vec!["C"]);
        assert!(roots[0].children[1].children.is_empty());
        assert_eq!(roots[0].href, "ch1.xhtml#id-A");
        // E is a top-level heading: F (h3) and G (h2) become its children even though F is deeper
        assert_eq!(roots[1].text, "E");
        let e: Vec<&str> = roots[1].children.iter().map(|n| n.text.as_str()).collect();
        assert_eq!(e, vec!["F", "G"]);
    }

    #[test]
    fn nav_markup_is_nested_and_escaped() {
        let levels = [h(1, "Tea & Cake"), h(2, "Low <Tide>")];
        let html = render_nav("My Book", "en", &nest(&levels, "OEBPS/text"));
        assert!(html.contains("xmlns:epub=\"http://www.idpf.org/2007/ops\""), "{html}");
        assert!(html.contains("<nav epub:type=\"toc\" id=\"toc\">"), "{html}");
        assert!(html.contains("href=\"../ch1.xhtml#id-Tea &amp; Cake\">Tea &amp; Cake</a>"), "{html}");
        assert!(html.contains("<li><a href=\"../ch1.xhtml#id-Low &lt;Tide&gt;\">Low &lt;Tide&gt;</a></li>"), "{html}");
        assert!(html.contains("<li><a href=\"../ch1.xhtml#id-Tea &amp; Cake\">Tea &amp; Cake</a>\n    <ol>\n"), "{html}");
    }
}
