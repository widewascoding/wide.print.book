//! meta: edit the Dublin Core metadata of the OPF package document.
//!
//! Each `Some(value)` field replaces the inner text of the matching `<dc:…>` element (or
//! inserts the element before `</metadata>` when it does not exist yet). `Some("")`
//! removes the element; `None` leaves it alone.

use std::sync::OnceLock;

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::text::escape_xml;

#[derive(Debug, Clone, Default, Serialize, Deserialize, PartialEq, Eq)]
#[serde(default)]
pub struct MetaEdit {
    pub title: Option<String>,
    pub creator: Option<String>,
    pub language: Option<String>,
    pub publisher: Option<String>,
    pub description: Option<String>,
    pub rights: Option<String>,
}

impl MetaEdit {
    fn fields(&self) -> [(&'static str, Option<&str>); 6] {
        [
            ("title", self.title.as_deref()),
            ("creator", self.creator.as_deref()),
            ("language", self.language.as_deref()),
            ("publisher", self.publisher.as_deref()),
            ("description", self.description.as_deref()),
            ("rights", self.rights.as_deref()),
        ]
    }
}

/// Set or remove one `<dc:name>` element in an OPF string.
fn set_dc(opf: &str, name: &str, value: &str) -> String {
    let existing = Regex::new(&format!(r"(?is)<dc:{name}\b[^>]*/>|<dc:{name}\b[^>]*>.*?</dc:{name}\s*>")).unwrap();
    let val = value.trim();
    if val.is_empty() {
        // Remove the element (and the whitespace that indented it).
        let with_ws = Regex::new(&format!(r"(?is)[ \t]*<dc:{name}\b[^>]*/>|<dc:{name}\b[^>]*>.*?</dc:{name}\s*>[ \t]*\r?\n?")).unwrap();
        if with_ws.is_match(opf) {
            return with_ws.replace_all(opf, "").into_owned();
        }
        return opf.to_string();
    }
    let element = format!("<dc:{name}>{}</dc:{name}>", escape_xml(val));
    if existing.is_match(opf) {
        // NoExpand: "$5" or "$&" in a title must stay literal, not be read as a regex expansion.
        return existing.replacen(opf, 1, regex::NoExpand(&element)).into_owned();
    }
    static CLOSE: OnceLock<Regex> = OnceLock::new();
    let close = CLOSE.get_or_init(|| Regex::new(r"(?i)</metadata\s*>").unwrap());
    if let Some(m) = close.find(opf) {
        let mut s = String::with_capacity(opf.len() + element.len() + 8);
        s.push_str(&opf[..m.start()]);
        s.push_str("  ");
        s.push_str(&element);
        s.push('\n');
        s.push_str(&opf[m.start()..]);
        return s;
    }
    opf.to_string()
}

/// Apply the edit to the OPF text and return the updated package document.
pub fn set_meta(opf: &str, edit: &MetaEdit) -> String {
    let mut out = opf.to_string();
    for (name, value) in edit.fields() {
        if let Some(v) = value {
            out = set_dc(&out, name, v);
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::epub::opf_meta;

    const OPF: &str = r#"<?xml version="1.0"?>
<package version="3.0">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="pub-id">urn:uuid:1</dc:identifier>
    <dc:title>Old Title</dc:title>
    <dc:creator>A. Writer</dc:creator>
    <dc:language>en</dc:language>
  </metadata>
  <manifest/>
</package>"#;

    #[test]
    fn replaces_inserts_and_removes() {
        let edit = MetaEdit {
            title: Some("New & Improved".into()),
            creator: Some("Someone Else".into()),
            language: None,
            publisher: Some("Marrow Bay Press".into()),
            description: None,
            rights: Some(String::new()),
        };
        let out = set_meta(OPF, &edit);
        let m = opf_meta(&out);
        assert_eq!(m.title, "New & Improved");
        assert_eq!(m.creator, "Someone Else");
        assert_eq!(m.language, "en");
        assert_eq!(m.publisher, "Marrow Bay Press");
        assert!(out.contains("<dc:title>New &amp; Improved</dc:title>"), "{out}");
        assert!(out.contains("    <dc:identifier id=\"pub-id\">urn:uuid:1</dc:identifier>"), "{out}");
        assert_eq!(out.matches("</dc:title>").count(), 1);
        assert_eq!(out.matches("<dc:publisher").count(), 1);
        // removing a field that is not there and leaving the rest untouched
        let out2 = set_meta(&out, &MetaEdit { rights: Some(String::new()), ..Default::default() });
        assert_eq!(out2.matches("</dc:publisher>").count(), 1);
        assert!(opf_meta(&out2).title == "New & Improved");
    }

    #[test]
    fn dollar_signs_in_metadata_stay_literal() {
        // Regex::replacen reads "$5" / "$&" as capture expansions unless NoExpand is used.
        let edit = MetaEdit { title: Some("Cost $5 & $& more".into()), ..Default::default() };
        let out = set_meta(OPF, &edit);
        assert!(out.contains("<dc:title>Cost $5 &amp; $&amp; more</dc:title>"), "{out}");
        assert_eq!(opf_meta(&out).title, "Cost $5 & $& more");
    }
}
