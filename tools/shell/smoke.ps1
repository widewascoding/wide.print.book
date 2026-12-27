# Headless smoke check for the Qt 6 shell (build\shell\wide.print.book.shell.exe).
#
# Opens samples\sample-book.epub through the Rust host (wide.print.book.cli.exe) in the offscreen
# platform with a throw-away QSettings folder (temp\wpb-smoke-settings, wiped first),
# so every run starts from the built-in defaults and never touches real settings.
# Checks the minimal start state (activity log hidden, "Book details" folded,
# a book opens on Preview; the Activity button shows the log and Book details
# unfolds path / facts / warnings — saved as smoke-<theme>-details.png with
# -SmokeTabs), the structure report, validation table, recent-books list, metadata
# editor, spell check (ignore / un-ignore, ignore list persisted in QSettings,
# quick fixes saved to a corrected copy, corrected words hidden afterwards),
# rebuilt table of contents, theme switch, A5 + custom reformat, the Preview tab
# (pagination, real SVG image drawn on the page, chapter start pages + combo,
# find in book, single / two-page spread / scroll views, PgUp / PgDn / Home / End,
# zoom, running header, page numbers, first-line indent, re-pagination on other
# page sizes / type sizes), keyboard shortcuts (Ctrl+P, Ctrl+Shift+S, Ctrl+F,
# Ctrl+1..5), layout presets (A5 paperback, large print, A6 pocket, trade 6x9,
# manuscript Letter, Custom), settings saved globally and per book and restored,
# the built-in PDF export (page count + page size), print HTML and browser PDF
# export (rendered or kept HTML when no browser is installed), the Print
# assistant (page-list parsing "1-3, 5, 8-", odd/even filter, exclusions,
# duplex pairing, side-mode keys, plan summaries, the dialog itself offscreen:
# sheet table, invalid states, test-sheet previews; test sheet and page subsets
# printed to PDF through QPrinter; print settings persisted in QSettings), PDF
# import (the PDF printed earlier is imported to an EPUB copy: output == PDF
# and output == open book are refused, a missing file and a non-PDF are refused
# without writing anything, blocking import leaves the PDF and the open book
# untouched, and the background import via beginImportPdf() converts, unlocks
# the window and opens the copy in the reader with validation ok), direct PDF
# printing (toolbar has Print PDF... next to Convert PDF to EPUB...; pdf info
# refuses bad input and reports the pages; chosen pages 1 and 3 only are
# rendered to PNG pictures at 300 dpi; the pictures print as a 1- and 2-page
# job through QPrinter to PDF; missing pictures / folders / pages are refused;
# the Print assistant plans a PDF (pages 2-4 manual duplex, odd pages, out of
# range) and offers the PDF-only "fill the whole sheet (crop)" option; a page
# picture is fitted and centred or fills the sheet, checked as pure geometry,
# as different printed PDFs and end to end (a wide red picture printed on A4
# and rendered back: white bands when fitted, red corners when filled; the two
# renders are saved as print-pdf-wide-fit.png / print-pdf-wide-fill.png); the
# paper and orientation chosen in Properties… and the side mode are applied to
# the job's printer (applyPageLayoutAndSide, also on the default printer when
# one is installed — auto duplex only when that driver currently offers it; a
# queue sitting in a borderless / photo mode may report none, then single-sided
# is expected); settings round-trip includes print/pdfFill and print/a5Area;
# the A5-area option ("print only in an A5 area of the sheet", books and PDFs):
# the A5 rectangle at the top-centre of the sheet as pure geometry, dialog wording for
# books and PDFs, jobPageLayout keeps the printer's own paper, and end to end —
# a book page and a red A5 page picture printed on A4 and rendered back: page
# content / ink only inside the A5 area and none outside it (saved as
# print-book-a5-area.png / print-pdf-a5-area.png); a short 420 px tall Print
# assistant keeps Print… / Cancel / Test print pinned and visible while the
# options scroll (saved as print-assistant-short.png); background
# rendering via beginRenderPdfPages() locks the window, unlocks it on
# pdfRenderSettled, reports host errors and writes nothing for a bad PDF; the
# PDF stays byte-for-byte the same, no EPUB appears and the open book does not
# change), then saves artifacts\shell\smoke-<theme>.png (Preview tab). With
# -SmokeTabs the other tabs are saved as smoke-<theme>-<tab>.png (overview,
# preview, spell, validate, layout) plus smoke-<theme>-details.png (left panel
# unfolded), smoke-<theme>-print-assistant.png,
# and the test sheet sides are rendered as print-test-sheet-A.png / -B.png;
# -ExtraShot also runs the other theme. The PDF import and PDF print checks
# run after the screenshots, so the images still show the sample book; the
# smoke leaves the imported copy open. The direct-print checks render 3 page
# pictures with the host (a few seconds each with the debug host) and use a
# PDF printer, so no real printer is needed (the default-printer layout check
# is skipped when no printer is installed).
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\shell\smoke.ps1 [-Theme light] [-ExtraShot] [-SmokeTabs]
#                                                    [-Cli <wide.print.book.cli.exe>] [-Shell <wide.print.book.shell.exe>]
#
# -Cli defaults to the first host found: target\release\wide.print.book.cli.exe (what
# tools\shell\build.ps1 leaves), target\release\wide-print-book-cli.exe, then the same two names
# under target\debug.

param(
    [string]$Cli = '',
    [string]$Shell = (Join-Path $PSScriptRoot '..\..\build\shell\wide.print.book.shell.exe'),
    [string]$Book = (Join-Path $PSScriptRoot '..\..\samples\sample-book.epub'),
    [string]$OutDir = (Join-Path $PSScriptRoot '..\..\artifacts\shell'),
    [string]$Theme = 'dark',
    [switch]$ExtraShot,
    [switch]$SmokeTabs
)

$ErrorActionPreference = 'Stop'
if (-not $Cli) {
    # build.ps1 leaves the dotted release name; a plain `cargo build` leaves the undotted Cargo name.
    $names = @('target\release\wide.print.book.cli.exe', 'target\release\wide-print-book-cli.exe',
               'target\debug\wide.print.book.cli.exe', 'target\debug\wide-print-book-cli.exe')
    $found = $names | ForEach-Object { Join-Path $PSScriptRoot "..\..\$_" } | Where-Object { Test-Path $_ } | Select-Object -First 1
    $Cli = if ($found) { $found } else { Join-Path $PSScriptRoot '..\..\target\debug\wide.print.book.cli.exe' }
}
$Cli = [IO.Path]::GetFullPath($Cli)
$Shell = [IO.Path]::GetFullPath($Shell)
$Book = [IO.Path]::GetFullPath($Book)
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path $Cli)) { throw "wide.print.book host not found: $Cli (run tools\shell\build.ps1 or cargo build -p wide-print-book-host --release first)" }
if (-not (Test-Path $Shell)) { throw "shell binary not found: $Shell (run tools\shell\build.ps1 first)" }
if (-not (Test-Path $Book)) { throw "sample book not found: $Book" }
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

$png = Join-Path $OutDir "smoke-$Theme.png"
$env:QT_QPA_PLATFORM = 'offscreen'
$env:QT_QPA_FONTDIR = Join-Path $env:WINDIR 'Fonts'
$args1 = @('--book', $Book, '--host', $Cli, '--theme', $Theme, '--smoke', $png)
if ($SmokeTabs) { $args1 += '--smoke-tabs' }

# wide.print.book.shell.exe is a GUI-subsystem program (no console window), and PowerShell does not wait
# for such programs with `&` (it returns at once and leaves $LASTEXITCODE unset). Start-Process
# -Wait does wait, and stdout/stderr redirected to files still receive the --smoke report.
function Invoke-Shell([string[]]$shellArgs) {
    $out = Join-Path ([IO.Path]::GetTempPath()) "wpb-smoke-$PID-$([guid]::NewGuid().ToString('N')).out"
    $err = "$out.err"
    $quoted = $shellArgs | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }
    $p = Start-Process -FilePath $Shell -ArgumentList $quoted -Wait -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
    $lines = @()
    if (Test-Path -LiteralPath $out) { $lines += Get-Content -LiteralPath $out; Remove-Item -LiteralPath $out -Force }
    if (Test-Path -LiteralPath $err) { $lines += Get-Content -LiteralPath $err; Remove-Item -LiteralPath $err -Force }
    return [pscustomobject]@{ ExitCode = $p.ExitCode; Lines = $lines }
}

$run = Invoke-Shell $args1
$run.Lines | ForEach-Object { Write-Output $_ }
if ($run.ExitCode -ne 0) { throw "shell smoke failed (exit $($run.ExitCode))" }
$line = ($run.Lines | Where-Object { "$_".StartsWith('SMOKE_OK') } | Select-Object -First 1)
if (-not $line) { throw 'shell smoke did not print SMOKE_OK' }
if (-not (Test-Path $png)) { throw "screenshot missing: $png" }
Write-Output "shell smoke OK ($Theme): $png ($((Get-Item $png).Length) bytes)"

if ($ExtraShot) {
    $other = if ($Theme -eq 'light') { 'dark' } else { 'light' }
    $otherPng = Join-Path $OutDir "smoke-$other.png"
    $run2 = Invoke-Shell @('--book', $Book, '--host', $Cli, '--theme', $other, '--smoke', $otherPng)
    if ($run2.ExitCode -ne 0) { throw "shell smoke failed for $other theme (exit $($run2.ExitCode))" }
    $line2 = ($run2.Lines | Where-Object { "$_".StartsWith('SMOKE_OK') } | Select-Object -First 1)
    if (-not $line2) { throw "shell smoke ($other) did not print SMOKE_OK" }
    Write-Output "shell smoke OK ($other): $otherPng ($((Get-Item $otherPng).Length) bytes)"
}
