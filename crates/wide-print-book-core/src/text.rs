//! Entity decoding and XHTML-to-text helpers.

use std::collections::HashMap;

use regex::Regex;
use std::sync::OnceLock;

pub fn decode_entities(s: &str) -> String {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"&#x([0-9a-fA-F]+);|&#(\d+);|&([a-zA-Z][a-zA-Z0-9]+);").unwrap());
    re.replace_all(s, |caps: &regex::Captures| -> String {
        if let Some(h) = caps.get(1) {
            return u32::from_str_radix(h.as_str(), 16).ok().and_then(char::from_u32).map(|c| c.to_string()).unwrap_or_else(|| " ".into());
        }
        if let Some(d) = caps.get(2) {
            return d.as_str().parse::<u32>().ok().and_then(char::from_u32).map(|c| c.to_string()).unwrap_or_else(|| " ".into());
        }
        let name = caps.get(3).map(|m| m.as_str().to_ascii_lowercase()).unwrap_or_default();
        named_entity(&name).map(|c| c.to_string()).unwrap_or_else(|| " ".into())
    })
    .into_owned()
}

fn named_entity(name: &str) -> Option<&'static str> {
    Some(match name {
        "nbsp" => " ",
        "amp" => "&",
        "lt" => "<",
        "gt" => ">",
        "quot" => "\"",
        "apos" => "'",
        "mdash" => "—",
        "ndash" => "–",
        "hellip" => "…",
        "lsquo" => "‘",
        "rsquo" => "’",
        "ldquo" => "“",
        "rdquo" => "”",
        "copy" => "©",
        "reg" => "®",
        "trade" => "™",
        "times" => "×",
        "middot" => "·",
        "bull" => "•",
        "deg" => "°",
        "laquo" => "«",
        "raquo" => "»",
        "shy" | "zwnj" | "zwj" => "",
        "thinsp" | "ensp" | "emsp" => " ",
        _ => return None,
    })
}

pub fn unescape_xml(s: &str) -> String {
    decode_entities(s)
}

pub fn escape_xml(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 8);
    for c in s.chars() {
        match c {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            _ => out.push(c),
        }
    }
    out
}

/// Parse attributes out of a single XML start tag: `name="value"` / `name='value'`.
pub fn parse_attrs(tag: &str) -> HashMap<String, String> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r#"([\w:.-]+)\s*=\s*(?:"([^"]*)"|'([^']*)')"#).unwrap());
    let mut map = HashMap::new();
    for c in re.captures_iter(tag) {
        let val = c.get(2).or_else(|| c.get(3)).map(|m| m.as_str()).unwrap_or("");
        map.insert(c[1].to_string(), unescape_xml(val));
    }
    map
}

/// Visible text of an XHTML document: scripts/styles/head removed, tags stripped,
/// entities decoded, whitespace collapsed.
pub fn html_to_text(xhtml: &str) -> String {
    static XML_DECL: OnceLock<Regex> = OnceLock::new();
    static COMMENT: OnceLock<Regex> = OnceLock::new();
    static HEADISH: OnceLock<Regex> = OnceLock::new();
    static TAGS: OnceLock<Regex> = OnceLock::new();
    static WS: OnceLock<Regex> = OnceLock::new();
    let s = XML_DECL.get_or_init(|| Regex::new(r"(?is)<\?xml[^>]*\?>").unwrap()).replace_all(xhtml, " ");
    let s = COMMENT.get_or_init(|| Regex::new(r"(?s)<!--.*?-->").unwrap()).replace_all(&s, " ");
    let s = HEADISH
        .get_or_init(|| {
            Regex::new(r"(?is)<script\b[^>]*>.*?</script\s*>|<style\b[^>]*>.*?</style\s*>|<head\b[^>]*>.*?</head\s*>|<title\b[^>]*>.*?</title\s*>").unwrap()
        })
        .replace_all(&s, " ");
    let s = TAGS.get_or_init(|| Regex::new(r"(?s)<[^>]+>").unwrap()).replace_all(&s, " ");
    let decoded = decode_entities(&s);
    WS.get_or_init(|| Regex::new(r"\s+").unwrap()).replace_all(decoded.trim(), " ").into_owned()
}

/// Same as html_to_text but also drops code/pre blocks (used by the spell checker).
pub fn visible_text_for_spelling(xhtml: &str) -> String {
    static COMMENT: OnceLock<Regex> = OnceLock::new();
    static SKIP: OnceLock<Regex> = OnceLock::new();
    let s = COMMENT.get_or_init(|| Regex::new(r"(?s)<!--.*?-->").unwrap()).replace_all(xhtml, " ");
    let s = SKIP
        .get_or_init(|| {
            Regex::new(r"(?is)<script\b[^>]*>.*?</script\s*>|<style\b[^>]*>.*?</style\s*>|<head\b[^>]*>.*?</head\s*>|<code\b[^>]*>.*?</code\s*>|<pre\b[^>]*>.*?</pre\s*>")
                .unwrap()
        })
        .replace_all(&s, " ");
    html_to_text(&s)
}

/// Word count using the same token shape as the spell checker: alphanumerics joined by ' or -.
pub fn count_words(text: &str) -> usize {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"[A-Za-z0-9]+(?:['’\-][A-Za-z0-9]+)*").unwrap());
    re.find_iter(text).count()
}

pub fn count_images(xhtml: &str) -> usize {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"(?i)<(?:img|image)\b").unwrap());
    re.find_iter(xhtml).count()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn text_is_extracted_cleanly() {
        let x = r#"<?xml version="1.0"?><html xmlns="http://www.w3.org/1999/xhtml"><head><title>T</title><style>p{}</style></head><body><h1>Tea &amp; Cake</h1><p>One&#8217;s <em>tale</em>&nbsp;ends.</p></body></html>"#;
        assert_eq!(html_to_text(x), "Tea & Cake One’s tale ends.");
        assert_eq!(count_words("One's well-known tea"), 3);
    }

    #[test]
    fn attrs_parse_both_quote_styles() {
        let a = parse_attrs(r#"<item id='x' href="a.xhtml" media-type="application/xhtml+xml"/>"#);
        assert_eq!(a["id"], "x");
        assert_eq!(a["href"], "a.xhtml");
        assert_eq!(a["media-type"], "application/xhtml+xml");
    }
}
