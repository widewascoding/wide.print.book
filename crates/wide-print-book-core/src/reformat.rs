//! reformat: inject an A5 (or custom) page-layout stylesheet into every spine document.

use serde::{Deserialize, Serialize};

use crate::epub::{add_manifest_item, inject_stylesheet, posix_dir, posix_join, posix_relative, Epub};
use crate::paged::{build_page_css, resolve, LayoutOptions, Spec};

pub const PRINT_CSS_NAME: &str = "epub-toolkit-print.css";
pub const PRINT_CSS_ID: &str = "epub-toolkit-print-css";

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ReformatResult {
    pub spec: Spec,
    pub css_path: String,
    pub touched: usize,
    pub skipped: Vec<String>,
}

/// Inject the page-layout stylesheet into the in-memory book (the caller saves it).
pub fn reformat_epub(epub: &mut Epub, opts: &LayoutOptions) -> Result<ReformatResult, String> {
    let spec = resolve(opts)?;
    let css_path = posix_join(&[epub.base(), PRINT_CSS_NAME]);

    epub.set_text(&css_path, build_page_css(&spec));
    epub.opf = add_manifest_item(&epub.opf, &[("id", PRINT_CSS_ID), ("href", PRINT_CSS_NAME), ("media-type", "text/css")])?;

    let mut touched = 0usize;
    let mut skipped: Vec<String> = Vec::new();
    let mut seen: Vec<String> = Vec::new();
    for d in epub.spine_docs() {
        let path = match &d.path {
            Some(p) => p.clone(),
            None => continue,
        };
        if seen.contains(&path) || !epub.has(&path) {
            continue;
        }
        seen.push(path.clone());
        let lower = path.to_ascii_lowercase();
        if !(lower.ends_with(".xhtml") || lower.ends_with(".html") || lower.ends_with(".htm") || lower.ends_with(".xml")) {
            skipped.push(format!("{path} (not XHTML)"));
            continue;
        }
        let xhtml = epub.text(&path).unwrap_or_default();
        let rel = posix_relative(posix_dir(&path), &css_path);
        match inject_stylesheet(&xhtml, &rel, "paged") {
            Some(out) => {
                epub.set_text(&path, out);
                touched += 1;
            }
            None => skipped.push(format!("{path} (no <head> element)")),
        }
    }
    Ok(ReformatResult { spec, css_path, touched, skipped })
}

/// Convenience: read, reformat, save.
pub fn reformat_file(input: &std::path::Path, output: &std::path::Path, opts: &LayoutOptions) -> Result<(ReformatResult, usize), String> {
    let mut epub = Epub::read(input)?;
    let res = reformat_epub(&mut epub, opts)?;
    let bytes = epub.save(output)?;
    Ok((res, bytes))
}
