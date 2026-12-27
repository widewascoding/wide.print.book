//! Integration tests over an in-memory original sample EPUB.

use wide_print_book_core::epub::{add_manifest_item, inject_stylesheet, manifest_items, spine_items, Epub};
use wide_print_book_core::inspect::{analyze, validate_with_report};
use wide_print_book_core::paged::{build_page_css, resolve, LayoutOptions};
use wide_print_book_core::print::build_print_html;
use wide_print_book_core::reformat::{reformat_epub, PRINT_CSS_NAME};
use wide_print_book_core::spell::spellcheck;
use wide_print_book_core::zip::{write_zip, ZipEntry};

const CH1: &str = r#"<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>The Lamplight</title><link rel="stylesheet" type="text/css" href="style.css"/></head>
<body><h1>The Lamplight</h1>
<p>The lighthouse at Marrow Bay had been dark for eleven winters, and teh village had learned to read the night without it.</p>
<p>Elin Voss was the first to say the lamp should burn again. She had recieved a letter from the harbor master that morning.</p></body></html>"#;

const CH2: &str = r#"<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Low Tide</title><link rel="stylesheet" type="text/css" href="style.css"/></head>
<body><h1>Low Tide</h1>
<p>Every gardian of the bay had kept the same log, page after page of weather, and fear, and small acts of care.</p>
<figure><img src="images/lamp.svg" alt="lamp"/></figure></body></html>"#;

fn sample_bytes() -> Vec<u8> {
    let opf = r#"<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="pub-id">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="pub-id">urn:uuid:1111</dc:identifier>
    <dc:title>The Lantern Keeper of Marrow Bay</dc:title>
    <dc:creator>A. Writer</dc:creator>
    <dc:language>en</dc:language>
  </metadata>
  <manifest>
    <item id="css" href="style.css" media-type="text/css"/>
    <item id="ch1" href="ch1.xhtml" media-type="application/xhtml+xml"/>
    <item id="ch2" href="ch2.xhtml" media-type="application/xhtml+xml"/>
    <item id="lamp" href="images/lamp.svg" media-type="image/svg+xml"/>
  </manifest>
  <spine>
    <itemref idref="ch1"/>
    <itemref idref="ch2"/>
  </spine>
</package>"#;
    let files: Vec<(&str, &[u8])> = vec![
        ("OEBPS/ch1.xhtml", CH1.as_bytes()),
        ("OEBPS/ch2.xhtml", CH2.as_bytes()),
        ("OEBPS/style.css", b"body{font-family:serif}"),
        ("OEBPS/images/lamp.svg", b"<svg xmlns='http://www.w3.org/2000/svg'/>"),
        ("OEBPS/content.opf", opf.as_bytes()),
        ("META-INF/container.xml", br#"<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>"#),
        ("mimetype", b"application/epub+zip"),
    ];
    let entries: Vec<ZipEntry> = files.into_iter().map(|(n, d)| ZipEntry { name: n.into(), data: d.to_vec(), stored: n == "mimetype" }).collect();
    write_zip(&entries).unwrap()
}

fn sample_epub() -> Epub {
    Epub::from_bytes("sample.epub".into(), &sample_bytes()).unwrap()
}

#[test]
fn inspect_reports_structure() {
    let epub = sample_epub();
    let r = analyze(&epub);
    assert!(r.mimetype_ok);
    assert_eq!(r.spine_count, 2);
    assert_eq!(r.total_words, 71);
    assert_eq!(r.total_images_in_spine, 1);
    assert_eq!(r.meta.title, "The Lantern Keeper of Marrow Bay");
    assert_eq!(r.version, "3.0");
    assert!(r.broken_refs.is_empty(), "{:?}", r.broken_refs);
    assert!(r.missing_from_zip.is_empty());
    let v = validate_with_report(&epub, &r);
    assert!(v.ok);
    // TOC is missing in this minimal sample -> warning, not failure
    assert!(v.checks.iter().any(|c| c.name == "table of contents" && c.detail.contains("no nav")));
}

#[test]
fn reformat_a5_is_idempotent_and_valid() {
    let mut epub = sample_epub();
    let res = reformat_epub(&mut epub, &LayoutOptions::default()).unwrap();
    assert_eq!((res.spec.size_name.as_str(), res.spec.w, res.spec.h), ("A5", 148.0, 210.0));
    assert_eq!(res.touched, 2);
    assert_eq!(res.css_path, format!("OEBPS/{PRINT_CSS_NAME}"));
    let css = epub.text(&res.css_path).unwrap();
    assert!(css.contains("size: 148mm 210mm;"));
    assert!(css.contains("margin: 18mm 15mm 20mm 18mm;"));
    assert_eq!(manifest_items(&epub.opf).iter().filter(|m| m.get("href").map(|h| h.as_str()) == Some(PRINT_CSS_NAME)).count(), 1);
    assert_eq!(spine_items(&epub.opf).len(), 2);
    let ch1 = epub.text("OEBPS/ch1.xhtml").unwrap();
    assert!(ch1.contains("href=\"epub-toolkit-print.css\""), "{ch1}");
    assert!(ch1.find("epub-toolkit-print.css").unwrap() > ch1.find("style.css").unwrap());

    reformat_epub(&mut epub, &LayoutOptions::default()).unwrap();
    let ch1 = epub.text("OEBPS/ch1.xhtml").unwrap();
    assert_eq!(ch1.matches("data-epub-toolkit=\"paged\"").count(), 1);
    assert_eq!(manifest_items(&epub.opf).iter().filter(|m| m.get("href").map(|h| h.as_str()) == Some(PRINT_CSS_NAME)).count(), 1);

    let dir = std::env::temp_dir().join(format!("wpb-test-{}", std::process::id()));
    let _ = std::fs::create_dir_all(&dir);
    let out = dir.join("sample-A5.epub");
    let bytes = epub.save(&out).unwrap();
    assert!(bytes > 0);
    let reopened = Epub::read(&out).unwrap();
    assert!(reopened.mimetype_ok());
    assert_eq!(reopened.first_entry_name(), Some("mimetype"));
    // the saved archive must carry the updated OPF and the injected links (not just the in-memory copy)
    assert!(manifest_items(&reopened.opf).iter().any(|m| m.get("href").map(|h| h.as_str()) == Some(PRINT_CSS_NAME)));
    assert!(reopened.text("OEBPS/ch1.xhtml").unwrap().contains("data-epub-toolkit=\"paged\""));
    assert!(reopened.has(&format!("OEBPS/{PRINT_CSS_NAME}")));
    let r = analyze(&reopened);
    assert!(r.broken_refs.is_empty());
    assert!(validate_with_report(&reopened, &r).ok);
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn custom_spec_css() {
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
    let css = build_page_css(&resolve(&opts).unwrap());
    assert!(css.contains("size: 158.4mm 234.6mm;"), "{css}");
    assert!(css.contains("margin: 23mm 18mm 25.86mm 23mm;"), "{css}");
    assert!(css.contains("text-align: left !important;"));
    assert!(!css.contains("break-before: page !important"));
}

#[test]
fn preview_content_extracts_chapters_and_images() {
    let epub = sample_epub();
    let content = wide_print_book_core::content::preview_content(&epub);
    assert_eq!(content.title, "The Lantern Keeper of Marrow Bay");
    assert_eq!(content.author, "A. Writer");
    assert_eq!(content.chapters.len(), 2);
    assert_eq!(content.chapters[0].title, "The Lamplight");
    assert_eq!(content.chapters[1].title, "Low Tide");
    let first = &content.chapters[0];
    assert!(first.html.contains("<h1>The Lamplight</h1>"), "{}", first.html);
    assert!(first.html.contains("teh village"));
    assert!(!first.html.contains("<script") && !first.html.contains("<style"));
    assert!(!first.html.contains("<img") && !first.html.contains("<svg"), "{}", first.html);
    // the lamp sketch exists in the archive: the image becomes a real <img> with an asset
    assert!(content.chapters[1].html.contains("wpb-img:///img/0"), "{}", content.chapters[1].html);
    assert!(!content.chapters[1].html.contains("<svg"), "{}", content.chapters[1].html);
    assert_eq!(content.assets.len(), 1);
    assert_eq!(content.assets[0].path, "OEBPS/images/lamp.svg");
    assert_eq!(content.assets[0].mime, "image/svg+xml");
    assert!(content.assets[0].data.starts_with("PHN2ZyB4bWxucz0n"), "{}", content.assets[0].data); // "<svg xmlns='"
    assert_eq!(content.assets[0].data.len() % 4, 0);
    assert!(first.words > 30 && content.chapters[1].words > 20);
    assert!(wide_print_book_core::content::selector_may_match("h1", &first.html));
}

#[test]
fn preview_keeps_picture_only_and_non_latin_pages() {
    use wide_print_book_core::content::preview_content;
    // A book with no readable Latin text: an SVG-wrapped cover picture, a page holding only a
    // picture, a page of Chinese text (no "words" by the Latin counter) and an empty page.
    let opf = r#"<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="pub-id">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="pub-id">urn:uuid:2222</dc:identifier>
    <dc:title>Pictures Only</dc:title>
    <dc:creator>B. Painter</dc:creator>
    <dc:language>zh</dc:language>
  </metadata>
  <manifest>
    <item id="cover" href="cover.xhtml" media-type="application/xhtml+xml"/>
    <item id="pics" href="pics.xhtml" media-type="application/xhtml+xml"/>
    <item id="cjk" href="cjk.xhtml" media-type="application/xhtml+xml"/>
    <item id="empty" href="empty.xhtml" media-type="application/xhtml+xml"/>
    <item id="img1" href="images/cover.png" media-type="image/png"/>
    <item id="img2" href="images/panel.jpg" media-type="image/jpeg"/>
  </manifest>
  <spine>
    <itemref idref="cover"/>
    <itemref idref="pics"/>
    <itemref idref="cjk"/>
    <itemref idref="empty"/>
  </spine>
</package>"#;
    let cover = r#"<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:xlink="http://www.w3.org/1999/xlink"><head><title>Cover</title></head>
<body><svg xmlns="http://www.w3.org/2000/svg" version="1.1" viewBox="0 0 600 800"><image width="600" height="800" xlink:href="images/cover.png"/></svg></body></html>"#;
    let pics = r#"<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Panel</title></head>
<body><div class="panel"><img src="images/panel.jpg" alt="Panel"/></div></body></html>"#;
    let cjk = r#"<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>One</title></head>
<body><h1>第一章</h1><p>这是一个只有图片和中文的测试。</p></body></html>"#;
    let empty = r#"<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Blank</title></head><body><div> </div></body></html>"#;
    let files: Vec<(&str, &[u8])> = vec![
        ("OEBPS/cover.xhtml", cover.as_bytes()),
        ("OEBPS/pics.xhtml", pics.as_bytes()),
        ("OEBPS/cjk.xhtml", cjk.as_bytes()),
        ("OEBPS/empty.xhtml", empty.as_bytes()),
        ("OEBPS/images/cover.png", b"\x89PNG\r\n\x1a\ncover-bytes"),
        ("OEBPS/images/panel.jpg", b"\xff\xd8\xffpanel-bytes"),
        ("OEBPS/content.opf", opf.as_bytes()),
        ("META-INF/container.xml", br#"<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>"#),
        ("mimetype", b"application/epub+zip"),
    ];
    let entries: Vec<ZipEntry> = files.into_iter().map(|(n, d)| ZipEntry { name: n.into(), data: d.to_vec(), stored: n == "mimetype" }).collect();
    let epub = Epub::from_bytes("pictures.epub".into(), &write_zip(&entries).unwrap()).unwrap();

    let content = preview_content(&epub);
    let paths: Vec<&str> = content.chapters.iter().map(|c| c.path.as_str()).collect();
    assert_eq!(paths, vec!["OEBPS/cover.xhtml", "OEBPS/pics.xhtml", "OEBPS/cjk.xhtml"], "empty pages stay out, picture and Chinese pages stay in");

    // cover: the SVG wrapper is gone but the real picture inside it is shown and carried as an asset
    let cover = &content.chapters[0];
    assert_eq!(cover.words, 0);
    assert_eq!(cover.title, "Section 1");
    assert!(cover.html.contains("<img src=\"wpb-img:///img/0\""), "{}", cover.html);
    assert!(!cover.html.contains("<svg") && !cover.html.contains("[ illustration ]"), "{}", cover.html);

    // picture-only page
    let pic = &content.chapters[1];
    assert_eq!(pic.words, 0);
    assert!(pic.html.contains("<img src=\"wpb-img:///img/1\" alt=\"Panel\"/>"), "{}", pic.html);
    assert_eq!(content.assets.len(), 2);
    assert_eq!((content.assets[0].path.as_str(), content.assets[0].mime.as_str()), ("OEBPS/images/cover.png", "image/png"));
    assert_eq!((content.assets[1].path.as_str(), content.assets[1].mime.as_str()), ("OEBPS/images/panel.jpg", "image/jpeg"));

    // Chinese text: no Latin "words", but readable text keeps the page and its heading names it
    let cjk = &content.chapters[2];
    assert_eq!(cjk.words, 0);
    assert_eq!(cjk.title, "第一章");
    assert!(cjk.html.contains("这是一个只有图片和中文的测试。"), "{}", cjk.html);
}

#[test]
fn spelling_fixes_rewrite_text_only() {
    use wide_print_book_core::fix::apply_fixes;
    let mut epub = sample_epub();
    let fixes = vec![
        ("teh".to_string(), "the".to_string()),
        ("recieved".to_string(), "received".to_string()),
        ("gardian".to_string(), "guardian".to_string()),
        ("lighthouse".to_string(), "lighthouse".to_string()), // no-op: dropped
    ];
    let res = apply_fixes(&mut epub, &fixes).unwrap();
    assert_eq!(res.replacements, 3);
    assert_eq!(res.docs, 2);
    let ch1 = epub.text("OEBPS/ch1.xhtml").unwrap();
    assert!(ch1.contains("and the village"), "{ch1}");
    assert!(ch1.contains("She had received a letter"), "{ch1}");
    assert!(!ch1.contains("teh ") && !ch1.contains("recieved"));
    let ch2 = epub.text("OEBPS/ch2.xhtml").unwrap();
    assert!(ch2.contains("Every guardian of the bay"), "{ch2}");
    // markup, attributes and the rest of the book are untouched
    assert!(ch2.contains("<figure><img src=\"images/lamp.svg\" alt=\"lamp\"/></figure>"), "{ch2}");
    let r = analyze(&epub);
    assert!(r.broken_refs.is_empty() && validate_with_report(&epub, &r).ok);
    // the corrections remove the typos from the spell checker's point of view
    let words: Vec<String> = spellcheck(&epub, &[], 1).words.into_iter().map(|w| w.word).collect();
    assert!(!words.contains(&"teh".to_string()) && !words.contains(&"recieved".to_string()) && !words.contains(&"gardian".to_string()), "{words:?}");
    assert_eq!(analyze(&epub).total_words, r.total_words);
    assert!(apply_fixes(&mut epub, &[]).is_err());
    assert!(apply_fixes(&mut epub, &[("teh".into(), "teh".into())]).is_err());
}

#[test]
fn metadata_edit_updates_opf() {
    use wide_print_book_core::meta::{set_meta, MetaEdit};
    let mut epub = sample_epub();
    let edit = MetaEdit {
        title: Some("The Lantern Keeper".into()),
        creator: Some("B. Editor".into()),
        language: None,
        publisher: Some("Marrow Bay Press".into()),
        description: Some("A quiet story.".into()),
        rights: None,
    };
    epub.opf = set_meta(&epub.opf, &edit);
    let m = epub.meta();
    assert_eq!(m.title, "The Lantern Keeper");
    assert_eq!(m.creator, "B. Editor");
    assert_eq!(m.language, "en");
    assert_eq!(m.publisher, "Marrow Bay Press");
    assert_eq!(m.description, "A quiet story.");
    let r = analyze(&epub);
    assert!(r.broken_refs.is_empty() && validate_with_report(&epub, &r).ok);
    // the OPF is carried into the saved archive
    let dir = std::env::temp_dir().join(format!("wpb-meta-test-{}", std::process::id()));
    let _ = std::fs::create_dir_all(&dir);
    let out = dir.join("sample-meta.epub");
    epub.save(&out).unwrap();
    let reopened = Epub::read(&out).unwrap();
    assert_eq!(reopened.meta().title, "The Lantern Keeper");
    assert_eq!(reopened.meta().publisher, "Marrow Bay Press");
    assert_eq!(reopened.text("OEBPS/ch1.xhtml").unwrap(), CH1);
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn rebuild_toc_creates_nav_and_links_headings() {
    use wide_print_book_core::toc::rebuild_toc;
    let mut epub = sample_epub();
    let res = rebuild_toc(&mut epub, 3).unwrap();
    assert_eq!(res.nav_path, "OEBPS/nav.xhtml");
    assert_eq!(res.entries, 2);
    assert_eq!(res.updated_docs, 2);
    assert_eq!(res.title, "The Lantern Keeper of Marrow Bay");
    let nav = epub.text("OEBPS/nav.xhtml").unwrap();
    assert!(nav.contains("xmlns:epub=\"http://www.idpf.org/2007/ops\""), "{nav}");
    assert!(nav.contains("epub:type=\"toc\""), "{nav}");
    assert!(nav.contains("href=\"ch1.xhtml#wpb-ch1-1\">The Lamplight</a>"), "{nav}");
    assert!(nav.contains("href=\"ch2.xhtml#wpb-ch2-1\">Low Tide</a>"), "{nav}");
    let ch1 = epub.text("OEBPS/ch1.xhtml").unwrap();
    assert!(ch1.contains("<h1 id=\"wpb-ch1-1\">The Lamplight</h1>"), "{ch1}");
    let item = manifest_items(&epub.opf).into_iter().find(|m| m.get("properties").map(|p| p.as_str()) == Some("nav")).expect("nav manifest item");
    assert_eq!(item.get("href").map(|s| s.as_str()), Some("nav.xhtml"));
    assert_eq!(item.get("media-type").map(|s| s.as_str()), Some("application/xhtml+xml"));

    // the regenerated TOC validates and leaves no broken references
    let r = analyze(&epub);
    assert!(r.broken_refs.is_empty(), "{:?}", r.broken_refs);
    assert_eq!(r.toc_entries, 2);
    assert_eq!(r.toc_kind, "EPUB3 nav");
    assert!(validate_with_report(&epub, &r).ok);

    // running it again is stable: the ids already exist, so no document is rewritten
    let nav_before = epub.text("OEBPS/nav.xhtml").unwrap();
    let again = rebuild_toc(&mut epub, 3).unwrap();
    assert_eq!((again.entries, again.updated_docs), (2, 0));
    assert_eq!(epub.text("OEBPS/nav.xhtml").unwrap(), nav_before);
    assert_eq!(manifest_items(&epub.opf).iter().filter(|m| m.get("properties").map(|p| p.as_str()) == Some("nav")).count(), 1);

    // no headings -> an error and the book stays untouched
    let mut empty = sample_epub();
    empty.set_text("OEBPS/ch1.xhtml", "<html><body><p>text</p></body></html>".into());
    empty.set_text("OEBPS/ch2.xhtml", "<html><body><p>more</p></body></html>".into());
    assert!(rebuild_toc(&mut empty, 3).is_err());
    assert!(!empty.has("OEBPS/nav.xhtml"));
}

#[test]
fn spellcheck_flags_planted_typos_only() {
    let epub = sample_epub();
    let res = spellcheck(&epub, &[], 1);
    let words: Vec<&str> = res.words.iter().map(|w| w.word.as_str()).collect();
    assert!(words.contains(&"teh") && words.contains(&"recieved") && words.contains(&"gardian"), "{words:?}");
    assert!(!words.contains(&"lighthouse") && !words.contains(&"grandmother's"));
    assert!(words.contains(&"elin") && words.contains(&"voss"));
    let elin = res.words.iter().find(|w| w.word == "elin").unwrap();
    assert_eq!(elin.capitalized_count, elin.count);
    assert_eq!(res.summary.chapters, 2);
    assert_eq!(res.summary.unknown_occurrences, res.words.iter().map(|w| w.count).sum::<usize>());

    let ignored = spellcheck(&epub, &["teh".into(), "recieved".into(), "gardian".into()], 1);
    assert!(!ignored.words.iter().any(|w| w.word == "teh"));
    let tsv = wide_print_book_core::spell::spellcheck_tsv(&res);
    assert!(tsv.starts_with("word\tcount\tcapitalized_count\tsample_chapter\tcontext\n"));
}

#[test]
fn print_html_has_a5_rules_and_assets() {
    let epub = sample_epub();
    let dir = std::env::temp_dir().join(format!("wpb-print-test-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let built = build_print_html(&epub, &dir, &LayoutOptions::default(), None).unwrap();
    let html = std::fs::read_to_string(&built.html_path).unwrap();
    assert_eq!(built.sections, 2);
    assert!(built.assets.len() == 2);
    assert!(html.contains("@page {\n  size: 148mm 210mm;"), "{html}");
    assert!(html.contains("@import url(\"sample-assets/OEBPS/style.css\");"), "{html}");
    assert!(!html.to_ascii_lowercase().contains("<link"));
    assert!(html.contains("sample-assets/OEBPS/images/lamp.svg"));
    assert!(html.contains(".et-chapter { page-break-before: always; break-before: page; }"));
    assert!(std::path::Path::new(&built.assets_dir).join("OEBPS").join("images").join("lamp.svg").exists());
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn entity_helpers_work() {
    assert_eq!(inject_stylesheet("<html><body>x</body></html>", "a.css", "paged"), None);
    assert_eq!(
        inject_stylesheet("<html><head><title>t</title></head><body></body></html>", "a.css", "paged").unwrap(),
        "<html><head><title>t</title></head><body></body></html>".replace("</head>", "<link rel=\"stylesheet\" type=\"text/css\" href=\"a.css\" data-epub-toolkit=\"paged\"/>\n</head>")
    );
    let opf = add_manifest_item("<package><manifest><item id=\"a\" href=\"a.css\"/></manifest></package>", &[("id", "b"), ("href", "b.css"), ("media-type", "text/css")]).unwrap();
    assert!(opf.contains("b.css") && opf.contains("a.css"));
}

#[test]
fn preview_handles_svg_edges_defs_scripts_and_parent_paths() {
    use wide_print_book_core::content::preview_content;
    let opf = r#"<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="pub-id">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="pub-id">urn:uuid:3333</dc:identifier>
    <dc:title>Edges</dc:title>
    <dc:language>en</dc:language>
  </metadata>
  <manifest>
    <item id="edge" href="Text/edge.xhtml" media-type="application/xhtml+xml"/>
    <item id="defs" href="Text/defs.xhtml" media-type="application/xhtml+xml"/>
    <item id="pic" href="Text/pic.xhtml" media-type="application/xhtml+xml"/>
    <item id="empty" href="Text/empty.xhtml" media-type="application/xhtml+xml"/>
    <item id="used" href="Images/used.png" media-type="image/png"/>
  </manifest>
  <spine>
    <itemref idref="edge"/><itemref idref="defs"/><itemref idref="pic"/><itemref idref="empty"/>
  </spine>
</package>"#;
    let edge = r#"<html xmlns="http://www.w3.org/1999/xhtml"><body><p>Hello</p><svg class="spacer"/><p>Bye</p><svg><rect width="9" height="9"/></svg></body></html>"#;
    let defs = r#"<html xmlns="http://www.w3.org/1999/xhtml" xmlns:xlink="http://www.w3.org/1999/xlink"><body><svg><defs><image xlink:href="../Images/used.png"/></defs><rect width="99" height="99"/></svg></body></html>"#;
    let pic = r#"<html xmlns="http://www.w3.org/1999/xhtml"><body><p><img src="../Images/used.png" alt="Used"/></p></body></html>"#;
    let empty = r#"<html xmlns="http://www.w3.org/1999/xhtml"><body><script>var t="<svg>";</script><div></div></body></html>"#;
    let files: Vec<(&str, &[u8])> = vec![
        ("OEBPS/Text/edge.xhtml", edge.as_bytes()),
        ("OEBPS/Text/defs.xhtml", defs.as_bytes()),
        ("OEBPS/Text/pic.xhtml", pic.as_bytes()),
        ("OEBPS/Text/empty.xhtml", empty.as_bytes()),
        ("OEBPS/Images/used.png", b"\x89PNG\r\n\x1a\nused-bytes"),
        ("OEBPS/content.opf", opf.as_bytes()),
        ("META-INF/container.xml", br#"<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>"#),
        ("mimetype", b"application/epub+zip"),
    ];
    let entries: Vec<ZipEntry> = files.into_iter().map(|(n, d)| ZipEntry { name: n.into(), data: d.to_vec(), stored: n == "mimetype" }).collect();
    let epub = Epub::from_bytes("edges.epub".into(), &write_zip(&entries).unwrap()).unwrap();
    let content = preview_content(&epub);
    let paths: Vec<&str> = content.chapters.iter().map(|c| c.path.as_str()).collect();
    assert_eq!(paths, vec!["OEBPS/Text/edge.xhtml", "OEBPS/Text/defs.xhtml", "OEBPS/Text/pic.xhtml"], "script-only page stays out");

    // a self-closing <svg/> draws nothing and no longer swallows the text after it
    let edge = &content.chapters[0].html;
    assert!(edge.contains("<p>Hello</p>") && edge.contains("<p>Bye</p>"), "{edge}");
    assert_eq!(edge.matches("[ illustration ]").count(), 1, "{edge}");

    // an <image> inside <defs> is a definition, not a visible picture
    let defs = &content.chapters[1].html;
    assert!(!defs.contains("<img") && defs.contains("[ illustration ]"), "{defs}");

    // "../Images/used.png" from OEBPS/Text/ resolves to OEBPS/Images/used.png
    let pic = &content.chapters[2].html;
    assert!(pic.contains("<img src=\"wpb-img:///img/0\" alt=\"Used\"/>"), "{pic}");
    assert_eq!(content.assets.len(), 1);
    assert_eq!(content.assets[0].path, "OEBPS/Images/used.png");
}
