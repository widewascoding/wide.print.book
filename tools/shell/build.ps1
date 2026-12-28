# Build the Qt 6 desktop shell (build\shell\wide.print.book.shell.exe) against a Qt SDK.
#
# Qt is looked up in this order:
#   1. .qt\ next to the repository root (install Qt 6.10.3 mingw_64 there)
#   2. ..\wide.video\.qt (a Qt SDK shared with a sibling checkout)
#   3. -QtRoot <dir>
#
# Also builds the Rust host in release mode (cargo writes target\release\wide-print-book-cli.exe;
# this script copies it to target\release\wide.print.book.cli.exe, the name the shell prefers),
# which the shell prefers over target\debug\...: the debug host is roughly ten times slower at
# opening a book.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\shell\build.ps1 [-Debug] [-SkipDeploy] [-SkipHost] [-QtRoot <dir>]

param(
    [switch]$Debug,
    [switch]$SkipDeploy,
    [switch]$SkipHost,
    [string]$QtRoot = ''
)

$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))

if (-not $SkipHost) {
    $cargo = (Get-Command cargo -ErrorAction SilentlyContinue)
    if (-not $cargo) { throw 'cargo not found on PATH (needed to build the Rust host; pass -SkipHost to skip)' }
    # Remap the machine's user-profile / cargo-home paths out of panic-location strings so the
    # release host (committed in portable\ and shipped in the zip) does not carry a local user
    # name. CARGO_ENCODED_RUSTFLAGS overrides .cargo\config.toml's target rustflags, so repeat
    # the rust-lld linker flags here.
    $savedRustFlags = $env:CARGO_ENCODED_RUSTFLAGS
    $rustFlags = @('-C', 'linker-flavor=ld.lld', '-C', 'linker=rust-lld')
    $remapFrom = @()
    if ($env:CARGO_HOME) { $remapFrom += $env:CARGO_HOME }
    if ($env:USERPROFILE) { $remapFrom += $env:USERPROFILE }
    foreach ($p in ($remapFrom | Select-Object -Unique)) {
        $rustFlags += "--remap-path-prefix=$p=cargo"
        $rustFlags += "--remap-path-prefix=$($p -replace '\\', '/')=cargo"
    }
    $env:CARGO_ENCODED_RUSTFLAGS = $rustFlags -join [char]31
    try {
        & $cargo.Source build -p wide-print-book-host --release --manifest-path (Join-Path $root 'Cargo.toml')
        $cargoExit = $LASTEXITCODE
    } finally {
        if ($null -eq $savedRustFlags) { Remove-Item Env:CARGO_ENCODED_RUSTFLAGS -ErrorAction SilentlyContinue }
        else { $env:CARGO_ENCODED_RUSTFLAGS = $savedRustFlags }
    }
    if ($cargoExit -ne 0) { throw "cargo build -p wide-print-book-host --release failed ($cargoExit)" }
    # Cargo does not allow '.' in binary target names, so the built file is wide-print-book-cli.exe.
    # Copy it to the dotted name the desktop shell (and the docs) use.
    $hostSrc = Join-Path $root 'target\release\wide-print-book-cli.exe'
    $hostDst = Join-Path $root 'target\release\wide.print.book.cli.exe'
    Copy-Item $hostSrc $hostDst -Force
    Write-Output "host: $hostDst"
}

if (-not $QtRoot) {
    $candidates = @(
        (Join-Path $root '.qt'),
        [IO.Path]::GetFullPath((Join-Path $root '..\wide.video\.qt'))
    )
    foreach ($c in $candidates) {
        if (Test-Path (Join-Path $c '6.10.3\mingw_64\bin\qmake6.exe')) { $QtRoot = $c; break }
    }
}
if (-not $QtRoot) {
    throw "Qt 6 (6.10.3 mingw_64) not found in .qt\ or ..\wide.video\.qt\. Pass -QtRoot <dir>."
}
$qtRoot = [IO.Path]::GetFullPath($QtRoot)
$qtPrefix = Join-Path $qtRoot '6.10.3\mingw_64'
$qtBin = Join-Path $qtPrefix 'bin'
$mingwBin = Join-Path $qtRoot 'Tools\mingw1310_64\bin'
$buildDir = Join-Path $root 'build\shell'

if (-not (Test-Path (Join-Path $qtBin 'qmake6.exe'))) { throw "Qt 6 not found at $qtPrefix" }
if (-not (Test-Path (Join-Path $mingwBin 'g++.exe'))) { throw "Qt MinGW toolchain not found at $mingwBin" }

$env:PATH = "$mingwBin;$qtBin;$env:PATH"
$cmake = (Get-Command cmake -ErrorAction Stop).Source
$ninja = (Get-Command ninja -ErrorAction SilentlyContinue)
if (-not $ninja) { throw 'ninja not found on PATH' }

$configArgs = @(
    '-S', $root,
    '-B', $buildDir,
    '-G', 'Ninja',
    "-DCMAKE_BUILD_TYPE=$(if ($Debug) { 'Debug' } else { 'Release' })",
    "-DCMAKE_PREFIX_PATH=$qtPrefix",
    "-DCMAKE_CXX_COMPILER=$(Join-Path $mingwBin 'g++.exe')",
    "-DCMAKE_MAKE_PROGRAM=$($ninja.Source)"
)

& $cmake @configArgs
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($LASTEXITCODE)" }
& $cmake --build $buildDir
if ($LASTEXITCODE -ne 0) { throw "cmake build failed ($LASTEXITCODE)" }

$exe = Join-Path $buildDir 'wide.print.book.shell.exe'
if (-not $SkipDeploy) {
    $windeployqt = Join-Path $qtBin 'windeployqt.exe'
    # windeployqt prints harmless warnings to stderr on normal runs, so relax the
    # error preference and decide by exit code instead.
    $deployLog = Join-Path ([IO.Path]::GetTempPath()) "wpb-windeployqt-$PID.log"
    $savedPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & $windeployqt --release --no-translations --no-system-d3d-compiler --no-opengl-sw --compiler-runtime $exe *> $deployLog
    $deployExit = $LASTEXITCODE
    $ErrorActionPreference = $savedPreference
    Get-Content $deployLog | ForEach-Object { Write-Output $_ }
    Remove-Item $deployLog -Force -ErrorAction SilentlyContinue
    if ($deployExit -ne 0) { throw "windeployqt failed ($deployExit)" }

    # The offscreen platform plugin is needed for the headless `--smoke` screenshot check.
    $platforms = Join-Path $buildDir 'platforms'
    $offscreen = Join-Path $qtPrefix 'plugins\platforms\qoffscreen.dll'
    if ((Test-Path $offscreen) -and (Test-Path $platforms)) {
        Copy-Item $offscreen $platforms -Force
    }
}

Write-Output "built: $exe"
$launcher = Join-Path $root 'wide.print.book.exe'
if (Test-Path $launcher) { Write-Output "launcher: $launcher" }
