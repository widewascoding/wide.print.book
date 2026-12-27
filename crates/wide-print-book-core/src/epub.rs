//! EPUB container model: read an .epub, query/edit OPF + XHTML, write it back.

use std::collections::BTreeMap;
use std::path::Path;
use std::sync::OnceLock;

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::text::{decode_entities, escape_xml, parse_attrs};
use crate::zip::{read_zip, write_zip, ZipEntry};

pub fn posix_dir(p: &str) -> &str {
    match p.rfind('/') {
        Some(i) => &p[..i],
        None => "",
    }
}

pub fn posix_join(parts: &[&str]) -> String {
    // `..` pops the previous segment, so "../Images/pic.jpg" from "OEBPS/Text" becomes
    // "OEBPS/Images/pic.jpg" (leading ".." cannot leave the archive root and is dropped).
    let mut out: Vec<&str> = Vec::new();
    for seg in parts.iter().flat_map(|p| p.split('/')) {
        match seg {
            "" | "." => {}
            ".." => {
                out.pop();
            }
            s => out.push(s),
        }
    }
    out.join("/")
}

pub fn safe_decode(s: &str) -> String {
    let bytes = s.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let (Some(h), Some(l)) = (hex_val(bytes[i + 1]), hex_val(bytes[i + 2])) {
                out.push(h * 16 + l);
                i += 3;
                continue;
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8(out).unwrap_or_else(|_| s.to_string())
}

fn hex_val(b: u8) -> Option<u8> {
    match b {
        b'0'..=b'9' => Some(b - b'0'),
        b'a'..=b'f' => Some(b - b'a' + 10),
        b'A'..=b'F' => Some(b - b'A' + 10),
        _ => None,
    }
}

/// Relative path from one directory to a POSIX target path (both relative to the archive root).
pub fn posix_relative(from_dir: &str, to_path: &str) -> String {
    let from: Vec<&str> = if from_dir.is_empty() { Vec::new() } else { from_dir.split('/').collect() };
    let to: Vec<&str> = to_path.split('/').collect();
    let mut i = 0;
    while i < from.len() && i + 1 < to.len() && from[i] == to[i] {
        i += 1;
    }
    let mut parts: Vec<&str> = vec![".."; from.len() - i];
    parts.extend_from_slice(&to[i..]);
    parts.join("/")
}

/// Resolve `href` against a directory (both POSIX, relative to the archive root).
fn resolve_from(dir: &str, href: &str) -> String {
    let clean = href.split('#').next().unwrap_or("");
    let clean = clean.split('?').next().unwrap_or("");
    posix_join(&[dir, &safe_decode(clean)])
}

#[derive(Debug, Clone, Serialize, Deserialize, Default)]
pub struct Meta {
    pub title: String,
    pub creator: String,
    pub language: String,
    pub publisher: String,
    pub date: String,
    pub rights: String,
    pub description: String,
}

#[derive(Debug, Clone)]
pub struct Doc {
    pub name: String,
    pub data: Vec<u8>,
}

pub struct Epub {
    entries: Vec<Doc>,
    /// Names that were stored uncompressed in the source archive (e.g. `mimetype`).
    zip_stored: Vec<String>,
    pub source_path: String,
    pub opf_path: String,
    pub opf: String,
}

impl Epub {
    pub fn read(path: &Path) -> Result<Epub, String> {
        let bytes = std::fs::read(path).map_err(|e| format!("Cannot read {}: {e}", path.display()))?;
        Self::from_bytes(path.to_string_lossy().to_string(), &bytes)
    }

    pub fn from_bytes(source: String, bytes: &[u8]) -> Result<Epub, String> {
        let z = read_zip(bytes)?;
        let zip_stored: Vec<String> = z.iter().filter(|e| e.stored).map(|e| e.name.clone()).collect();
        let entries: Vec<Doc> = z.into_iter().map(|e| Doc { name: e.name, data: e.data }).collect();
        if !entries.iter().any(|e| e.name == "META-INF/container.xml") {
            return Err("Not an EPUB: META-INF/container.xml is missing.".into());
        }
        let container = String::from_utf8_lossy(&entries.iter().find(|e| e.name == "META-INF/container.xml").unwrap().data).to_string();
        let opf_path = {
            static RE: OnceLock<Regex> = OnceLock::new();
            let re = RE.get_or_init(|| Regex::new(r"(?is)<rootfile\b[^>]*>").unwrap());
            let tag = re.find(&container).map(|m| m.as_str()).ok_or("Could not locate the OPF package document (no <rootfile>).")?;
            parse_attrs(tag).get("full-path").cloned().ok_or("OPF rootfile has no full-path attribute.")?
        };
        let opf = entries
            .iter()
            .find(|e| e.name == opf_path)
            .map(|e| String::from_utf8_lossy(&e.data).to_string())
            .ok_or_else(|| format!("OPF package document not found at {opf_path}"))?;
        Ok(Epub { entries, zip_stored, source_path: source, opf_path, opf })
    }

    pub fn base(&self) -> &str {
        posix_dir(&self.opf_path)
    }

    pub fn first_entry_name(&self) -> Option<&str> {
        self.entries.first().map(|e| e.name.as_str())
    }

    pub fn has(&self, name: &str) -> bool {
        self.entries.iter().any(|e| e.name == name)
    }

    pub fn text(&self, name: &str) -> Option<String> {
        self.entries.iter().find(|e| e.name == name).map(|e| String::from_utf8_lossy(&e.data).to_string())
    }

    pub fn buffer(&self, name: &str) -> Option<&[u8]> {
        self.entries.iter().find(|e| e.name == name).map(|e| e.data.as_slice())
    }

    pub fn set(&mut self, name: &str, data: Vec<u8>) {
        if let Some(e) = self.entries.iter_mut().find(|e| e.name == name) {
            e.data = data;
        } else {
            self.entries.push(Doc { name: name.to_string(), data });
        }
    }

    pub fn set_text(&mut self, name: &str, text: String) {
        self.set(name, text.into_bytes());
    }

    pub fn entries(&self) -> &[Doc] {
        &self.entries
    }

    /// Whether the archive as a whole is well-formed: mimetype first, stored and correct value.
    pub fn mimetype_ok(&self) -> bool {
        self.entries.first().map(|e| e.name == "mimetype" && e.data == b"application/epub+zip").unwrap_or(false)
    }

    pub fn source_entry_stored(&self, name: &str) -> bool {
        self.zip_stored.iter().any(|n| n == name)
    }

    pub fn resolve_from_opf(&self, href: &str) -> String {
        resolve_from(self.base(), href)
    }

    pub fn resolve_from_doc(&self, doc_path: &str, href: &str) -> String {
        resolve_from(posix_dir(doc_path), href)
    }

    pub fn manifest(&self) -> Vec<BTreeMap<String, String>> {
        manifest_items(&self.opf)
    }

    pub fn spine(&self) -> Vec<BTreeMap<String, String>> {
        spine_items(&self.opf)
    }

    pub fn meta(&self) -> Meta {
        opf_meta(&self.opf)
    }

    /// Spine itemrefs resolved against the manifest, in reading order.
    pub fn spine_docs(&self) -> Vec<SpineDoc> {
        let manifest = self.manifest();
        self.spine()
            .into_iter()
            .map(|itemref| {
                let idref = itemref.get("idref").cloned().unwrap_or_default();
                let item = manifest.iter().find(|m| m.get("id").map(|s| s.as_str()) == Some(idref.as_str())).cloned();
                let href = item.as_ref().and_then(|i| i.get("href").cloned());
                let path = href.as_ref().map(|h| self.resolve_from_opf(h));
                SpineDoc { idref, line: itemref.get("linear").cloned(), item, href, path }
            })
            .collect()
    }

    /// Serialize the archive, honoring `mimetype` first + stored.
    pub fn save(&self, path: &Path) -> Result<usize, String> {
        let stored_names: Vec<String> = self.zip_stored.clone();
        let list: Vec<ZipEntry> = self
            .entries
            .iter()
            .map(|e| ZipEntry {
                name: e.name.clone(),
                // `self.opf` is the live package document; keep the archive entry in sync with it.
                data: if e.name == self.opf_path { self.opf.clone().into_bytes() } else { e.data.clone() },
                stored: stored_names.contains(&e.name),
            })
            .collect();
        let bytes = write_zip(&list)?;
        std::fs::write(path, &bytes).map_err(|e| format!("Cannot write {}: {e}", path.display()))?;
        Ok(bytes.len())
    }
}

#[derive(Debug, Clone)]
pub struct SpineDoc {
    pub idref: String,
    pub line: Option<String>,
    pub item: Option<BTreeMap<String, String>>,
    pub href: Option<String>,
    pub path: Option<String>,
}

// ---- OPF helpers ----------------------------------------------------------

fn block_inner<'a>(opf: &'a str, tag: &str) -> Option<&'a str> {
    let re = Regex::new(&format!(r"(?is)<{tag}\b[^>]*>(.*?)</{tag}\s*>")).ok()?;
    re.captures(opf).and_then(|c| c.get(1)).map(|m| m.as_str())
}

fn tags_in(inner: &str, tag: &str) -> Vec<String> {
    let re = Regex::new(&format!(r"(?is)<{tag}\b[^>]*/?>")).unwrap();
    re.find_iter(inner).map(|m| m.as_str().to_string()).collect()
}

pub fn manifest_items(opf: &str) -> Vec<BTreeMap<String, String>> {
    match block_inner(opf, "manifest") {
        Some(inner) => tags_in(inner, "item").iter().map(|t| parse_attrs(t).into_iter().collect()).collect(),
        None => Vec::new(),
    }
}

pub fn spine_items(opf: &str) -> Vec<BTreeMap<String, String>> {
    match block_inner(opf, "spine") {
        Some(inner) => tags_in(inner, "itemref").iter().map(|t| parse_attrs(t).into_iter().collect()).collect(),
        None => Vec::new(),
    }
}

pub fn opf_meta(opf: &str) -> Meta {
    let pick = |name: &str| -> String {
        let re = Regex::new(&format!(r"(?is)<dc:{name}\b[^>]*>(.*?)</dc:{name}\s*>")).unwrap();
        let strip = Regex::new(r"(?s)<[^>]+>").unwrap();
        re.captures(opf)
            .and_then(|c| c.get(1))
            .map(|m| decode_entities(strip.replace_all(m.as_str(), "").trim()).trim().to_string())
            .unwrap_or_default()
    };
    Meta {
        title: pick("title"),
        creator: pick("creator"),
        language: pick("language"),
        publisher: pick("publisher"),
        date: pick("date"),
        rights: pick("rights"),
        description: pick("description"),
    }
}

/// Add (or replace by id/href) a manifest item in the OPF text.
pub fn add_manifest_item(opf: &str, item: &[(&str, &str)]) -> Result<String, String> {
    let re = Regex::new(r"(?is)(<manifest\b[^>]*>)(.*?)(</manifest\s*>)").unwrap();
    let caps = re.captures(opf).ok_or("OPF has no <manifest> element.")?;
    let open = caps.get(1).unwrap().as_str().to_string();
    let inner = caps.get(2).unwrap().as_str().to_string();
    let close = caps.get(3).unwrap().as_str().to_string();
    let want_id = item.iter().find(|(k, _)| *k == "id").map(|(_, v)| *v).unwrap_or("");
    let want_href = item.iter().find(|(k, _)| *k == "href").map(|(_, v)| *v).unwrap_or("");

    let mut kept: Vec<String> = tags_in(&inner, "item")
        .into_iter()
        .filter(|tag| {
            let a = parse_attrs(tag);
            let id = a.get("id").map(|s| s.as_str()).unwrap_or("");
            let href = a.get("href").map(|s| s.as_str()).unwrap_or("");
            !(id == want_id || href == want_href)
        })
        .collect();
    let attr_str = item
        .iter()
        .filter(|(_, v)| !v.is_empty())
        .map(|(k, v)| format!("{k}=\"{}\"", escape_xml(v)))
        .collect::<Vec<_>>()
        .join(" ");
    kept.push(format!("<item {attr_str}/>"));
    let new_inner = format!("\n    {}\n  ", kept.join("\n    "));
    let replaced = format!("{open}{new_inner}{close}");
    Ok(opf.replacen(caps.get(0).unwrap().as_str(), &replaced, 1))
}

/// Insert (or refresh) the toolkit stylesheet link as the last element of <head>.
/// Returns None when the document has no <head>.
pub fn inject_stylesheet(xhtml: &str, href: &str, marker: &str) -> Option<String> {
    let existing = Regex::new(&format!(r#"(?is)<link\b[^>]*data-epub-toolkit="{marker}"[^>]*>\s*"#)).unwrap();
    let out = existing.replace_all(xhtml, "").into_owned();
    let link = format!("<link rel=\"stylesheet\" type=\"text/css\" href=\"{}\" data-epub-toolkit=\"{marker}\"/>", escape_xml(href));
    let close_head = Regex::new(r"(?i)</head\s*>").unwrap();
    if let Some(m) = close_head.find(&out) {
        let mut s = String::with_capacity(out.len() + link.len() + 1);
        s.push_str(&out[..m.start()]);
        s.push_str(&link);
        s.push('\n');
        s.push_str(&out[m.start()..]);
        return Some(s);
    }
    let open_head = Regex::new(r"(?i)<head\b[^>]*>").unwrap();
    if let Some(m) = open_head.find(&out) {
        let mut s = String::with_capacity(out.len() + link.len() + 1);
        s.push_str(&out[..m.end()]);
        s.push('\n');
        s.push_str(&link);
        s.push_str(&out[m.end()..]);
        return Some(s);
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn posix_join_resolves_parent_segments() {
        assert_eq!(posix_join(&["OEBPS/Text", "../Images/pic.jpg"]), "OEBPS/Images/pic.jpg");
        assert_eq!(posix_join(&["OEBPS", "./Text/../Images/pic.jpg"]), "OEBPS/Images/pic.jpg");
        assert_eq!(posix_join(&["OEBPS", "../../escape.png"]), "escape.png");
        assert_eq!(posix_join(&["", "OEBPS/", "/Images//pic.jpg"]), "OEBPS/Images/pic.jpg");
    }
}
