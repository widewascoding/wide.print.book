//! wide.print.book.cli — CLI and JSON-RPC host for the wide.print.book EPUB toolkit.

use std::io::{BufRead, BufReader, Write};
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};

use clap::{Args, Parser, Subcommand};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};

use wide_print_book_core::content::preview_content;
use wide_print_book_core::epub::Epub;
use wide_print_book_core::fix::apply_fixes;
use wide_print_book_core::inspect::{analyze, fmt_bytes, format_inspect, format_validate, validate_with_report};
use wide_print_book_core::meta::{set_meta, MetaEdit};
use wide_print_book_core::paged::{resolve, LayoutOptions, TRIM_SIZES};
use wide_print_book_core::pdf_import::{format_summary as format_import_summary, import_pdf, PdfImportOptions};
use wide_print_book_core::pdf_print::{format_render as format_pdf_render, parse_page_list, pdf_info, render_pdf_pages, DEFAULT_DPI};
use wide_print_book_core::print::{build_print_html, export_pdf};
use wide_print_book_core::reformat::{reformat_epub, reformat_file};
use wide_print_book_core::spell::{format_spellcheck, spellcheck, spellcheck_tsv};
use wide_print_book_core::toc::rebuild_toc;

#[derive(Parser)]
#[command(name = "wide.print.book.cli", version, about = "wide.print.book — inspect, spell-check, reflow to A5 and print EPUBs you own")]
struct Cli {
    #[command(subcommand)]
    cmd: Cmd,
}

#[derive(Args, Clone, Default)]
struct LayoutArgs {
    /// Trim size preset or WxH (mm; "6x9" = inches). Default A5.
    #[arg(long)]
    size: Option<String>,
    /// Binding-side margin (e.g. 18mm, 1.5cm, 0.7in)
    #[arg(long)]
    inside: Option<String>,
    #[arg(long)]
    outside: Option<String>,
    #[arg(long)]
    top: Option<String>,
    #[arg(long)]
    bottom: Option<String>,
    /// Adds bleed to page size and to all four margins
    #[arg(long)]
    bleed: Option<String>,
    #[arg(long = "font-size")]
    font_size: Option<f64>,
    #[arg(long = "line-height")]
    line_height: Option<f64>,
    #[arg(long)]
    font: Option<String>,
    /// justify | left
    #[arg(long)]
    align: Option<String>,
    /// Selector that starts a new page; "" disables forced breaks
    #[arg(long)]
    chapters: Option<String>,
    /// Do not indent the first line of consecutive paragraphs (justified text)
    #[arg(long = "no-indent")]
    no_indent: bool,
}

impl LayoutArgs {
    fn to_options(&self) -> LayoutOptions {
        LayoutOptions {
            size: self.size.clone(),
            inside: self.inside.clone(),
            outside: self.outside.clone(),
            top: self.top.clone(),
            bottom: self.bottom.clone(),
            bleed: self.bleed.clone(),
            font_size: self.font_size,
            line_height: self.line_height,
            font: self.font.clone(),
            align: self.align.clone(),
            chapters: self.chapters.clone(),
            indent: if self.no_indent { Some(false) } else { None },
        }
    }
}

#[derive(Subcommand)]
enum Cmd {
    /// Structure report: metadata, spine, word count, broken refs, warnings
    Inspect {
        book: PathBuf,
        #[arg(long)]
        json: bool,
    },
    /// Integrity checks (mimetype, manifest, spine, links, TOC)
    Validate { book: PathBuf },
    /// Word-by-word check against the bundled dictionary
    Spellcheck {
        book: PathBuf,
        #[arg(short, long)]
        out: Option<PathBuf>,
        /// File with words to ignore, one per line
        #[arg(long)]
        ignore: Option<PathBuf>,
        #[arg(long)]
        min: Option<usize>,
        #[arg(long, default_value_t = 30)]
        top: usize,
    },
    /// Inject an A5 (or custom trim) page-layout stylesheet
    Reformat {
        book: PathBuf,
        #[arg(short, long)]
        out: Option<PathBuf>,
        #[command(flatten)]
        layout: LayoutArgs,
    },
    /// Build a single print HTML with A5 page rules, then render to PDF if a browser is installed
    Pdf {
        book: PathBuf,
        #[arg(short, long)]
        out: Option<PathBuf>,
        #[arg(long)]
        keep_html: bool,
        #[arg(long)]
        no_pdf: bool,
        #[command(flatten)]
        layout: LayoutArgs,
    },
    /// Process several EPUBs at once (files or folders): reformat, print HTML and/or PDF
    Batch {
        /// EPUB files, or folders scanned (non-recursively) for *.epub
        #[arg(required = true)]
        inputs: Vec<PathBuf>,
        /// Folder for the generated files (created if missing)
        #[arg(long)]
        out: PathBuf,
        /// Write <name>-<size>.epub with the layout stylesheet injected (default when no format flag is given)
        #[arg(long)]
        reformat: bool,
        /// Write <name>-print.html + <name>-assets/ (default when no format flag is given)
        #[arg(long = "print-html")]
        print_html: bool,
        /// Render <name>-print.pdf with headless Chrome/Edge (print HTML is kept)
        #[arg(long)]
        pdf: bool,
        #[command(flatten)]
        layout: LayoutArgs,
    },
    /// Turn a PDF into a reflowable EPUB copy (text layer; scanned pages keep their image; no OCR)
    ImportPdf {
        input: PathBuf,
        /// Output EPUB (default: <name>-imported.epub next to the PDF)
        #[arg(short, long)]
        out: Option<PathBuf>,
        #[arg(long)]
        title: Option<String>,
        #[arg(long)]
        author: Option<String>,
        #[arg(long)]
        language: Option<String>,
        #[arg(long)]
        json: bool,
    },
    /// Render PDF pages to PNG pictures (the "print the PDF as it is" path; the PDF is only read)
    PdfRender {
        input: PathBuf,
        /// Folder for the page pictures: page-0001.png, page-0002.png, …
        #[arg(short, long)]
        out: PathBuf,
        /// Pages to render, e.g. "1-3, 5" (default: every page)
        #[arg(long)]
        pages: Option<String>,
        #[arg(long)]
        dpi: Option<u32>,
        #[arg(long)]
        json: bool,
    },
    /// Run the JSON-RPC host for the desktop shell (prints WPB_READY {"port":N} on stdout)
    Serve {
        #[arg(long, default_value = "")]
        token: String,
    },
    /// List built-in trim sizes
    Sizes,
}

/// True when `output` names the same file as `input` (whether or not `output` exists yet).
fn same_output(input: &Path, output: &Path) -> bool {
    let Ok(a) = std::fs::canonicalize(input) else { return false };
    if let Ok(b) = std::fs::canonicalize(output) {
        return a == b;
    }
    let parent = output.parent().filter(|p| !p.as_os_str().is_empty()).unwrap_or_else(|| Path::new("."));
    match (std::fs::canonicalize(parent).ok(), output.file_name()) {
        (Some(dir), Some(name)) => a == dir.join(name),
        _ => false,
    }
}

/// Batch mode: process every input (one bad file never stops the run) and report a summary.
fn run_batch(inputs: &[PathBuf], out_dir: &Path, do_reformat: bool, do_html: bool, do_pdf: bool, layout: &LayoutArgs) -> Result<i32, String> {
    let opts = layout.to_options();
    let spec = resolve(&opts)?;
    let size_tag = spec.size_name.replace(|c: char| !(c.is_ascii_alphanumeric() || c == '.' || c == '-'), "");
    std::fs::create_dir_all(out_dir).map_err(|e| format!("Cannot create {}: {e}", out_dir.display()))?;

    let mut files: Vec<PathBuf> = Vec::new();
    for input in inputs {
        if input.is_dir() {
            let mut found: Vec<PathBuf> = std::fs::read_dir(input)
                .map_err(|e| format!("Cannot read folder {}: {e}", input.display()))?
                .filter_map(|e| e.ok().map(|e| e.path()))
                .filter(|p| p.is_file() && p.extension().map(|x| x.eq_ignore_ascii_case("epub")).unwrap_or(false))
                .collect();
            found.sort();
            if found.is_empty() {
                eprintln!("warning: no .epub files in {}", input.display());
            }
            files.extend(found);
        } else if input.is_file() {
            files.push(input.clone());
        } else {
            eprintln!("warning: {} does not exist — skipped", input.display());
        }
    }
    if files.is_empty() {
        return Err("no input EPUB files were found".into());
    }

    let (mut ok, mut failed) = (0usize, 0usize);
    for (i, file) in files.iter().enumerate() {
        let stem = file.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "book".into());
        println!("[{}/{}] {}", i + 1, files.len(), file.display());
        let failed_before = failed;
        let mut epub = match Epub::read(file) {
            Ok(e) => e,
            Err(e) => {
                println!("  FAILED   {e}");
                failed += 1;
                continue;
            }
        };
        if do_reformat {
            let out = out_dir.join(format!("{stem}-{size_tag}.epub"));
            if same_output(file, &out) {
                println!("  EPUB     FAILED: the output path equals the input file");
                failed += 1;
            } else {
                match reformat_epub(&mut epub, &opts) {
                    Ok(res) => match epub.save(&out) {
                        Ok(bytes) => println!("  EPUB     {} ({}, style injected into {} spine document(s))", out.display(), fmt_bytes(bytes as u64), res.touched),
                        Err(e) => {
                            println!("  EPUB     FAILED: {e}");
                            failed += 1;
                        }
                    },
                    Err(e) => {
                        println!("  EPUB     FAILED: {e}");
                        failed += 1;
                    }
                }
            }
        }
        if do_pdf {
            let out = out_dir.join(format!("{stem}-print.pdf"));
            match export_pdf(&epub, out_dir, &out, &opts, None) {
                Ok(outcome) => {
                    match &outcome.pdf_path {
                        Some(pdf) => println!(
                            "  PDF      {} ({}, rendered by {})",
                            pdf,
                            fmt_bytes(std::fs::metadata(pdf).map(|m| m.len()).unwrap_or(0)),
                            outcome.browser.clone().unwrap_or_default()
                        ),
                        None => println!(
                            "  PDF      not rendered: {} — print HTML kept",
                            outcome.error.clone().unwrap_or_else(|| "PDF rendering failed".into())
                        ),
                    }
                    println!("  HTML     {} ({} chapter(s), {} asset(s))", outcome.build.html_path, outcome.build.sections, outcome.build.assets.len());
                }
                Err(e) => {
                    println!("  PDF      FAILED: {e}");
                    failed += 1;
                }
            }
        } else if do_html {
            match build_print_html(&epub, out_dir, &opts, None) {
                Ok(b) => println!("  HTML     {} ({} chapter(s), {} asset(s))", b.html_path, b.sections, b.assets.len()),
                Err(e) => {
                    println!("  HTML     FAILED: {e}");
                    failed += 1;
                }
            }
        }
        if failed == failed_before {
            ok += 1;
        }
    }
    println!("\nBatch finished: {} file(s) — {} ok, {} with errors → {}", files.len(), ok, failed, out_dir.display());
    Ok(if failed > 0 { 1 } else { 0 })
}

fn main() {
    let cli = Cli::parse();
    let code = match run(cli) {
        Ok(code) => code,
        Err(e) => {
            eprintln!("error: {e}");
            1
        }
    };
    std::process::exit(code);
}

fn read_ignore(path: Option<&PathBuf>) -> Result<Vec<String>, String> {
    match path {
        None => Ok(Vec::new()),
        Some(p) => {
            let text = std::fs::read_to_string(p).map_err(|e| format!("Cannot read {}: {e}", p.display()))?;
            Ok(text.lines().map(|l| l.trim().to_string()).filter(|l| !l.is_empty() && !l.starts_with('#')).collect())
        }
    }
}

fn run(cli: Cli) -> Result<i32, String> {
    match cli.cmd {
        Cmd::Sizes => {
            for (k, w, h) in TRIM_SIZES {
                println!("{:<14} {} x {} mm   ({:.2} x {:.2} in)", k, w, h, w / 25.4, h / 25.4);
            }
            Ok(0)
        }
        Cmd::Inspect { book, json: as_json } => {
            let epub = Epub::read(&book)?;
            let r = analyze(&epub);
            if as_json {
                println!("{}", serde_json::to_string_pretty(&r).map_err(|e| e.to_string())?);
            } else {
                println!("{}", format_inspect(&r));
            }
            Ok(0)
        }
        Cmd::Validate { book } => {
            let epub = Epub::read(&book)?;
            let v = validate_with_report(&epub, &analyze(&epub));
            println!("{}", format_validate(&v));
            Ok(if v.ok { 0 } else { 2 })
        }
        Cmd::Spellcheck { book, out, ignore, min, top } => {
            let epub = Epub::read(&book)?;
            let ignore_words = read_ignore(ignore.as_ref())?;
            let result = spellcheck(&epub, &ignore_words, min.unwrap_or(1));
            println!("{}", format_spellcheck(&result, top));
            if let Some(p) = out {
                std::fs::write(&p, spellcheck_tsv(&result)).map_err(|e| format!("Cannot write {}: {e}", p.display()))?;
                println!("\nFull list written to {}", p.display());
            }
            Ok(0)
        }
        Cmd::Reformat { book, out, layout } => {
            let epub = Epub::read(&book)?;
            let report = analyze(&epub);
            let opts = layout.to_options();
            let size_tag = opts.size.clone().unwrap_or_else(|| "A5".into()).replace(|c: char| !(c.is_ascii_alphanumeric() || c == '.' || c == '-'), "");
            let out = out.unwrap_or_else(|| {
                let stem = book.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "book".into());
                book.with_file_name(format!("{stem}-{size_tag}.epub"))
            });
            if let (Ok(a), Ok(b)) = (std::fs::canonicalize(&book), std::fs::canonicalize(&out)) {
                if a == b {
                    return Err("output path must differ from the input file".into());
                }
            }
            let (res, bytes) = reformat_file(&book, &out, &opts)?;
            let s = &res.spec;
            println!(
                "Reformatted to {} ({} x {} mm{})",
                s.size_name,
                s.w,
                s.h,
                if s.bleed > 0.0 { format!(" + {} mm bleed", s.bleed) } else { String::new() }
            );
            println!("  type      {}pt / {} line-height, {}, {}", s.font_size, s.line_height, s.align, s.font);
            println!(
                "  margins   inside {}mm · outside {}mm · top {}mm · bottom {}mm{}",
                s.inside,
                s.outside,
                s.top,
                s.bottom,
                if s.bleed > 0.0 { format!(" · bleed {}mm", s.bleed) } else { String::new() }
            );
            println!("  chapter   {}", if s.chapters.is_empty() { "no forced page breaks".to_string() } else { format!("page break before <{}>", s.chapters) });
            println!("  injected  {} of {} spine document(s) → {}", res.touched, report.spine_count, res.css_path);
            if !res.skipped.is_empty() {
                println!("  skipped   {}: {}", res.skipped.len(), res.skipped.iter().take(5).cloned().collect::<Vec<_>>().join("; "));
            }
            if report.total_words == 0 {
                println!("  note      this book has no text layer (image-only); only the page rules were applied.");
            }
            println!("  written   {} ({})", out.display(), fmt_bytes(bytes as u64));
            Ok(0)
        }
        Cmd::Pdf { book, out, keep_html, no_pdf, layout } => {
            let epub = Epub::read(&book)?;
            let opts = layout.to_options();
            let stem = book.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "book".into());
            let out = out.unwrap_or_else(|| book.with_file_name(format!("{stem}-print.pdf")));
            let out = if out.is_absolute() { out } else { std::env::current_dir().map_err(|e| e.to_string())?.join(out) };
            let out_dir = out.parent().map(|p| p.to_path_buf()).unwrap_or_else(|| PathBuf::from("."));
            let pdf_outcome = export_pdf(&epub, &out_dir, &out, &opts, None)?;
            let built = &pdf_outcome.build;
            println!(
                "Print HTML: {}  ({} chapter(s), {} asset(s), trim {} {}x{}mm)",
                built.html_path, built.sections, built.assets.len(), built.spec.size_name, built.spec.w, built.spec.h
            );
            for w in built.warnings.iter().take(5) {
                println!("  note: {w}");
            }
            if no_pdf {
                println!("(--no-pdf given; HTML kept)");
                return Ok(0);
            }
            let cleanup = |keep: bool| {
                if !keep {
                    let _ = std::fs::remove_dir_all(&built.assets_dir);
                    let _ = std::fs::remove_file(&built.html_path);
                }
            };
            if let Some(pdf) = &pdf_outcome.pdf_path {
                println!("PDF written: {} ({}) using {}", pdf, fmt_bytes(std::fs::metadata(pdf).map(|m| m.len()).unwrap_or(0)), pdf_outcome.browser.clone().unwrap_or_default());
                cleanup(keep_html);
                if keep_html {
                    println!("Kept print HTML: {}", built.html_path);
                }
                Ok(0)
            } else {
                println!("{}", pdf_outcome.error.unwrap_or_else(|| "PDF rendering failed.".into()));
                println!("Open this file in Chrome or Edge and choose Print → Save as PDF (page size follows the CSS: {}):", built.spec.size_name);
                println!("  {}", built.html_path);
                println!("Or set CHROME_PATH to your browser executable and run the command again.");
                Ok(0)
            }
        }
        Cmd::Batch { inputs, out, reformat, print_html, pdf, layout } => {
            // With no format flag: reformat + print HTML (PDF only when asked for).
            let any = reformat || print_html || pdf;
            let do_reformat = reformat || !any;
            let do_html = print_html || !any;
            run_batch(&inputs, &out, do_reformat, do_html, pdf, &layout)
        }
        Cmd::ImportPdf { input, out, title, author, language, json: as_json } => {
            let stem = input.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "book".into());
            let out = out.unwrap_or_else(|| input.with_file_name(format!("{stem}-imported.epub")));
            let opts = PdfImportOptions { title, author, language };
            let summary = import_pdf(&input, &out, &opts)?;
            if as_json {
                println!("{}", serde_json::to_string_pretty(&summary).map_err(|e| e.to_string())?);
            } else {
                print!("{}", format_import_summary(&summary));
            }
            Ok(0)
        }
        Cmd::PdfRender { input, out, pages, dpi, json: as_json } => {
            let wanted = match &pages {
                Some(text) => parse_page_list(text, pdf_info(&input)?.pages)?,
                None => Vec::new(),
            };
            let result = render_pdf_pages(&input, &wanted, &out, dpi.unwrap_or(DEFAULT_DPI))?;
            if as_json {
                println!("{}", serde_json::to_string_pretty(&result).map_err(|e| e.to_string())?);
            } else {
                print!("{}", format_pdf_render(&result));
            }
            Ok(0)
        }
        Cmd::Serve { token } => serve(&token),
    }
}

// ---- JSON-RPC host --------------------------------------------------------

#[derive(Deserialize)]
struct Request {
    #[serde(default)]
    id: Value,
    method: String,
    #[serde(default)]
    params: Value,
}

#[derive(Serialize, Clone)]
struct RpcError {
    code: i64,
    message: String,
}

struct Host {
    book_path: Option<PathBuf>,
}

impl Host {
    fn book(&self) -> Result<Epub, RpcError> {
        let p = self.book_path.as_ref().ok_or(RpcError { code: -32002, message: "no book is open".into() })?;
        Epub::read(p).map_err(|e| RpcError { code: -32001, message: e })
    }

    /// Save the edited book to a new file (never over the open book) and return (path, bytes).
    fn save_copy(&self, epub: &Epub, output: &str) -> Result<(String, usize), RpcError> {
        let book_path = self.book_path.as_ref().ok_or(RpcError { code: -32002, message: "no book is open".into() })?;
        let out = Path::new(output);
        if same_output(book_path, out) {
            return Err(RpcError { code: -32602, message: "output path must differ from the open book — the original stays untouched".into() });
        }
        let bytes = epub.save(out).map_err(|e| RpcError { code: -32000, message: e })?;
        Ok((output.to_string(), bytes))
    }

    fn dispatch(&mut self, method: &str, params: Value) -> Result<Value, RpcError> {
        let internal = |e: String| RpcError { code: -32000, message: e };
        match method {
            "app.ping" => Ok(json!({"pong": true, "version": env!("CARGO_PKG_VERSION")})),
            "book.open" => {
                let path = params.get("path").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "book.open needs params.path".into() })?;
                let p = PathBuf::from(path);
                let epub = Epub::read(&p).map_err(|e| RpcError { code: -32001, message: e })?;
                let report = analyze(&epub);
                let validation = validate_with_report(&epub, &report);
                self.book_path = Some(p);
                let text = format_inspect(&report);
                Ok(json!({
                    "report": report,
                    "text": text,
                    "validation": validation,
                    "validation_text": format_validate(&validation),
                }))
            }
            "book.validate" => {
                let epub = self.book()?;
                let report = analyze(&epub);
                let validation = validate_with_report(&epub, &report);
                let text = format_validate(&validation);
                Ok(json!({"validation": validation, "text": text}))
            }
            "book.content" => {
                // Simplified reading content for the viewer tab and the built-in printer.
                let epub = self.book()?;
                serde_json::to_value(preview_content(&epub)).map_err(|e| internal(e.to_string()))
            }
            "layout.resolve" => {
                // Resolve layout options (trim preset / custom size, margins, type) to millimetres.
                let opts: LayoutOptions = serde_json::from_value(params).map_err(|e| RpcError { code: -32602, message: format!("bad layout options: {e}") })?;
                let spec = resolve(&opts).map_err(|e| RpcError { code: -32602, message: e })?;
                serde_json::to_value(spec).map_err(|e| internal(e.to_string()))
            }
            "spell.check" => {
                let epub = self.book()?;
                let ignore: Vec<String> = params
                    .get("ignore")
                    .and_then(|v| v.as_array())
                    .map(|a| a.iter().filter_map(|x| x.as_str().map(|s| s.to_string())).collect())
                    .unwrap_or_default();
                let min = params.get("min").and_then(|v| v.as_u64()).unwrap_or(1) as usize;
                let result = spellcheck(&epub, &ignore, min);
                let text = format_spellcheck(&result, 30);
                Ok(json!({"result": result, "text": text}))
            }
            "spell.export" => {
                let output = params.get("output").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "spell.export needs params.output".into() })?;
                let book_path = self.book_path.clone().ok_or(RpcError { code: -32002, message: "no book is open".into() })?;
                if same_output(&book_path, Path::new(output)) {
                    return Err(RpcError { code: -32602, message: "output path must differ from the open book — the original stays untouched".into() });
                }
                let epub = self.book()?;
                let ignore: Vec<String> = params
                    .get("ignore")
                    .and_then(|v| v.as_array())
                    .map(|a| a.iter().filter_map(|x| x.as_str().map(|s| s.to_string())).collect())
                    .unwrap_or_default();
                let min = params.get("min").and_then(|v| v.as_u64()).unwrap_or(1) as usize;
                let result = spellcheck(&epub, &ignore, min);
                std::fs::write(output, spellcheck_tsv(&result)).map_err(|e| internal(format!("Cannot write {output}: {e}")))?;
                Ok(json!({"output": output, "unknown_unique": result.summary.unknown_unique}))
            }
            "book.reformat" => {
                let output = params.get("output").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "book.reformat needs params.output".into() })?;
                let opts: LayoutOptions = serde_json::from_value(params.clone()).map_err(|e| RpcError { code: -32602, message: format!("bad layout options: {e}") })?;
                let book_path = self.book_path.clone().ok_or(RpcError { code: -32002, message: "no book is open".into() })?;
                if same_output(&book_path, Path::new(output)) {
                    return Err(RpcError { code: -32602, message: "output path must differ from the open book — the original stays untouched".into() });
                }
                let (res, bytes) = reformat_file(&book_path, Path::new(output), &opts).map_err(internal)?;
                Ok(json!({
                    "output": output,
                    "bytes": bytes,
                    "spec": res.spec,
                    "css_path": res.css_path,
                    "touched": res.touched,
                    "skipped": res.skipped,
                }))
            }
            "book.fixSpell" => {
                // Save a corrected copy: word-level replacements in the text of every spine document.
                let output = params.get("output").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "book.fixSpell needs params.output".into() })?;
                let fixes: Vec<(String, String)> = params
                    .get("fixes")
                    .and_then(|v| v.as_array())
                    .map(|a| {
                        a.iter()
                            .filter_map(|f| Some((f.get("from")?.as_str()?.to_string(), f.get("to")?.as_str()?.to_string())))
                            .collect()
                    })
                    .unwrap_or_default();
                let mut epub = self.book()?;
                let res = apply_fixes(&mut epub, &fixes).map_err(|e| RpcError { code: -32602, message: e })?;
                let (output, bytes) = self.save_copy(&epub, output)?;
                Ok(json!({"output": output, "bytes": bytes, "replacements": res.replacements, "docs": res.docs}))
            }
            "book.setMeta" => {
                // Save a copy with edited Dublin Core metadata. params.meta: {title?, creator?, …}
                let output = params.get("output").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "book.setMeta needs params.output".into() })?;
                let edit: MetaEdit = serde_json::from_value(params.get("meta").cloned().unwrap_or(Value::Null))
                    .map_err(|e| RpcError { code: -32602, message: format!("bad metadata fields: {e}") })?;
                if edit == MetaEdit::default() {
                    return Err(RpcError { code: -32602, message: "no metadata fields were given".into() });
                }
                let mut epub = self.book()?;
                epub.opf = set_meta(&epub.opf, &edit);
                let (output, bytes) = self.save_copy(&epub, output)?;
                Ok(json!({"output": output, "bytes": bytes, "meta": epub.meta()}))
            }
            "book.rebuildToc" => {
                // Regenerate the EPUB 3 nav document from spine headings and save a copy.
                let output = params.get("output").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "book.rebuildToc needs params.output".into() })?;
                let max_level = params.get("max_level").and_then(|v| v.as_u64()).unwrap_or(3).clamp(1, 6) as u8;
                let mut epub = self.book()?;
                let res = rebuild_toc(&mut epub, max_level).map_err(|e| RpcError { code: -32602, message: e })?;
                let (output, bytes) = self.save_copy(&epub, output)?;
                Ok(json!({
                    "output": output,
                    "bytes": bytes,
                    "nav_path": res.nav_path,
                    "entries": res.entries,
                    "updated_docs": res.updated_docs,
                    "title": res.title,
                }))
            }
            "print.html" => {
                let epub = self.book()?;
                let output_dir = params.get("output_dir").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "print.html needs params.output_dir".into() })?;
                let opts: LayoutOptions = serde_json::from_value(params.clone()).map_err(|e| RpcError { code: -32602, message: format!("bad layout options: {e}") })?;
                let slug = params.get("slug").and_then(|v| v.as_str());
                let built = build_print_html(&epub, Path::new(output_dir), &opts, slug).map_err(internal)?;
                Ok(serde_json::to_value(built).map_err(|e| internal(e.to_string()))?)
            }
            "print.pdf" => {
                let epub = self.book()?;
                let output = params.get("output").and_then(|v| v.as_str()).ok_or(RpcError { code: -32602, message: "print.pdf needs params.output".into() })?;
                let opts: LayoutOptions = serde_json::from_value(params.clone()).map_err(|e| RpcError { code: -32602, message: format!("bad layout options: {e}") })?;
                let keep_html = params.get("keep_html").and_then(|v| v.as_bool()).unwrap_or(false);
                let slug = params.get("slug").and_then(|v| v.as_str());
                let out_path = PathBuf::from(output);
                let out_dir = out_path.parent().map(|p| p.to_path_buf()).unwrap_or_else(|| PathBuf::from("."));
                let outcome = export_pdf(&epub, &out_dir, &out_path, &opts, slug).map_err(internal)?;
                let pdf_bytes = outcome.pdf_path.as_ref().and_then(|p| std::fs::metadata(p).ok()).map(|m| m.len()).unwrap_or(0);
                let ok = outcome.pdf_path.is_some();
                let html_path = outcome.build.html_path.clone();
                let assets_dir = outcome.build.assets_dir.clone();
                let result = json!({
                    "ok": ok,
                    "pdf_path": outcome.pdf_path,
                    "pdf_bytes": pdf_bytes,
                    "browser": outcome.browser,
                    "error": outcome.error,
                    "html_path": html_path,
                    "assets_dir": assets_dir,
                    "sections": outcome.build.sections,
                    "assets": outcome.build.assets.len(),
                    "warnings": outcome.build.warnings,
                    "spec": outcome.build.spec,
                });
                if ok && !keep_html {
                    let _ = std::fs::remove_dir_all(&outcome.build.assets_dir);
                    let _ = std::fs::remove_file(&outcome.build.html_path);
                }
                Ok(result)
            }
            "pdf.import" => {
                // Turn a PDF into a new EPUB copy. params: {input, output, title?, author?, language?}
                let text_param = |key: &str| params.get(key).and_then(|v| v.as_str()).map(|s| s.to_string());
                let input = text_param("input").filter(|s| !s.is_empty()).ok_or(RpcError { code: -32602, message: "pdf.import needs params.input".into() })?;
                let output = text_param("output").filter(|s| !s.is_empty()).ok_or(RpcError { code: -32602, message: "pdf.import needs params.output".into() })?;
                if let Some(book) = &self.book_path {
                    if same_output(book, Path::new(&output)) {
                        return Err(RpcError { code: -32602, message: "output path must differ from the open book — it stays untouched".into() });
                    }
                }
                let opts = PdfImportOptions { title: text_param("title"), author: text_param("author"), language: text_param("language") };
                let summary = import_pdf(Path::new(&input), Path::new(&output), &opts).map_err(|e| RpcError { code: -32001, message: e })?;
                Ok(serde_json::to_value(&summary).map_err(|e| internal(e.to_string()))?)
            }
            "pdf.info" => {
                // Page count, title and page sizes of a PDF. params: {input}
                let text_param = |key: &str| params.get(key).and_then(|v| v.as_str()).map(|s| s.to_string());
                let input = text_param("input").filter(|s| !s.is_empty()).ok_or(RpcError { code: -32602, message: "pdf.info needs params.input".into() })?;
                let info = pdf_info(Path::new(&input)).map_err(|e| RpcError { code: -32001, message: e })?;
                Ok(serde_json::to_value(&info).map_err(|e| internal(e.to_string()))?)
            }
            "pdf.render" => {
                // Render PDF pages to PNG files for direct printing (no EPUB is made).
                // params: {input, out_dir, pages?: [1-based page numbers], dpi?}
                let text_param = |key: &str| params.get(key).and_then(|v| v.as_str()).map(|s| s.to_string());
                let input = text_param("input").filter(|s| !s.is_empty()).ok_or(RpcError { code: -32602, message: "pdf.render needs params.input".into() })?;
                let out_dir = text_param("out_dir").filter(|s| !s.is_empty()).ok_or(RpcError { code: -32602, message: "pdf.render needs params.out_dir".into() })?;
                let mut pages = Vec::new();
                if let Some(list) = params.get("pages").filter(|v| !v.is_null()) {
                    let items = list.as_array().ok_or(RpcError { code: -32602, message: "pdf.render params.pages must be a list of page numbers".into() })?;
                    for item in items {
                        let n = item.as_u64().filter(|&n| n >= 1).ok_or(RpcError { code: -32602, message: "pdf.render params.pages must be a list of page numbers".into() })?;
                        pages.push(n as usize);
                    }
                }
                let dpi = match params.get("dpi").filter(|v| !v.is_null()) {
                    Some(v) => v.as_u64().ok_or(RpcError { code: -32602, message: "pdf.render params.dpi must be a number".into() })? as u32,
                    None => DEFAULT_DPI,
                };
                let result = render_pdf_pages(Path::new(&input), &pages, Path::new(&out_dir), dpi).map_err(|e| RpcError { code: -32001, message: e })?;
                Ok(serde_json::to_value(&result).map_err(|e| internal(e.to_string()))?)
            }
            other => Err(RpcError { code: -32601, message: format!("unknown method \"{other}\"") }),
        }
    }
}

fn write_line(stream: &mut TcpStream, value: &Value) -> std::io::Result<()> {
    let mut bytes = serde_json::to_vec(value).unwrap_or_default();
    bytes.push(b'\n');
    stream.write_all(&bytes)?;
    stream.flush()
}

fn handle_client(stream: TcpStream, host: &mut Host, token: &str) -> std::io::Result<()> {
    let _ = stream.set_nodelay(true);
    let mut writer = stream.try_clone()?;
    let mut reader = BufReader::new(stream.try_clone()?);

    // handshake: {"token": "..."} -> {"ok": true}
    let mut line = String::new();
    if reader.read_line(&mut line)? == 0 {
        return Ok(());
    }
    let supplied = serde_json::from_str::<Value>(&line).ok().and_then(|v| v.get("token").and_then(|t| t.as_str()).map(|s| s.to_string())).unwrap_or_default();
    if !token.is_empty() && supplied != token {
        let _ = write_line(&mut writer, &json!({"ok": false, "error": "invalid token"}));
        return Ok(());
    }
    write_line(&mut writer, &json!({"ok": true}))?;

    loop {
        line.clear();
        let n = reader.read_line(&mut line)?;
        if n == 0 {
            return Ok(());
        }
        let trimmed = line.trim();
        if trimmed.is_empty() {
            continue;
        }
        let req: Request = match serde_json::from_str(trimmed) {
            Ok(r) => r,
            Err(e) => {
                let _ = write_line(&mut writer, &json!({"jsonrpc": "2.0", "id": Value::Null, "error": {"code": -32700, "message": format!("parse error: {e}")}}))?;
                continue;
            }
        };
        let reply = match host.dispatch(&req.method, req.params) {
            Ok(result) => json!({"jsonrpc": "2.0", "id": req.id, "result": result}),
            Err(err) => json!({"jsonrpc": "2.0", "id": req.id, "error": {"code": err.code, "message": err.message}}),
        };
        write_line(&mut writer, &reply)?;
    }
}

fn serve(token: &str) -> Result<i32, String> {
    let listener = TcpListener::bind("127.0.0.1:0").map_err(|e| format!("cannot bind localhost: {e}"))?;
    let port = listener.local_addr().map_err(|e| e.to_string())?.port();
    println!("WPB_READY {}", json!({"port": port, "pid": std::process::id()}));
    let _ = std::io::stdout().flush();

    let mut host = Host { book_path: None };
    for stream in listener.incoming() {
        match stream {
            Ok(s) => {
                let _ = handle_client(s, &mut host, token);
            }
            Err(_) => continue,
        }
    }
    Ok(0)
}
