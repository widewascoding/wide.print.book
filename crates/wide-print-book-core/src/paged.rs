//! Trim sizes, margin parsing and the generated print stylesheet.

use serde::{Deserialize, Serialize};

/// name, width mm, height mm
pub const TRIM_SIZES: &[(&str, f64, f64)] = &[
    ("A3", 297.0, 420.0),
    ("A4", 210.0, 297.0),
    ("A5", 148.0, 210.0),
    ("A6", 105.0, 148.0),
    ("B5", 176.0, 250.0),
    ("B6", 125.0, 176.0),
    ("B7", 88.0, 125.0),
    ("US-Trade", 152.4, 228.6),
    ("Digest", 139.7, 215.9),
    ("Mass-Market", 107.95, 174.63),
    ("Royal", 156.0, 234.0),
    ("Crown-Quarto", 189.0, 246.0),
    ("Square-8", 203.2, 203.2),
    ("Letter", 215.9, 279.4),
    ("Legal", 215.9, 355.6),
];

pub const DEFAULT_FONT: &str = "Georgia, \"Times New Roman\", Times, serif";

/// Layout options as sent by the shell / CLI (kebab-case keys for the compound names).
#[derive(Debug, Clone, Serialize, Deserialize, Default)]
#[serde(default)]
pub struct LayoutOptions {
    pub size: Option<String>,
    pub inside: Option<String>,
    pub outside: Option<String>,
    pub top: Option<String>,
    pub bottom: Option<String>,
    pub bleed: Option<String>,
    #[serde(rename = "font-size")]
    pub font_size: Option<f64>,
    #[serde(rename = "line-height")]
    pub line_height: Option<f64>,
    pub font: Option<String>,
    pub align: Option<String>,
    /// Selector that starts a new page. Missing = "h1"; empty string = no forced breaks.
    pub chapters: Option<String>,
    /// Indent the first line of consecutive paragraphs in justified text (default true).
    pub indent: Option<bool>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Spec {
    pub size_name: String,
    pub w: f64,
    pub h: f64,
    pub bleed: f64,
    pub inside: f64,
    pub outside: f64,
    pub top: f64,
    pub bottom: f64,
    pub font_size: f64,
    pub line_height: f64,
    pub font: String,
    pub align: String,
    pub chapters: String,
    pub indent: bool,
}

/// Parse a CSS-like length into millimetres. Bare numbers are millimetres.
pub fn to_mm(value: Option<&str>, fallback: f64) -> Result<f64, String> {
    let v = match value {
        Some(v) if !v.trim().is_empty() => v.trim().to_ascii_lowercase(),
        _ => return Ok(fallback),
    };
    let re = regex::Regex::new(r"^(-?\d+(?:\.\d+)?)\s*(mm|cm|in|pt|px)?$").unwrap();
    let caps = re.captures(&v).ok_or_else(|| format!("Cannot parse length \"{v}\". Use e.g. 18mm, 1.5cm, 0.7in."))?;
    let n: f64 = caps[1].parse().map_err(|_| format!("Cannot parse length \"{v}\"."))?;
    let unit = caps.get(2).map(|m| m.as_str()).unwrap_or("mm");
    let factor = match unit {
        "cm" => 10.0,
        "in" => 25.4,
        "pt" => 25.4 / 72.0,
        "px" => 25.4 / 96.0,
        _ => 1.0,
    };
    Ok(n * factor)
}

fn r2(n: f64) -> f64 {
    (n * 100.0).round() / 100.0
}

pub fn fmt_mm(n: f64) -> String {
    let v = r2(n);
    if (v - v.round()).abs() < 1e-9 {
        format!("{}mm", v.round() as i64)
    } else {
        format!("{v}mm")
    }
}

pub fn resolve_size(name: &str) -> Result<(String, f64, f64), String> {
    let key = name.trim();
    if let Some((preset, w, h)) = TRIM_SIZES.iter().find(|(k, _, _)| k.eq_ignore_ascii_case(key)) {
        return Ok((preset.to_string(), *w, *h));
    }
    // Custom "WxH". Units: mm by default, or in/cm via suffix. Bare small numbers (both <= 20)
    // are read as inches, so "6x9" means the classic 6 x 9 inch US Trade trim.
    let lower = key.to_ascii_lowercase();
    let re = regex::Regex::new(r"^(\d+(?:\.\d+)?)\s*(mm|cm|in)?\s*[x×]\s*(\d+(?:\.\d+)?)\s*(mm|cm|in)?$").unwrap();
    if let Some(c) = re.captures(&lower) {
        let a: f64 = c[1].parse().unwrap_or(0.0);
        let b: f64 = c[3].parse().unwrap_or(0.0);
        // One default unit for both bare numbers, so "20x30" cannot become 20 inches by 30 mm.
        let bare = if a <= 20.0 && b <= 20.0 { 25.4 } else { 1.0 };
        let factor = |unit: Option<&str>| match unit {
            Some("mm") => 1.0,
            Some("cm") => 10.0,
            Some("in") => 25.4,
            _ => bare,
        };
        let w = r2(a * factor(c.get(2).map(|m| m.as_str())));
        let h = r2(b * factor(c.get(4).map(|m| m.as_str())));
        return Ok((format!("{key}mm"), w, h));
    }
    let presets: Vec<&str> = TRIM_SIZES.iter().map(|(k, _, _)| *k).collect();
    Err(format!(
        "Unknown trim size \"{name}\". Presets: {} — or give WxH, e.g. 135x216 (mm), 135mmx216mm, or 6x9 (inches).",
        presets.join(", ")
    ))
}

pub fn resolve(opts: &LayoutOptions) -> Result<Spec, String> {
    let (size_name, w, h) = resolve_size(opts.size.as_deref().unwrap_or("A5"))?;
    let spec = Spec {
        size_name,
        w,
        h,
        bleed: to_mm(opts.bleed.as_deref(), 0.0)?,
        inside: to_mm(opts.inside.as_deref(), 18.0)?,
        outside: to_mm(opts.outside.as_deref(), 15.0)?,
        top: to_mm(opts.top.as_deref(), 18.0)?,
        bottom: to_mm(opts.bottom.as_deref(), 20.0)?,
        font_size: opts.font_size.unwrap_or(11.0),
        line_height: opts.line_height.unwrap_or(1.5),
        font: opts.font.clone().filter(|f| !f.trim().is_empty()).unwrap_or_else(|| DEFAULT_FONT.to_string()),
        align: if opts.align.as_deref() == Some("left") { "left".into() } else { "justify".into() },
        chapters: opts.chapters.clone().unwrap_or_else(|| "h1".into()),
        indent: opts.indent.unwrap_or(true),
    };
    for (name, v) in [("inside", spec.inside), ("outside", spec.outside), ("top", spec.top), ("bottom", spec.bottom), ("bleed", spec.bleed)] {
        if !(v >= 0.0) {
            return Err(format!("Margin \"{name}\" must be zero or a positive length."));
        }
    }
    if !(spec.font_size > 0.0) || !(spec.line_height > 0.0) {
        return Err("font-size and line-height must be positive numbers.".into());
    }
    Ok(spec)
}

/// Stylesheet injected last into every spine document. Reflowable readers ignore @page size,
/// while print renderers (browsers, PDF engines) honour it.
pub fn build_page_css(s: &Spec) -> String {
    let b = s.bleed;
    let page_w = s.w + 2.0 * b;
    let page_h = s.h + 2.0 * b;
    let mut l: Vec<String> = Vec::new();
    l.push(format!(
        "/* epub-toolkit · page layout: trim {} {}x{}mm{} · {}pt/{} */",
        s.size_name,
        r2(s.w),
        r2(s.h),
        if b > 0.0 { format!(" + {}mm bleed", r2(b)) } else { String::new() },
        s.font_size,
        s.line_height
    ));
    l.push("@page {".into());
    l.push(format!("  size: {} {};", fmt_mm(page_w), fmt_mm(page_h)));
    l.push(format!("  margin: {} {} {} {};", fmt_mm(s.top + b), fmt_mm(s.outside + b), fmt_mm(s.bottom + b), fmt_mm(s.inside + b)));
    l.push("}".into());
    l.push(format!("@page :left  {{ margin-left: {}; margin-right: {}; }}", fmt_mm(s.outside + b), fmt_mm(s.inside + b)));
    l.push(format!("@page :right {{ margin-left: {}; margin-right: {}; }}", fmt_mm(s.inside + b), fmt_mm(s.outside + b)));
    l.push(format!("@page :first {{ margin-left: {}; margin-right: {}; }}", fmt_mm(s.inside + b), fmt_mm(s.outside + b)));
    l.push(String::new());
    l.push(format!("html {{ font-size: {}pt; }}", s.font_size));
    l.push("body {".into());
    l.push(format!("  font-family: {};", s.font));
    l.push(format!("  font-size: {}pt !important;", s.font_size));
    l.push(format!("  line-height: {} !important;", s.line_height));
    l.push(format!("  text-align: {} !important;", s.align));
    l.push("  margin: 0 !important;".into());
    l.push("  padding: 0 !important;".into());
    l.push("  hyphens: auto;".into());
    l.push("  -webkit-hyphens: auto;".into());
    l.push("  widows: 2;".into());
    l.push("  orphans: 2;".into());
    l.push("}".into());
    l.push("p { margin: 0; widows: 2; orphans: 2; }".into());
    if s.align == "justify" && s.indent {
        l.push("p + p { text-indent: 1.25em; }".into());
    }
    l.push("h1, h2, h3, h4, h5, h6 {".into());
    l.push("  text-indent: 0;".into());
    l.push("  text-align: left;".into());
    l.push("  line-height: 1.25;".into());
    l.push("  page-break-after: avoid;".into());
    l.push("  break-after: avoid-page;".into());
    l.push("  page-break-inside: avoid;".into());
    l.push("  break-inside: avoid;".into());
    l.push("}".into());
    l.push("h1 { font-size: 1.7em; margin: 0 0 1.4em; text-align: center; }".into());
    l.push("h2 { font-size: 1.3em; margin: 1.4em 0 0.6em; }".into());
    l.push("h3 { font-size: 1.1em; margin: 1.1em 0 0.4em; }".into());
    if !s.chapters.is_empty() {
        l.push(format!(
            "{} {{ page-break-before: always !important; break-before: page !important; margin-top: 0; }}",
            s.chapters
        ));
    } else {
        l.push("h1, h2, h3 { margin-top: 1.4em; }".into());
    }
    l.push("img, svg, image { max-width: 100% !important; height: auto !important; }".into());
    l.push("img { page-break-inside: avoid; break-inside: avoid; }".into());
    l.push("figure, table, pre, blockquote { page-break-inside: avoid; break-inside: avoid; }".into());
    l.push("blockquote { margin: 1em 1.8em; }".into());
    l.push("table { width: 100%; max-width: 100%; border-collapse: collapse; font-size: 0.9em; }".into());
    l.push("pre { white-space: pre-wrap; overflow-wrap: anywhere; font-size: 0.82em; line-height: 1.35; }".into());
    l.push("code, kbd, samp, tt { font-family: \"Courier New\", Courier, monospace; font-size: 0.9em; }".into());
    l.push("a { color: inherit; text-decoration: none; }".into());
    l.push("hr { border: 0; border-top: 1px solid #999; width: 30%; margin: 1.4em auto; }".into());
    l.push("p:empty, div:empty { display: none; }".into());
    l.join("\n") + "\n"
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a5_defaults() {
        let s = resolve(&LayoutOptions::default()).unwrap();
        assert_eq!((s.size_name.as_str(), s.w, s.h), ("A5", 148.0, 210.0));
        let css = build_page_css(&s);
        assert!(css.contains("size: 148mm 210mm;"), "{css}");
        assert!(css.contains("margin: 18mm 15mm 20mm 18mm;"));
        assert!(css.contains("@page :left  { margin-left: 15mm; margin-right: 18mm; }"));
        assert!(css.contains("h1 { page-break-before: always !important; break-before: page !important; margin-top: 0; }"));
    }

    #[test]
    fn custom_sizes_and_units() {
        assert_eq!(resolve_size("6x9").unwrap(), ("6x9mm".to_string(), 152.4, 228.6));
        assert_eq!(resolve_size("135x216").unwrap().1, 135.0);
        assert_eq!(resolve_size("20x30").unwrap(), ("20x30mm".to_string(), 20.0, 30.0));
        assert_eq!(to_mm(Some("0.9in"), 0.0).unwrap(), 22.86);
        assert_eq!(to_mm(Some("1.5cm"), 0.0).unwrap(), 15.0);
        assert_eq!(to_mm(None, 18.0).unwrap(), 18.0);
        assert!(resolve_size("nope").is_err());
        let opts = LayoutOptions {
            size: Some("6x9".into()),
            bleed: Some("3mm".into()),
            inside: Some("20mm".into()),
            outside: Some("1.5cm".into()),
            top: Some("20".into()),
            bottom: Some("0.9in".into()),
            font_size: Some(10.5),
            line_height: Some(1.4),
            chapters: Some(String::new()),
            align: Some("left".into()),
            font: None,
            indent: None,
        };
        let s = resolve(&opts).unwrap();
        let css = build_page_css(&s);
        assert!(css.contains("size: 158.4mm 234.6mm;"), "{css}");
        assert!(css.contains("margin: 23mm 18mm 25.86mm 23mm;"), "{css}");
        assert!(css.contains("text-align: left !important;"));
        assert!(!css.contains("text-indent: 1.25em"));
        assert!(!css.contains("break-before: page !important"));
    }

    #[test]
    fn indent_can_be_disabled() {
        let on = build_page_css(&resolve(&LayoutOptions::default()).unwrap());
        assert!(on.contains("p + p { text-indent: 1.25em; }"));
        let off = build_page_css(&resolve(&LayoutOptions { indent: Some(false), ..Default::default() }).unwrap());
        assert!(!off.contains("text-indent: 1.25em"));
        assert!(!resolve(&LayoutOptions { indent: Some(false), ..Default::default() }).unwrap().indent);
    }
}
