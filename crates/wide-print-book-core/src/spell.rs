//! Word-by-word spelling check of all visible text against a bundled dictionary.

use std::collections::{HashMap, HashSet};
use std::sync::{LazyLock, OnceLock};

use regex::Regex;
use serde::{Deserialize, Serialize};

use crate::epub::Epub;
use crate::text::visible_text_for_spelling;

const DICTIONARY_TEXT: &str = include_str!("../../../data/words.txt");

static DICTIONARY: LazyLock<HashSet<String>> = LazyLock::new(|| {
    DICTIONARY_TEXT
        .lines()
        .map(|l| l.trim().to_ascii_lowercase())
        .filter(|l| !l.is_empty() && !l.starts_with('#'))
        .collect()
});

const SUFFIXES: &[&str] = &["s", "t", "d", "m", "re", "ve", "ll", "em", "n"];

pub fn dictionary() -> &'static HashSet<String> {
    &DICTIONARY
}

/// Known if the token itself, its apostrophe-stripped form, or every hyphen/apostrophe part is
/// in the dictionary. `extra` holds user-supplied ignore words (already lowercase).
pub fn is_known_token(token: &str, extra: &HashSet<String>) -> bool {
    let lower = token.to_lowercase();
    if DICTIONARY.contains(&lower) || extra.contains(&lower) {
        return true;
    }
    let parts: Vec<&str> = lower.split(|c| c == '\'' || c == '’' || c == '-').filter(|p| !p.is_empty()).collect();
    if parts.len() < 2 {
        return false;
    }
    let joined: String = parts.concat();
    if DICTIONARY.contains(&joined) {
        return true;
    }
    parts.iter().enumerate().all(|(i, p)| {
        DICTIONARY.contains(*p) || p.chars().count() == 1 || (i > 0 && SUFFIXES.contains(p))
    })
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SpellSummary {
    pub tokens: usize,
    pub chapters: usize,
    pub unknown_unique: usize,
    pub unknown_occurrences: usize,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SpellWord {
    pub word: String,
    pub count: usize,
    pub capitalized_count: usize,
    pub sample_chapter: String,
    pub context: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SpellResult {
    pub summary: SpellSummary,
    pub words: Vec<SpellWord>,
}

fn context_slice(text: &str, start: usize, end: usize) -> String {
    // byte offsets from the regex are char boundaries; walk back/forward up to 45 chars safely
    let mut s = start;
    let mut n = 0;
    while s > 0 && n < 45 {
        let ch = text[..s].chars().next_back().unwrap();
        s -= ch.len_utf8();
        n += 1;
    }
    let mut e = end;
    let mut n = 0;
    while e < text.len() && n < 45 {
        let ch = text[e..].chars().next().unwrap();
        e += ch.len_utf8();
        n += 1;
    }
    format!("{}{}{}", if s > 0 { "…" } else { "" }, &text[s..e], if e < text.len() { "…" } else { "" })
}

/// Run the spell check over every spine document.
/// `ignore` words are added to the dictionary for this run; `min_count` filters the report.
pub fn spellcheck(epub: &Epub, ignore: &[String], min_count: usize) -> SpellResult {
    static TOKEN: OnceLock<Regex> = OnceLock::new();
    let token_re = TOKEN.get_or_init(|| Regex::new(r"[A-Za-z]+(?:['’\-][A-Za-z]+)*").unwrap());
    let extra: HashSet<String> = ignore.iter().map(|w| w.trim().to_ascii_lowercase()).filter(|w| !w.is_empty()).collect();

    let mut stats: HashMap<String, SpellWord> = HashMap::new();
    let mut tokens_total = 0usize;
    let mut docs = 0usize;

    for d in epub.spine_docs() {
        let path = match &d.path {
            Some(p) => p.clone(),
            None => continue,
        };
        let lower_name = path.to_ascii_lowercase();
        if !(lower_name.ends_with(".xhtml") || lower_name.ends_with(".html") || lower_name.ends_with(".htm") || lower_name.ends_with(".xml")) {
            continue;
        }
        let xhtml = match epub.text(&path) {
            Some(t) => t,
            None => continue,
        };
        let text = visible_text_for_spelling(&xhtml);
        if text.is_empty() {
            continue;
        }
        docs += 1;
        for m in token_re.find_iter(&text) {
            let raw = m.as_str();
            tokens_total += 1;
            if is_known_token(raw, &extra) {
                continue;
            }
            let lower = raw.to_lowercase();
            let rec = stats.entry(lower.clone()).or_insert_with(|| SpellWord {
                word: lower.clone(),
                count: 0,
                capitalized_count: 0,
                sample_chapter: path.clone(),
                context: context_slice(&text, m.start(), m.end()),
            });
            rec.count += 1;
            if raw.chars().next().map(|c| c.is_ascii_uppercase()).unwrap_or(false) {
                rec.capitalized_count += 1;
            }
        }
    }

    let unknown_occurrences: usize = stats.values().map(|w| w.count).sum();
    let mut words: Vec<SpellWord> = stats.into_values().filter(|w| w.count >= min_count.max(1)).collect();
    words.sort_by(|a, b| b.count.cmp(&a.count).then_with(|| a.word.cmp(&b.word)));

    SpellResult {
        summary: SpellSummary { tokens: tokens_total, chapters: docs, unknown_unique: words.len(), unknown_occurrences },
        words,
    }
}

pub fn spellcheck_tsv(result: &SpellResult) -> String {
    let esc = |s: &str| s.replace(['\t', '\r', '\n'], " ");
    let mut out = String::from("word\tcount\tcapitalized_count\tsample_chapter\tcontext\n");
    for r in &result.words {
        let ctx = esc(&r.context).split_whitespace().collect::<Vec<_>>().join(" ");
        out.push_str(&format!("{}\t{}\t{}\t{}\t{}\n", r.word, r.count, r.capitalized_count, esc(&r.sample_chapter), ctx));
    }
    out
}

pub fn format_spellcheck(result: &SpellResult, top: usize) -> String {
    let s = &result.summary;
    let mut l = vec![
        "SPELL CHECK".to_string(),
        format!("  Checked {} words across {} spine document(s).", s.tokens, s.chapters),
        format!("  Not in dictionary: {} unique word(s), {} occurrence(s).", s.unknown_unique, s.unknown_occurrences),
        String::new(),
    ];
    if result.words.is_empty() {
        l.push("  No unknown words.".into());
        return l.join("\n");
    }
    let shown: Vec<&SpellWord> = result.words.iter().take(top).collect();
    let w1 = shown.iter().map(|r| r.word.chars().count()).max().unwrap_or(10).max(10);
    l.push(format!("  {:<w1$}  {:>5}  note  context", "word", "count"));
    for r in &shown {
        let note = if r.capitalized_count == r.count { "Cap" } else { "" };
        let ctx: String = r.context.chars().take(84).collect();
        l.push(format!("  {:<w1$}  {:>5}  {:<4}  {}", r.word, r.count, note, ctx));
    }
    if result.words.len() > shown.len() {
        l.push(format!("  … {} more. Use -o report.tsv to write the full list.", result.words.len() - shown.len()));
    }
    l.push(String::new());
    l.push("  Proper nouns, invented words and foreign terms are expected here; check each one before fixing.".into());
    l.join("\n")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dictionary_loaded() {
        assert!(dictionary().len() > 300_000);
        assert!(dictionary().contains("lighthouse"));
    }

    #[test]
    fn suffixes_and_parts() {
        let none = HashSet::new();
        assert!(is_known_token("lighthouse", &none));
        assert!(is_known_token("grandmother's", &none));
        assert!(is_known_token("well-known", &none));
        assert!(!is_known_token("teh", &none));
        assert!(!is_known_token("gardian", &none));
        let extra: HashSet<String> = ["gardian".to_string()].into_iter().collect();
        assert!(is_known_token("gardian", &extra));
    }
}
