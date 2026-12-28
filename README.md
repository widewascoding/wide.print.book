# wide.print.book

A Rust toolkit **and** desktop UI (Qt 6) for **reflowable, DRM-free EPUBs that you have the right to edit**
(your own manuscript, public-domain titles, or books you have written permission to print).

> Use it only on files you own or are licensed to reproduce. It is not intended for turning
> commercially published books you did not buy the rights to into print-ready copies.

| Tool | What it does |
| --- | --- |
| `wide.print.book.cli inspect` | Structure report: metadata, spine, word count, images, TOC, broken references, warnings |
| `wide.print.book.cli validate` | Pass/fail integrity checks (mimetype, manifest, spine, links, TOC, metadata) |
| `wide.print.book.cli spellcheck` | Word-by-word check of all visible text against a 370k-word dictionary, with context and counts |
| `wide.print.book.cli reformat` | Injects an **A5** (or any trim size) page-layout stylesheet into every spine document and repackages the EPUB |
| `wide.print.book.cli pdf` | Builds a single print HTML with A5 `@page` rules and renders it to PDF with headless Chrome/Edge when one is installed |
| `wide.print.book.cli import-pdf` | Turns a PDF into a reflowable EPUB **copy**: text layer → headings, paragraphs and chapters (scanned pages keep their page image as JPEG/PNG); no OCR |
| `wide.print.book.cli pdf-render` | Renders PDF pages to PNG pictures (for **printing the PDF as it is**; 300 dpi default, chosen pages only; the PDF is only read, no EPUB is made) |
| `wide.print.book.cli batch` | Processes many EPUBs (files and/or folders) in one go: reformat EPUBs, print HTML and/or PDF into one output folder |
| `wide.print.book.cli serve` | JSON-RPC host (localhost + token handshake) that the desktop shell drives |
| `wide.print.book.shell.exe` | Qt 6 Widgets app: open/drop an EPUB, **Print PDF…** (prints a PDF as it is — the host renders the pages, the print assistant sends them straight to the printer, **no EPUB is made**), **Convert PDF to EPUB…** (only when chosen: converts a PDF to an EPUB copy in the background and opens it; dropping a PDF asks first), browse the report, **read it in a paged Preview** (real images, single/two-page/scroll views, chapter menu, find in book), spell check with **quick fixes saved to a corrected copy**, **edit metadata and rebuild the table of contents into a copy**, validate, tune the page layout with **presets**, **print or save a PDF with running headers / page numbers / first-line indent**, **print assistant for double-sided jobs** (automatic or manual flip, odd/even pages, specific pages, exclusions, test sheet — shared by books and PDFs), export EPUB / print HTML / browser PDF |
| `wide.print.book.exe` | Top-level launcher — double-click it to start the app window (`portable\wide.print.book.exe` in the ready-to-run app, or in the project root for a source checkout) |

The original Node.js toolkit (`bin/`, `lib/`, `scripts/`, `package.json`) is kept in the repo for
reference; the Rust crates are a full port of it and the two produce identical reports on the sample.

## Portable app (no build needed)

`portable\` is a ready-to-run copy for 64-bit Windows: no Rust, Qt, Node or other tools have to be
installed. Copy the folder anywhere and double-click `portable\wide.print.book.exe`. It contains
the launcher, the Qt 6 shell with its runtime (Qt DLLs and plugin folders), the Rust host
`wide.print.book.cli.exe` (dictionary built in) and the sample book. A zipped copy with the same
contents (`wide.print.book-portable\`) is written to `dist\wide.print.book-portable-win64.zip`
for GitHub Releases; `tools\shell\portable.ps1` rebuilds both from a source build.

```powershell
.\portable\wide.print.book.exe                                               # start the app (double-click works too)
.\portable\wide.print.book.exe --book samples\sample-book.epub --theme light
.\portable\wide.print.book.cli.exe inspect portable\samples\sample-book.epub  # the CLI works from the same folder
```

## Build from source (optional)

Everything below is only needed to change the code or rebuild the portable folder.

```powershell
# 1. Build the Rust CLI + host
cargo build -p wide-print-book-host --release            # target\release\wide-print-book-cli.exe (fast book opening)
cargo build -p wide-print-book-host                      # target\debug\wide-print-book-cli.exe (only if you want the debug host)
cargo test -p wide-print-book-core                       # unit + integration tests

# 2. Use the CLI  (Cargo does not allow dots in binary names, so a plain cargo build writes
#    wide-print-book-cli.exe; tools\shell\build.ps1 also copies it to wide.print.book.cli.exe,
#    the name the desktop shell tries first. The shell accepts either file name.)
.\target\release\wide-print-book-cli.exe inspect samples\sample-book.epub
.\target\release\wide-print-book-cli.exe validate samples\sample-book.epub
.\target\release\wide-print-book-cli.exe spellcheck samples\sample-book.epub -o typos.tsv
.\target\release\wide-print-book-cli.exe reformat samples\sample-book.epub -o samples\sample-book-A5.epub
.\target\release\wide-print-book-cli.exe pdf samples\sample-book.epub -o samples\sample-book-A5.pdf
.\target\release\wide-print-book-cli.exe import-pdf my.pdf -o my.epub          # PDF → reflowable EPUB copy (see "import-pdf" below)
.\target\release\wide-print-book-cli.exe pdf-render my.pdf -o pages\ --pages "1-3, 5"   # PDF pages → PNG pictures for printing (see "pdf-render" below)
.\target\release\wide-print-book-cli.exe batch samples\ -o out\ --print-html   # many books at once (see "batch" below)
.\target\release\wide-print-book-cli.exe sizes

# 3. Build the desktop shell (Qt 6 + MinGW + CMake + Ninja)
powershell -ExecutionPolicy Bypass -File tools\shell\build.ps1        # build\shell\wide.print.book.shell.exe + root launcher
.\wide.print.book.exe                                                  # start from the project root (double-click works)
.\wide.print.book.exe --book samples\sample-book.epub --theme light    # arguments are forwarded to the shell

# 4. Headless UI smoke test (writes artifacts\shell\smoke-dark.png; -Cli <exe> picks another host)
powershell -ExecutionPolicy Bypass -File tools\shell\smoke.ps1 -Theme dark -ExtraShot -SmokeTabs
```

`tools\shell\build.ps1` also builds the Rust host in release mode and copies
`target\release\wide-print-book-cli.exe` to `target\release\wide.print.book.cli.exe` (pass
`-SkipHost` to skip that step) and finds Qt in `.qt\` next to the repo (or in `..\wide.video\.qt`; Qt 6.10.3 `mingw_64` + MinGW 13.1).
Pass `-QtRoot <dir>` to point elsewhere.
Use the release host for the desktop app: the debug host is roughly ten times slower at opening
a book (a 400k-word EPUB takes ~0.3 s instead of ~4 s for `book.open`).
`wide.print.book.shell.exe --help` lists the options: `--book <file>`, `--host <path>`, `--theme dark|light`,
`--smoke <png>` (plus `--smoke-tabs` for per-tab screenshots).

**Starting the app**: double-click `wide.print.book.exe`. It is a small wrapper that runs
`wide.print.book.shell.exe` next to it (the portable folder) or `build\shell\wide.print.book.shell.exe`
(a source checkout), forwards every argument, sets the working folder to its own folder and passes
back the exit code. If the shell is missing it shows a message saying so. Both `wide.print.book.exe`
and `wide.print.book.shell.exe` are GUI programs carrying the app icon (an open book, `assets\app.ico`), so
**no console (command prompt) window appears** next to the app; the Rust host `wide.print.book.cli.exe` is
started without a window as well (`CREATE_NO_WINDOW`). `--smoke` output still reaches a script
that redirects it — `tools\shell\smoke.ps1` does — but running `build\shell\wide.print.book.shell.exe --smoke …`
by hand in a terminal prints nothing there.

The bundled original demo book `samples\sample-book.epub` (3 chapters, 558 words, 2 SVG images) is
built by `node scripts/sample-book.mjs`; `npm test` still runs the legacy 42-check Node test.

## Desktop shell

```
+-- Open EPUB...  Convert PDF...  Print PDF... -------- Activity  Light theme --+
| The Lantern Keeper...      | Overview | Preview | Spell check | Validate |    |
| A. Writer                  | A5 layout & print                               |
| > Book details             |                                                 |
|                            |  (tab content — Preview after opening a book)   |
| RECENT BOOKS               |                                                 |
|   sample-book              |                                                 |
+----------------------------+-------------------------------------------------+
| Loaded sample-book.epub                                                       |
+-------------------------------------------------------------------------------+
```

The window shows as little as possible at first: the details (path, book facts, warnings) are
folded behind **Book details** and the **ACTIVITY** log appears only when the **Activity** button
in the toolbar is switched on.

- **Startup**: `wide.print.book.exe` launches `wide.print.book.shell.exe`, which locates `wide.print.book.cli.exe` (`--host`, `WPB_EXE`, next to the shell,
  `target\release\wide.print.book.cli.exe`, `target\debug\wide.print.book.cli.exe`, PATH), starts `wide.print.book.cli.exe serve --token <uuid>`,
  reads the listening port from `WPB_READY {...}` on stdout, then speaks newline-delimited
  JSON-RPC 2.0 over localhost.
- **Opening a book** (`Open EPUB…`, drag & drop, or clicking a recent book): the window stays
  responsive while the host reads the EPUB and the preview is paginated. The controls are locked
  behind a wait cursor and the status bar shows `Opening <file>…` / `Preparing pages for <file>…`;
  the host answers arrive asynchronously (`book.open`, then `book.content`) and the event loop is
  kept alive between pagination steps, so the window keeps painting and Windows does not mark it
  "Not responding". A refused file (missing, not an EPUB) is reported and the open book is left
  untouched. Long books (hundreds of thousands of words, many images) open in a few seconds, most
  of it the single Qt text-layout pass.
- **Printing a PDF directly** (`Print PDF…` in the toolbar, or *Print PDF…* in the question shown
  when a `.pdf` is dropped): prints the PDF **as it is** — nothing is converted and no EPUB is
  made. The host reads the PDF (`pdf.info`: page count, title, page sizes) and opens the same
  **Print assistant** as for books, filled with the same remembered choices: printer +
  `Properties…`, side mode (single-sided, automatic duplex, manual long/short edge), all pages /
  specific pages / odd / even / excluded pages, the sheet-by-sheet table and `Test print`. Only
  the selected pages are then rendered by the host (`pdf.render`, 300 dpi, into a temporary
  folder) while the window shows the usual busy state (`Preparing <file> for printing…`), and the
  rendered page pictures go straight to the chosen printer — one picture per sheet, on the paper
  chosen in `Properties…` (if any), with the same single / automatic-duplex / manual-duplex (flip
  prompt) flow and Activity-log lines as a book job. Each picture is **fitted and centred** by
  default, or — with the PDF-only checkbox **Fill the whole sheet (crop the page edges)** — scaled
  until it covers the whole sheet, so the parts past the paper edge are cropped: the choice for
  **borderless printing**, which needs a printer and paper size whose driver offers borderless
  (set borderless in the driver's own Printing Preferences; many inkjets allow it on A4, Letter
  and photo sizes but not on A5). With **Print only in an A5 area of the sheet (cut it out)**
  (books and PDFs) each picture instead lands in an A5 area at the top of the printer's own
  sheet, so an A4 borderless print can be cut down to a borderless A5 page — see the Print
  assistant below. The picture folder is removed again when the job is done; the
  PDF itself is only read and the open book is untouched. Bad input (missing file, not a PDF,
  damaged or password-protected PDF, page outside the PDF) is reported and nothing is printed.
- **Converting a PDF to EPUB** (`Convert PDF to EPUB…` in the toolbar, or *Convert to EPUB…* in the
  question shown when a `.pdf` is dropped): pick the PDF, then where to save the EPUB copy
  (suggested: `<name>-imported.epub` next to the PDF; a second name `<name>-pdf.epub` is offered
  when the suggestion would be the open book). The host converts it with `pdf.import` in the
  background while the window uses the same busy state as an open (`Converting <file> to EPUB…`,
  wait cursor, controls locked, event loop kept alive), writes a one-line summary and any notes
  to the Activity log (notes also appear in a box when the PDF needs them), then **opens the copy
  in the reader** like any other book. The tool never writes over the PDF or over the open book:
  choosing the PDF itself or the open book as the output is refused before the host is asked, and
  the host refuses it again on its own. Nothing is converted unless you choose this. See
  [import-pdf](#import-pdf) for what comes out and the limitations.
- **Left panel**: the title, the author and the **Recent books** list (the last 8 opened EPUBs;
  click one to reopen it, missing files are dimmed). **Book details** unfolds the file path, the
  book facts (Language / EPUB version / File size / Spine / Words / Images / Contents / mimetype,
  `OK` in green) and the host's warnings list; while it is folded the toggle shows the warning
  count when there are warnings. A freshly opened book lands on the **Preview** tab, and the
  activity log (opened books, spell checks, exports) stays hidden until **Activity** in the
  toolbar is switched on. Spell check is run from its tab or with `F5`.
- **Overview**: a **Metadata editor** form (Title, Author, Language, Publisher, Description,
  Rights; `Save metadata to copy…` calls `book.setMeta` and always writes a *new* file — only the
  fields you changed are sent, and a field you clear is removed from the copy; the open book
  keeps its original metadata), the **Table of contents** tools (`Rebuild table of contents…`
  calls `book.rebuildToc` and regenerates the EPUB 3 nav document from the headings in the spine
  up to the chosen depth, 1–6, in a *copy*), and below them the full `inspect` report text.
- **Preview**: the book itself, paginated the way it will be printed. `book.content` supplies one
  simplified chapter per spine document that shows something (scripts, styles and free-hand
  inline SVG artwork are dropped; `<img>` and SVG `<image>` references to files in the archive
  become real, centred pictures with their bytes attached in `assets`), and the Qt rich-text
  engine lays them out with the same page size,
  margins, font, leading, alignment, page-break selector and paragraph indent as the Layout tab.
  Raster images and **SVG** files (via `Qt6Svg`) are decoded and drawn in the preview, on paper
  and in the Qt PDF. The bar shows `Prev` / page number / `Next`, a one-line summary
  (`A5 · 148 × 210 mm · 11 pt / 1.5 · justified, indented · 4 pages`) and a zoom selector
  (`Fit page` default, `Fit width`, `75%`–`150%`; scroll bars appear when zoomed in). The paper is
  warm cream in the dark theme and white in the light theme. Changing any layout control updates
  the pages after a short pause. A document is kept when it has readable text in any script or a
  picture, so picture-only books (comics, photo books, a cover-only EPUB, a scanned-page EPUB)
  and non-Latin books preview and print like any other; only pages with neither are skipped, and
  an EPUB that shows nothing at all says `This book has no readable text to preview.`
  In a book with no readable text at all the pictures are the page: the text margins are dropped
  and every picture is fitted to the whole sheet (small bitmaps are enlarged, up to 4×), so comic
  and scan pages fill the page instead of sitting small inside the margins; a running header or
  page-number band stays clear when either is switched on. When a picture's proportions leave part
  of the sheet unused, the picture is centred, so the leftover strip is split between the top and
  the bottom rather than lying at the bottom only. The Print assistant's `Zoom picture-only pages by 5%`
  option draws those pictures 5% larger around the centre of the sheet when printing, trimming the outer
  edges evenly, when a little more of the page should be filled; the preview and `Save PDF…` stay as they
  are. Text books keep the layout margins for all their pictures and are never zoomed.
  - **Chapter** menu: every chapter with the page it starts on; picking one jumps there, and the
    menu follows the page you are reading.
  - **View** menu: `Single page`, `Two-page spread` (page 1 sits alone on the right; then the
    left page is always 2k and the right page 2k+1) and `Scroll` (all pages stacked in one tall
    sheet; capped at 120 pages with a notice at the bottom). Selecting a page in Scroll view
    scrolls down to it.
  - **Find in book** (`Ctrl+F`): type a word or phrase (case-insensitive); matches are counted
    across the whole book and the view jumps to the first match on or after the page being read
    (wrapping to the first match when there is none after it). `Prev match` / `Next match` (or
    Enter for the next one) step through the matches and wrap around. The label shows
    `Match i of N · page P · “snippet”`. Clearing the box resets the search. The search re-runs
    after re-pagination.
  - **Keys while the preview has focus**: `PgDn` / `PgUp` turn the page (in spread view they
    move by a whole spread), `Home` / `End` jump to the first / last page. Typing in a text
    field is never intercepted.
  - **Print settings** above the page: *Running header* (`No running header`, `Book title`,
    `Author`, `Title · Author`, or `Custom text…` typed in the neighbouring field), *Page numbers*
    (`No page numbers`, `Centered at the bottom`, `Outside corners (mirrored)` — right-hand pages
    on the right, left-hand pages on the left — or `Page x of y (centered)`), *First number*, and
    *Indent paragraph first lines* (the first line of every paragraph that follows a paragraph is
    indented 1.25 em in justified text; this checkbox also drives the reformat / print HTML /
    browser PDF layout through the `indent` key).
  - `Print…` (`Ctrl+P`) opens the **Print assistant** and prints the pages as previewed (vector
    text, scaled to the chosen paper; folio numbers keep their physical values):
    - **Printer**: the installed printers and `Properties…` (the system printer dialog for
      paper size, orientation, tray…; a page range set in it is ignored because the pages are
      chosen in the assistant). The paper size and orientation accepted in `Properties…` are what
      the job prints on (books and PDFs alike); they stay in effect for this dialog session until
      another printer is picked. The printer itself and the paper are not remembered — open
      `Properties…` again next time for a different paper. Driver-only options such as borderless
      live in the driver's own Printing Preferences (Windows *Printing preferences*); make them
      the printer's default there so every job gets them.
    - **Print only in an A5 area of the sheet (cut it out)** (books and PDFs): each page is
      printed at A5 size (148 × 210 mm; 210 × 148 mm on a landscape sheet) **at the top of the
      sheet, centred left to right** — flush with the top edge — and the rest of the sheet below
      it stays blank (87 mm on A4, plus the side bands: 31 mm on each side). The sheet is the
      printer's own paper — the paper chosen in `Properties…` is not applied while this is
      ticked — so with a driver that prints borderless on A4 (its Printing Preferences set to A4
      borderless, e.g. high quality) the job comes out full-bleed on A4 and cutting the A5 area
      out (top cut along the paper edge, then left, right and bottom) gives a borderless A5 page;
      `Fill the whole sheet` still works on top (the page then fills the A5 area with its edges
      cropped). Top placement is deliberate: a centred area left a large blank band above the
      printed page on real printouts (the driver's own top offset adds to it), while a top area
      puts the page against the top edge and keeps all the spare paper below it. Anything beyond
      the cut lines is trimmed away. Works in plain A4 mode too (the cut-out is still
      edge-to-edge), and on paper that is already A5 size or smaller nothing changes. Saved with
      the other print settings (`print/a5Area`).
    - **Zoom picture-only pages by 5% (trims the outer edges slightly)** (books only, hidden for
      PDFs): for books with no readable text (comics, photo books, scans) each printed page is
      drawn 5% larger around the centre of the sheet, so the outer edges (about 3.7 mm on each side
      and 5.3 mm top and bottom of an A5 page) are trimmed evenly and a little more of the sheet is
      filled. Nothing is re-flowed (same pages, same chapter starts) and text books are never
      zoomed. Only the printed pages change — the preview and `Save PDF…` stay as they are. Saved
      with the other print settings (`print/pictureZoom`); a choice made when it lived on the
      Layout tab (`layout/pictureZoom`) is carried over once.
    - **Double-sided printing**: `Single-sided`; `Double-sided — automatic`, where the printer
      turns the sheet itself in one job (the driver must support long-edge duplex, otherwise
      the pages simply come out single-sided); `Double-sided — manual, long edge` (like a book
      page) and `Double-sided — manual, short edge` (like a notepad), which print in two
      passes: the fronts first, then a prompt describes how to take out the sheets, flip them
      and press Continue, then the backs print. Cancelling that prompt leaves the backs
      unprinted — print them afterwards with single-sided + `Only print: Even pages`.
    - **Pages to print**: `All pages (1-N)` or `Specific pages:` (`1-3, 5, 8-` — commas,
      spaces or semicolons separate entries, `8-` runs to the last page), `Only print:` `All
      pages` / `Odd pages only` / `Even pages only`, and `Exclude pages:` (same syntax,
      removed last). Numbers are the preview's page numbers counted from 1, independent of the
      printed folio values. So odd pages = fronts, even pages = backs when page 1 is a front
      side. Bad or out-of-range entries (page 0, `3-1`, a page past the end, `abc`, or a
      filter that leaves nothing) are explained under the boxes and `Print…` stays disabled.
    - The **sheet table** (`Sheet` / `Front side` / `Back side`) shows what lands on each side
      of every sheet before anything is printed: pages are paired in the order of the selected
      run (1st with 2nd, 3rd with 4th, …), single-sided sheets show `—` as back side and an odd
      page count leaves the last back side `(blank — back left empty)`. The line below the boxes
      summarises the job, e.g. `3 of 4 pages · double-sided manual, long edge, like a book
      page: 2 sheets · fronts 1, 3 · backs 2 (1 back side stays blank)`.
    - `Test print` sends the built-in **test sheet** to the chosen printer with the chosen side
      mode: side A marks the front and names its corners; side B tells you whether the flip
      came out right — the text must read upright, `B · top left` sits behind `A · top right`
      when flipping like a book page (long edge) or behind `A · bottom left` when flipping like
      a notepad (short edge); upside-down text means the other flip was needed. Automatic
      duplex sends sides A+B as one job, single-sided sends side A only, manual modes print the
      front, prompt for the flip, then print the back. Thumbnails of both sides sit next to the
      sheet table.
    - `Print…` runs the job (two passes for manual modes, with the flip prompt in between) and
      writes each pass to the Activity log. Selections can be printed again with different
      paper; nothing is written to the book.
    - The dialog opens no taller than the screen allows. When the screen is short (a small
      laptop display, or Windows display scaling above 100 %) the options scroll inside the
      dialog while `Test print`, `Cancel` and `Print…` stay pinned at the bottom, so they can
      always be reached.
  - `Save PDF…` writes the same pages straight to a PDF at the trim size (plus bleed) with Qt's
    own print engine — no browser needed. Body text is vector; the pictures shown in the preview
    (bitmaps and SVG artwork) are embedded as high-resolution images too.
- **Spell check**: runs `spell.check`; table lists word, count, `Cap` note (every occurrence
  capitalised — usually a proper noun) and the first context. `Ignore selected word` re-runs the
  check without it and remembers the word in the settings (one ignore list for all books);
  `Clear ignore list` restores it; `Export TSV…` writes the full list.
  - **Quick fix** group: select a word, type its correction and press `Add fix` (empty or
    unchanged corrections are refused; queuing the same word again replaces its correction).
    `Save corrected copy…` sends the queue to `book.fixSpell`, which applies word-level
    replacements to the text of every spine document and writes a **new** EPUB — the open book
    is never modified, and choosing its own path is refused. The label reports how many
    replacements landed in how many documents. Corrected words leave the table and stay hidden
    if you run the check again (the open book still contains them); `Clear fixes` drops an
    unsaved queue. Reopen the corrected copy to keep working on it.
- **Validate**: PASS / WARN / FAIL table for the ten integrity checks.
- **A5 layout & print**: **Layout preset** menu with five recipes:
  `A5 paperback (default)` — 148 × 210 mm, 18/15/18/20 mm, 11 pt, 1.5, justified, indented,
  chapter break before `h1`; `Large print A5` — same trim, 15 pt, 1.6; `Pocket A6` — 105 × 148 mm,
  14/11/14/16 mm, 9.5 pt, 1.45; `Trade paperback 6 × 9 in` — 152.4 × 228.6 mm, 19/16/18/20 mm,
  11 pt, 1.5; `Manuscript (Letter, double-spaced)` — Letter, 25.4 mm on all sides, 12 pt, 2.0,
  left aligned, Times New Roman. Choosing a preset fills every control below; editing any of
  them switches the menu to `Custom (your own values)`. The controls are trim preset (A3…Letter,
  or Custom width/height), font size, line height, alignment, font family, page-break selector
  and mirrored margins (inside/outside/top/bottom/bleed) with a live one-line summary, then:
  - `Reformat & Save EPUB…` → `book.reformat` (original never overwritten)
  - `Build print HTML…` → `print.html` (folder picker; writes `<slug>-print.html` + `<slug>-assets/`)
  - `Export PDF via browser…` → `print.pdf` (renders the book's own stylesheet and artwork with
    headless Chrome/Edge); if no browser is installed the print HTML is kept and the button offers
    to open it for *Print → Save as PDF*. For a PDF without a browser and with headers/folios,
    use `Save PDF…` on the Preview tab instead.
- **Drag & drop** an `.epub` onto the window to open it. Dropping a `.pdf` **asks first**: a small
  question offers `Print PDF…` (the direct print above), `Convert to EPUB…` (writes
  `<name>-imported.epub` next to the PDF and opens the copy) or `Cancel` — a dropped PDF is never
  converted on its own. Theme toggle is in the toolbar.
- **Keyboard shortcuts**: `Ctrl+O` open, `F5` spell check, `Ctrl+P` open the Print assistant,
  `Ctrl+Shift+S` save PDF, `Ctrl+F` focus *Find in book*, `Ctrl+1` … `Ctrl+5` switch tabs (Overview, Preview,
  Spell check, Validate, A5 layout & print), `PgUp` / `PgDn` / `Home` / `End` in the preview.
- **Remembered settings** (`QSettings`, stored under `Software\wide.print.book\wide.print.book` for the current user):
  the layout preset and every layout / print / view control, the zoom and view mode, the spell
  ignore list, the recent books list and the Print assistant's side mode, page selection,
  odd/even filter and excluded pages (`print/sideMode`, `print/allPages`, `print/pages`,
  `print/parity`, `print/exclude`; these are global, not per book, and the chosen printer is
  not remembered) are saved on exit and restored at the next start. On top
  of that each opened book gets its own copy of those settings (keyed by a hash of its absolute
  path), so reopening a book brings back the layout, header, page numbers, zoom and view you
  last used for *that* book; other books fall back to the global defaults. A fresh install
  starts with the A5 paperback preset, no header, no page numbers, fit page, single page, and
  single-sided printing of all pages.
  `--smoke` runs use a throw-away settings folder in the temp directory so they always start
  from the defaults and never touch your real settings.

## reformat

```
wide.print.book.cli reformat <book.epub> [-o out.epub]
  --size A5               trim size preset or WxH (see below); default A5
  --inside 18mm           binding-side margin
  --outside 15mm          outer margin
  --top 18mm
  --bottom 20mm
  --bleed 0               adds bleed to page size and to all four margins
  --font-size 11          body size in pt
  --line-height 1.5
  --font "Georgia, 'Times New Roman', serif"
  --align justify         justify | left
  --chapters h1           selector that starts a new page; "h1" by default, "" to disable
  --no-indent             do not indent the first line of consecutive paragraphs (justified text)
```

How it works: the toolkit writes `epub-toolkit-print.css` next to the OPF, registers it in the
manifest, and injects a `<link>` as the **last** element of `<head>` in every spine document so
it wins the cascade. Existing content, TOC, spine order and images are untouched, and running it
twice is idempotent.

What the generated stylesheet sets:

```css
@page { size: 148mm 210mm; margin: 18mm 15mm 20mm 18mm; }
@page :left  { margin-left: 15mm; margin-right: 18mm; }
@page :right { margin-left: 18mm; margin-right: 15mm; }
```

plus body font, size, leading, alignment, hyphenation, widows/orphans, chapter breaks before the
chosen selector, `p + p { text-indent: 1.25em; }` for justified text (unless `--no-indent`),
heading rules, and `img/svg { max-width: 100% !important; height: auto !important }`
so fixed-pixel image classes from converters shrink to the page.

Trim sizes: `A3 A4 A5 A6 B5 B6 B7 US-Trade Digest Mass-Market Royal Crown-Quarto Square-8 Letter Legal`
(all in mm). Custom values: `--size 135x216` (mm), `--size 156mmx234mm`, or `--size 6x9`
(bare numbers ≤ 20 are read as inches). `wide.print.book.cli sizes` lists the presets.

Notes

- `@page :left/:right` mirroring and `size` are honoured by print engines (browsers, PDF
  renderers) and ignored or approximated by e-reader apps, which is what you want for a
  reflowable book.
- The command works on any reflowable text book. On an image-only scan it still injects the page
  rules and tells you there is no text layer.
- It does not rewrite existing CSS files; the injected sheet overrides them. If your source CSS
  uses `!important` on body font-size or margins, check the result in your reader of choice.

## pdf

`pdf` unrolls the spine into one HTML file (`<slug>-print.html` + `<slug>-assets/`), inlining the
generated A5 CSS and referencing the book's own stylesheets and images. Chapters become
`<section class="et-chapter">` blocks that break onto a new page; the `h1` break rule is
neutralised inside them so you don't get blank pages.

- **If Chrome / Edge / Chromium / Brave is installed** (or `CHROME_PATH` is set), the file is
  rendered to PDF headlessly and the temporary HTML is removed (`--keep-html` keeps it).
- **If not**, the HTML is kept and you open it in any Chromium browser → Print → *Save as PDF*.
  Chrome picks up the CSS page size (A5) automatically. `--no-pdf` builds the HTML only.

Limitations

- Page numbers and running headers are not added by this toolkit: Chromium does not support
  `@page` margin boxes with `counter(page)`. Use the browser's own *Headers and footers* option in
  the print dialog, or add folios afterwards in a PDF tool.
- Cross-document links (`chapter2.xhtml#note`) are not rewritten for the single-file view.
- Fixed-layout EPUBs and image-only scans are not paginated; use `--no-pdf` to get the HTML for
  a quick look.
- Bleed is supported as extra page size + margins, not crop marks; add marks at the printer's
  or a PDF tool's side.

## import-pdf

```
wide.print.book.cli import-pdf <input.pdf> [-o out.epub] [--title TEXT] [--author TEXT] [--language CODE] [--json]
```

Turns a PDF into a **new, reflowable EPUB** (EPUB 3, validated by `wide.print.book.cli validate`). The PDF is
only read, never rewritten; the output defaults to `<name>-imported.epub` next to the PDF and
must differ from the input PDF. `--title`, `--author` and `--language` override what the
importer reads from the PDF's metadata (title falls back to the file name, language to `en`).
The command prints a short summary (`Imported "<title>" from N page(s)` plus chapters, headings,
paragraphs, words, page images and any notes) — or the same data as JSON with `--json`:

```
{ "output", "title", "author", "language", "pages", "text_pages", "image_pages", "empty_pages",
  "chapters", "paragraphs", "headings", "images", "words", "bytes", "warnings": [...] }
```

How it works:

- Every page's text layer is read glyph by glyph (font size, weight, position), lines are
  rebuilt from baseline, spacing and gaps, hyphenated line ends are joined across lines and
  pages, and running headers / footers / page numbers (Arabic or Roman, alone on a line) are
  removed.
- Headings are recognised from font size and fake-bold relative to the body size (same-size
  headings keep their depth); a line indented against the previous line starts a new paragraph.
  Pages are grouped into chapters under the headings; a long PDF without any headings is split
  into parts of about ten pages (`Pages 1–10`, `Pages 11–20`, …).
- Pages with no text layer but with a page-sized image keep that image as `OEBPS/images/page-NNNN.png`
  (the largest image on the page, at least 64 × 64, is re-encoded as PNG 8-bit RGB or gray; a JPEG
  stream is kept as JPEG as it is). A note is added to the summary for such pages; the navigation
  document and a chapter heading keep the page visible in the reader.
- Output: `mimetype`, `META-INF/container.xml`, `OEBPS/content.opf`, `OEBPS/nav.xhtml`,
  `OEBPS/style.css`, `OEBPS/chapter-NNNN.xhtml`, `OEBPS/images/…`; the book `identifier` is
  derived from the metadata so importing the same PDF again gives the same identifier.
- Bad input is refused with a clear message and exit code 1: missing file, a file without a
  `%PDF-` header, a truncated/damaged PDF, a blank PDF, an encrypted PDF, or a PDF with neither
  text nor extractable page images.

Limitations

- **No OCR**: a page that is only a scan has no text to read; it stays in the EPUB as a page
  image, so it cannot be reflowed, searched or spell-checked.
- **Layout is not preserved**: columns, tables, sidebars, footnotes, floating text boxes and
  vector drawings are not rebuilt; a multi-column page is read in the PDF's content-stream order
  (usually top to bottom, not left column then right column). The result is reflowable text and
  embedded page images, not a facsimile of the page.
- Fonts, colours, links, annotations, form fields and bookmarks are not carried over (the table
  of contents is rebuilt from the detected headings).
- Works best on single-column prose written in a normal (non-decorative) Latin-script font;
  non-Latin scripts and symbol fonts are handled only as far as their text layer has a
  Unicode mapping.
- Encrypted (password-protected) PDFs are refused; there is no password prompt.

## pdf-render

```
wide.print.book.cli pdf-render <input.pdf> -o <folder> [--pages "1-3, 5"] [--dpi N] [--json]
```

Renders pages of a PDF to **PNG pictures** (`<folder>/page-0001.png`, `page-0002.png`, …; the
number is the 1-based page number in the PDF). This is the "print the PDF as it is" path: the PDF
is only read, nothing is converted and **no EPUB is made**. `--pages` takes the same page list as
the Print assistant ("1-3, 5, 8-"; blank = every page), `--dpi` sets the resolution (300 by
default, 72–600). The output is one line per page with pixel size and file size, or JSON with
`--json`:

```
{ "input", "out_dir", "dpi", "pages": [{ "page", "path", "width", "height", "bytes" }], "bytes" }
```

- Rendering uses [`hayro`](https://crates.io/crates/hayro) 0.10, a pure-Rust PDF rasterizer
  (built into `wide.print.book.cli.exe`; no extra Qt module, DLL or browser is needed). Pages are drawn on a
  white background at `dpi / 72` times their PDF size; very large pages are capped (longest side
  10,000 px, 40 megapixels) so they cannot exhaust memory.
- Only the requested pages are rendered — the desktop shell renders just the pages selected in
  the Print assistant, prints the pictures fitted to the paper and centred (one per sheet), then
  deletes the temporary folder. With **Fill the whole sheet (crop the page edges)** ticked in the
  assistant, each picture is instead scaled to cover the whole sheet (edges past the paper are
  cropped) — for borderless printing when the printer's driver supports it. With **Print only in
  an A5 area of the sheet (cut it out)** the picture is drawn only inside the A5 area at the
  top-centre of the sheet (white everywhere else) and the job keeps the printer's own paper. The rendered
  pictures on disk are always full pages; fit, fill and the A5 area only decide how they are
  placed on the sheet. Page pictures are pictures: a PDF page is rasterized, so it is not
  searchable or selectable in the printout, and printing an A5 page on A4 paper enlarges it to fit
  the sheet (it stays A5 size with the A5-area option on).
- Bad input is refused with a clear message and exit code 1, before anything is written: a
  missing file, a file without a `%PDF-` header, a damaged PDF, a PDF with no pages, an encrypted
  (password-protected) PDF — there is no password prompt — or a page number outside the PDF.
- Rendering a text-heavy page takes a moment (most of it the first page); the desktop app does
  it in the background while the window keeps painting.

## batch

```
wide.print.book.cli batch <inputs...> --out <folder> [--reformat] [--print-html] [--pdf] [layout options…]
```

Processes many books in one run. Each input may be an EPUB file or a folder (scanned
non-recursively for `*.epub`). With no format flag it writes a reformatted EPUB and the print
HTML for every book; `--reformat`, `--print-html` and `--pdf` pick specific outputs. The output
folder is created if missing, and the layout options (`--size`, `--font-size`, margins, …) are the
same as for `reformat`.

- `--reformat` → `<name>-<size>.epub` (for example `sample-book-A5.epub`)
- `--print-html` → `<name>-print.html` plus `<name>-assets/` (folder per book)
- `--pdf` → `<name>-print.pdf` via headless Chrome/Edge, print HTML kept

Every book is listed with `[i/n]`, the files it produced (or the reason it failed); one bad file
never stops the run. The last line is a summary: `Batch finished: N file(s) — O ok, F with
errors → folder`. An input is never overwritten by its own output. Exit code is 0 when every
book succeeded and 1 when any book failed (or no EPUB was found at all).

## spellcheck

```
wide.print.book.cli spellcheck <book.epub> [-o report.tsv] [--ignore file] [--min N] [--top N]
```

- Text is extracted from every spine document; `<script>`, `<style>`, `<head>`, `<code>` and
  `<pre>` are skipped.
- A token is accepted if it, its apostrophe-stripped form, or every hyphen/apostrophe part is in
  the dictionary (so `grandmother's` and `well-known` pass).
- Unknown tokens are grouped case-insensitively with a count, whether every occurrence was
  capitalised (`Cap` — usually a proper noun), the first chapter they appear in and a context
  snippet.
- The bundled dictionary is `data/words.txt` (370,105 lowercase words, from
  [dwyl/english-words](https://github.com/dwyl/english-words), Unlicense), compiled into the
  binary with `include_str!`. Put names and invented words one per line in a file passed with
  `--ignore` (in the shell: *Ignore selected word*).
- The report is advisory: no automatic replacements are made by `wide.print.book.cli spellcheck`. To apply
  explicit replacements, use the desktop shell's *Spell check → Quick fix → Save corrected
  copy…* (`book.fixSpell`), which writes a new EPUB and leaves the original untouched.

## inspect / validate

`inspect` prints metadata, archive inventory, mimetype status, spine word counts, TOC size,
stylesheet list, then warnings for missing manifest files, broken local references, unreferenced
files and text-less books. `--json` gives the same data machine-readable.

`validate` returns PASS/WARN/FAIL per check and exits with code 2 if anything fails.

## JSON-RPC protocol (`wide.print.book.cli serve`)

1. Shell starts `wide.print.book.cli.exe serve --token <hex>`.
2. Host binds `127.0.0.1:0` and prints `WPB_READY {"port":N,"pid":P}` on stdout.
3. Client connects and sends `{"token":"<hex>"}` → `{"ok":true}`.
4. Then newline-delimited JSON-RPC 2.0 requests `{"id":1,"method":"…","params":{…}}`.

| Method | Params | Result |
| --- | --- | --- |
| `app.ping` | – | `{pong, version}` |
| `book.open` | `{path}` | `{report, text, validation, validation_text}` |
| `book.content` | – | `{title, author, chapters: [{path, title, html, words}], assets: [{path, mime, data}]}` — simplified reading HTML per spine document for the Preview tab / built-in printer; `<img src="wpb-img:///img/<n>">` refers to `assets[n]` (`data` is base64 of the original image, SVG included; images that cannot be read stay a text placeholder) |
| `book.validate` | – | `{validation, text}` |
| `book.fixSpell` | `{output, fixes: [{from, to}]}` | `{output, bytes, replacements, docs}` — saves a **copy** with word-level replacements in the text of every spine document |
| `book.setMeta` | `{output, meta: {title?, creator?, language?, publisher?, description?, rights?}}` | `{output, bytes, meta}` — saves a **copy** with edited Dublin Core metadata (`meta` uses the same keys as the report; a value replaces or inserts its `<dc:…>` element, `""` removes it, omitted keys stay untouched) |
| `book.rebuildToc` | `{output, max_level?}` | `{output, bytes, nav_path, entries, updated_docs, title}` — regenerates the EPUB 3 nav document from headings up to `max_level` (1–6, default 3) and saves a **copy** |
| `layout.resolve` | `{…layout}` | resolved `spec`: `{size_name, w, h, bleed, inside, outside, top, bottom, font_size, line_height, font, align, chapters, indent, …}` in millimetres; bad options → JSON-RPC error `-32602` |
| `spell.check` | `{ignore?: [word], min?}` | `{result: {summary, words}, text}` |
| `spell.export` | `{output, ignore?}` | `{output, unknown_unique}` |
| `book.reformat` | `{output, …layout}` | `{output, bytes, spec, css_path, touched, skipped}` |
| `print.html` | `{output_dir, slug?, …layout}` | `{html_path, assets_dir, assets, stylesheets, sections, warnings, slug, spec}` |
| `print.pdf` | `{output, keep_html?, slug?, …layout}` | `{ok, pdf_path, pdf_bytes, browser, error, html_path, assets_dir, sections, assets, warnings, spec}` |
| `pdf.import` | `{input, output, title?, author?, language?}` | `{output, title, author, language, pages, text_pages, image_pages, empty_pages, chapters, paragraphs, headings, images, words, bytes, warnings}` — turns a PDF into a new EPUB **copy** (the PDF is only read). `output` must differ from `input` and from the open book (`-32602`); importer failures (missing file, not a PDF, encrypted, blank…) come back as `-32001` with the user-facing message |
| `pdf.info` | `{input}` | `{input, pages, title, sizes: [[w, h], …]}` — page count, title (PDF metadata, else file name) and page sizes in PDF points of a PDF; nothing is rendered or written |
| `pdf.render` | `{input, out_dir, pages?: [1, 3, …], dpi?}` | `{input, out_dir, dpi, pages: [{page, path, width, height, bytes}], bytes}` — renders the chosen pages (1-based; omitted/empty = every page) to `out_dir/page-NNNN.png` for **direct PDF printing** (the PDF is only read, no EPUB is made); missing `input`/`out_dir` → `-32602`, missing file / not a PDF / encrypted / damaged / page outside the PDF → `-32001` |

Layout keys: `size` (preset or `WxH` mm), `inside`, `outside`, `top`, `bottom`, `bleed`
(strings like `"18mm"`), `font-size`, `line-height` (numbers), `font`, `align` (`"justify"`/`"left"`),
`chapters` (missing → `"h1"`, `""` → no forced page breaks), `indent` (boolean, default `true`;
the first-line paragraph indent in justified text). `print.pdf` only deletes the print
HTML when the PDF was rendered and `keep_html` is false.

## Project layout

```
Cargo.toml                     Rust workspace
crates/wide-print-book-core/               library: the toolkit
  src/zip.rs                   stored/deflate ZIP reader + writer (mimetype first & stored)
  src/epub.rs                  OPF/XHTML parsing helpers, stylesheet injection, Epub model
  src/text.rs                  HTML → text, word/image counting
  src/content.rs               simplified per-chapter reading HTML + image assets for the viewer (`book.content`)
  src/paged.rs                 trim sizes, length parsing, generated print stylesheet
  src/inspect.rs               inspect + validate
  src/reformat.rs              A5 / custom reformat
  src/spell.rs                 dictionary check + TSV export
  src/fix.rs                   word-level spelling fixes applied to a saved copy
  src/meta.rs                  Dublin Core metadata edits in the OPF
  src/toc.rs                   EPUB 3 nav document rebuilt from spine headings
  src/print.rs                 print HTML builder + headless browser rendering
  src/pdf_import.rs            PDF → reflowable EPUB importer (pdf-extract/lopdf glyph reader, png page images)
  src/pdf_print.rs             direct PDF printing: pdf info (pages, title, sizes) + page rendering to PNG (hayro)
  tests/sample.rs              integration tests over samples/sample-book.epub
  tests/pdf_import.rs          PDF import tests (hand-built PDFs: text, headings, scan page, long PDF, bad input)
  tests/pdf_print.rs           PDF print tests (hand-built PDFs: info, page sizes, rendered pixels, page lists, dpi, bad input)
crates/wide-print-book-host/src/main.rs    binary `wide.print.book.cli.exe`: CLI + JSON-RPC host (`serve`)
launcher/main.c                top-level launcher → wide.print.book.exe in the project root (GUI subsystem)
assets/app.ico                 app icon (open book; 16–256 px), also shown in the window and dialogs
assets/app.rc                  Windows icon resource used by both wide.print.book.exe and wide.print.book.shell.exe
shell/                         Qt 6 Widgets desktop shell (CMake target wide_print_book_shell, GUI subsystem: no console window)
  icons.qrc                    embeds assets/app.ico as :/app.ico (QApplication::setWindowIcon)
  src/main.cpp                 options: --book, --host, --theme, --smoke, --smoke-tabs
  src/mainwindow.h/.cpp        panels, tabs, layout presets + settings persistence, Preview tab (views, chapters,
                               find, print settings), async book opening, async PDF import, direct PDF printing
                               (Print PDF…: pdf.info → Print assistant → background pdf.render → page pictures to the
                               printer; dropping a PDF asks first), spell quick fix, metadata / TOC tools, smoke driver
  src/bookpages.h/.cpp         pagination into a QTextDocument, real images (SVG via Qt6Svg), chapter start pages,
                               in-book search, single/spread/scroll page rendering, running header/folios, Qt printing + PDF
  src/printplan.h/.cpp         Print assistant planning: page-list parser ("1-3, 5, 8-"), odd/even filter, exclusions,
                               front/back pairing of the selected run, where a page picture sits on the sheet
                               (fit and centre, or fill and crop) and the top-centre A5 area of a larger
                               sheet (a5AreaOnPaper) — pure functions, also covered by smoke
  src/printassistant.h/.cpp    Print assistant dialog (printer + Properties…, side modes, pages, sheet table),
                               manual flip prompt, built-in test sheet (side A / side B), job summary, the PDF-only
                               "fill the whole sheet" option, the "print only in an A5 area of the sheet" option
                               (books and PDFs), and the printer setup (paper from Properties… + side mode, or the
                               printer's own paper with the A5 area — jobPageLayout) used by every job; it only needs
                               a page count and a title, so the same dialog plans a book or a PDF for printing
  src/hostprocess.h/.cpp       spawns wide.print.book.cli.exe serve (CREATE_NO_WINDOW on Windows), reads WPB_READY
  src/rpcclient.h/.cpp         token handshake + newline JSON-RPC client (blocking call() and non-blocking callAsync())

                               used for book.open / book.content so the window stays responsive
  src/theme.h/.cpp             dark "reading lamp" + light palettes and QSS
tools/shell/build.ps1          cargo build -p wide-print-book-host --release, then configure + build + windeployqt (+ qoffscreen.dll)
tools/shell/portable.ps1       assembles portable\ (launcher + shell + Qt runtime + host + sample) and dist\*.zip
tools/shell/smoke.ps1          headless smoke run → artifacts/shell/*.png
data/words.txt                 bundled dictionary (embedded in wide.print.book.cli.exe)
samples/sample-book.epub       original demo book for tests and smoke
portable/                      ready-to-run app: wide.print.book.exe with the shell, Qt runtime and host beside it
dist/                          portable zip for releases (generated by portable.ps1, not committed)
artifacts/shell/               smoke screenshots (dark/light + per-tab), print assistant dialog and test sheet renders
                               (the smoke run also writes print-test-sheet-A.png / -B.png)
bin/ lib/ scripts/ package.json  original Node.js toolkit (kept for reference)
```

## Requirements

Only needed to build from source; the portable app (`portable\wide.print.book.exe`) needs none of
them on 64-bit Windows.

- Rust stable with the `x86_64-pc-windows-gnu` target (`.cargo/config.toml` links with the `rust-lld`
  bundled in the toolchain, so no separate MinGW linker is needed).
  The Rust crates (serde, serde_json, regex, zip, clap, pdf-extract 0.12 for PDF parsing, hayro 0.10
  for rendering PDF pages when printing a PDF directly, png 0.17 for scanned-page images and the
  rendered page pictures) are fetched by Cargo from crates.io on the first build. `hayro` needs a
  reasonably recent Rust (1.100.1 is used here); the first build compiles it once and takes a few
  minutes in release mode.
- Qt 6.10.3 `win64_mingw` (modules Widgets, Network, PrintSupport, Svg) + MinGW 13.1, CMake,
  Ninja for the shell only. Install the SDK into `.qt\` next to the repo, or pass `-QtRoot <dir>`
  (`build.ps1` also looks in `..\wide.video\.qt`). No extra Qt add-on is needed: `Qt6Svg` ships with the SDK
  and `build.ps1` deploys it (with the `qsvg` image-format plugin) next to the shell.
- No browser needed to build or use everything: the Preview tab shows the book's real images
  (SVG included), prints and saves PDFs with Qt itself (`Qt6PrintSupport`). A Chromium browser
  is only needed for `wide.print.book.cli pdf` / `Export PDF via browser…` / `wide.print.book.cli batch --pdf`, which render the
  book's own stylesheets with a browser.

## License

MIT - see [LICENSE](LICENSE). The bundled dictionary `data/words.txt` comes from
[dwyl/english-words](https://github.com/dwyl/english-words) (Unlicense).

## Contributors

- **Wide** ([@widewascoding](https://github.com/widewascoding)) — creator and maintainer
- **Claude** (Anthropic) — AI contributor