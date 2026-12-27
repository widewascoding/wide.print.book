//! fix: apply word-level spelling corrections to the in-memory book (saved to a copy).
//!
//! Only text between tags is touched; markup, attributes, scripts and styles keep their
//! bytes. Matching is whole-word and case-insensitive, the replacement follows the case
//! of the original word ("Teh" → "The", "TEH" → "THE", "teh" → "the").

use std::collections::HashMap;
use std::sync::OnceLock;

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::epub::Epub;
use crate::text::escape_xml;

#[derive(Debug, Clone, Serialize, Deserialize, Default, PartialEq, Eq)]
pub struct FixResult {
    pub replacements: usize,
    pub docs: usize,
}

/// Normalised fix list: lower-cased source word → replacement (trimmed). Empty or no-op
/// pairs are dropped.
fn fix_map(fixes: &[(String, String)]) -> HashMap<String, String> {
    let mut map: HashMap<String, String> = HashMap::new();
    for (from, to) in fixes {
        let key = from.trim().to_lowercase();
        let val = to.trim();
        if key.is_empty() || val.is_empty() || key == val.to_lowercase() {
            continue;
        }
        map.insert(key, val.to_string());
    }
    map
}

/// Replacement text cased like the original word.
fn apply_case(original: &str, replacement: &str) -> String {
    let letters: Vec<char> = original.chars().filter(|c| c.is_ascii_alphabetic()).collect();
    if letters.len() > 1 && letters.iter().all(|c| c.is_ascii_uppercase()) {
        return replacement.to_uppercase();
    }
    let lower = replacement.to_lowercase();
    if original.chars().next().map(|c| c.is_ascii_uppercase()).unwrap_or(false) {
        let mut out = String::with_capacity(lower.len());
        for (i, c) in lower.chars().enumerate() {
            if i == 0 {
                out.extend(c.to_uppercase());
            } else {
                out.push(c);
            }
        }
        return out;
    }
    lower
}

/// Replace whole-word matches inside one run of text (no markup).
fn fix_segment(seg: &str, fixes: &HashMap<String, String>) -> (String, usize) {
    static TOKEN: OnceLock<Regex> = OnceLock::new();
    let re = TOKEN.get_or_init(|| Regex::new(r"[A-Za-z]+(?:['’\-][A-Za-z]+)*").unwrap());
    let mut out = String::with_capacity(seg.len());
    let mut last = 0usize;
    let mut count = 0usize;
    for m in re.find_iter(seg) {
        let word = m.as_str();
        let Some(to) = fixes.get(&word.to_lowercase()) else { continue };
        out.push_str(&seg[last..m.start()]);
        out.push_str(&escape_xml(&apply_case(word, to)));
        last = m.end();
        count += 1;
    }
    if count == 0 {
        return (seg.to_string(), 0);
    }
    out.push_str(&seg[last..]);
    (out, count)
}

/// Apply the fixes to the text nodes of one XHTML document.
fn fix_text(xhtml: &str, fixes: &HashMap<String, String>) -> (String, usize) {
    static TAG: OnceLock<Regex> = OnceLock::new();
    let tag = TAG.get_or_init(|| Regex::new(r"(?s)<[^>]*>").unwrap());
    let mut out = String::with_capacity(xhtml.len());
    let mut last = 0usize;
    let mut count = 0usize;
    for m in tag.find_iter(xhtml) {
        let (seg, n) = fix_segment(&xhtml[last..m.start()], fixes);
        out.push_str(&seg);
        count += n;
        out.push_str(m.as_str());
        last = m.end();
    }
    let (seg, n) = fix_segment(&xhtml[last..], fixes);
    out.push_str(&seg);
    count += n;
    (out, count)
}

/// Apply spelling fixes to every spine document of the in-memory book (the caller saves it).
pub fn apply_fixes(epub: &mut Epub, fixes: &[(String, String)]) -> Result<FixResult, String> {
    let map = fix_map(fixes);
    if map.is_empty() {
        return Err("no spelling fixes were given".into());
    }
    let mut result = FixResult::default();
    let mut seen: Vec<String> = Vec::new();
    for d in epub.spine_docs() {
        let Some(path) = d.path else { continue };
        if seen.contains(&path) {
            continue;
        }
        seen.push(path.clone());
        let lower = path.to_ascii_lowercase();
        if !(lower.ends_with(".xhtml") || lower.ends_with(".html") || lower.ends_with(".htm")) {
            continue;
        }
        let Some(xhtml) = epub.text(&path) else { continue };
        let (out, n) = fix_text(&xhtml, &map);
        if n > 0 {
            epub.set_text(&path, out);
            result.replacements += n;
            result.docs += 1;
        }
    }
    Ok(result)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn map(pairs: &[(&str, &str)]) -> HashMap<String, String> {
        fix_map(&pairs.iter().map(|(a, b)| (a.to_string(), b.to_string())).collect::<Vec<_>>())
    }

    #[test]
    fn whole_words_only_and_markup_untouched() {
        let fixes = map(&[("teh", "the"), ("Teh", "The")]);
        let doc = r#"<p class="teh">teh cat and Teh dog, but not tehran or the.</p>"#;
        let (out, n) = fix_text(doc, &fixes);
        assert_eq!(n, 2);
        assert_eq!(out, r#"<p class="teh">the cat and The dog, but not tehran or the.</p>"#);
    }

    #[test]
    fn case_follows_the_original() {
        assert_eq!(apply_case("teh", "The"), "the");
        assert_eq!(apply_case("Teh", "the"), "The");
        assert_eq!(apply_case("TEH", "the"), "THE");
        assert_eq!(apply_case("Teh", "The"), "The");
    }

    #[test]
    fn no_op_fixes_are_dropped() {
        assert!(map(&[("teh", "teh"), ("Teh", "teh"), ("teh", "  "), ("", "x")]).is_empty());
        let fixes = map(&[("recieved", "received")]);
        let (out, n) = fix_segment("She recieved it.", &fixes);
        assert_eq!((out.as_str(), n), ("She received it.", 1));
    }
}
