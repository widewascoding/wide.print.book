# Assemble the self-contained portable app in portable\ and zip it to dist\.
#
# portable\ needs nothing installed on the target PC: the launcher (wide.print.book.exe),
# the Qt 6 shell with its runtime (DLLs + plugin folders), the Rust host
# (wide.print.book.cli.exe, dictionary built in), the sample book and LICENSE.txt.
# Copy the folder anywhere and double-click wide.print.book.exe.
#
# Run after tools\shell\build.ps1 (and the release host build) has produced the build outputs.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\shell\portable.ps1

$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$buildDir = Join-Path $root 'build\shell'
$portable = Join-Path $root 'portable'
$dist = Join-Path $root 'dist'

$launcher = Join-Path $root 'wide.print.book.exe'
$shell = Join-Path $buildDir 'wide.print.book.shell.exe'
$hostExe = Join-Path $root 'target\release\wide.print.book.cli.exe'
$sample = Join-Path $root 'samples\sample-book.epub'

foreach ($f in @($launcher, $shell, $hostExe, $sample)) {
    if (-not (Test-Path -LiteralPath $f)) {
        throw "missing build output: $f (run tools\shell\build.ps1 first)"
    }
}

# 1. Rebuild portable\ from scratch.
if (Test-Path -LiteralPath $portable) { Remove-Item -LiteralPath $portable -Recurse -Force }
New-Item -ItemType Directory -Path $portable | Out-Null
New-Item -ItemType Directory -Path (Join-Path $portable 'samples') | Out-Null

Copy-Item -LiteralPath $launcher -Destination (Join-Path $portable 'wide.print.book.exe')
Copy-Item -LiteralPath $shell -Destination (Join-Path $portable 'wide.print.book.shell.exe')
Copy-Item -LiteralPath $hostExe -Destination (Join-Path $portable 'wide.print.book.cli.exe')
Copy-Item -LiteralPath $sample -Destination (Join-Path $portable 'samples\sample-book.epub')

# Qt runtime: the DLLs windeployqt put next to the shell, and the plugin folders it filled.
Get-ChildItem -LiteralPath $buildDir -File | Where-Object { $_.Extension -ieq '.dll' } | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination $portable
}
foreach ($dir in 'generic', 'iconengines', 'imageformats', 'networkinformation', 'platforms', 'styles', 'tls') {
    $src = Join-Path $buildDir $dir
    if (Test-Path -LiteralPath $src) {
        Copy-Item -LiteralPath $src -Destination (Join-Path $portable $dir) -Recurse
    }
}
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $portable 'LICENSE.txt')

$readme = @'
wide.print.book - portable (64-bit Windows)
===========================================

No install and no build: everything needed is in this folder.

Run:                    double-click wide.print.book.exe
Open a book at start:   wide.print.book.exe --book "C:\path\to\book.epub"
Command line (CLI):     wide.print.book.cli.exe --help

Keep all files and folders together: the Qt runtime (Qt6*.dll and the plugin
folders) and wide.print.book.cli.exe are loaded from this folder.

Settings are saved per Windows user; nothing is written to this folder unless
you choose to save something there.

Sample book: samples\sample-book.epub
License: MIT, see LICENSE.txt
'@
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $portable 'README.txt'), $readme.Replace("`r`n", "`n"), $utf8NoBom)

$files = Get-ChildItem -LiteralPath $portable -Recurse -File
$sizeMb = ($files | Measure-Object Length -Sum).Sum / 1MB
Write-Output ("portable: {0} files, {1:N1} MB -> {2}" -f $files.Count, $sizeMb, $portable)

# 2. Zip it (top-level folder wide.print.book-portable\) for GitHub Releases.
New-Item -ItemType Directory -Path $dist -Force | Out-Null
$zip = Join-Path $dist 'wide.print.book-portable-win64.zip'
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
$stage = Join-Path ([IO.Path]::GetTempPath()) "wpb-portable-stage-$PID"
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
$named = Join-Path $stage 'wide.print.book-portable'
Copy-Item -LiteralPath $portable -Destination $named -Recurse
Add-Type -AssemblyName System.IO.Compression.FileSystem
# include the top-level folder wide.print.book-portable\ in the archive
[IO.Compression.ZipFile]::CreateFromDirectory($named, $zip, [IO.Compression.CompressionLevel]::Optimal, $true)
Remove-Item -LiteralPath $stage -Recurse -Force
Write-Output ("zip: {0:N1} MB -> {1}" -f ((Get-Item -LiteralPath $zip).Length / 1MB), $zip)
