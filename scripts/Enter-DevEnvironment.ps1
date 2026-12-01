# Dot-source this script before running project build commands.
$projectRoot = Split-Path -Parent $PSScriptRoot
$env:MOZBUILD_STATE_PATH = Join-Path $projectRoot '.cache/mozbuild'
# Installed toolchains and package caches are read-mostly and safe to share between
# checkouts: set FENN_SHARED_CACHE to another checkout's .cache to reuse them.
# mozbuild state and sccache stay per-checkout so builds cannot interfere.
$sharedCache = if ($env:FENN_SHARED_CACHE) { $env:FENN_SHARED_CACHE } else { Join-Path $projectRoot '.cache' }
$env:CARGO_HOME = Join-Path $sharedCache 'cargo'
$env:RUSTUP_HOME = Join-Path $sharedCache 'rustup'
$env:NUGET_PACKAGES = Join-Path $sharedCache 'nuget/packages'
$env:NUGET_HTTP_CACHE_PATH = Join-Path $sharedCache 'nuget/http'
$env:PIP_CACHE_DIR = Join-Path $sharedCache 'pip'
$env:SCCACHE_DIR = Join-Path $projectRoot '.cache/sccache'
if (-not $env:SCCACHE_CACHE_SIZE) { $env:SCCACHE_CACHE_SIZE = '40G' }
foreach ($cachePath in @($env:MOZBUILD_STATE_PATH, $env:CARGO_HOME, $env:RUSTUP_HOME,
    $env:NUGET_PACKAGES, $env:NUGET_HTTP_CACHE_PATH, $env:PIP_CACHE_DIR, $env:SCCACHE_DIR)) {
    New-Item -ItemType Directory -Force -Path $cachePath | Out-Null
}
$toolPaths = @(
    (Join-Path $env:CARGO_HOME 'bin'),
    'C:\mozilla-build\python3',
    'C:\mozilla-build\python3\Scripts',
    'C:\mozilla-build\msys2\usr\bin',
    'C:\Program Files\dotnet'
) | Where-Object { Test-Path -LiteralPath $_ }
$env:PATH = ($toolPaths -join ';') + ';' + $env:PATH
if (Test-Path -LiteralPath 'C:\mozilla-build') {
    $env:MOZILLABUILD = 'C:\mozilla-build\'
}
Write-Host "Project caches configured on E: for $projectRoot"

function Clear-ShellCoreBuild {
    # FennPane and FennShell (and, through it, FennEngineLink) all link build/shell-core's static
    # library, and each project reruns cargo only when that library is older than the Rust sources.
    # Cargo also reuses a hard-linked archive in deps/, so deleting the public name is not enough.
    # Clean the package for the project's own target directory, triple and profile, and fail if that or
    # the removal fails: call this before the first link. The Cargo build directory (an inherited
    # variable or a build.build-dir config entry) is pinned to that same directory, which is Cargo's
    # default layout, for the clean and for the rest of this script's process, so the projects' own
    # cargo steps reuse nothing outside it. The build scripts run as their own processes.
    $coreTarget = Join-Path $projectRoot 'build/shell-core'
    $cargo = if ($env:CargoExe) { $env:CargoExe } else { 'cargo' }
    $saved = @{}
    $env:CARGO_BUILD_BUILD_DIR = $coreTarget
    foreach ($name in 'CARGO_TARGET_DIR') { $saved[$name] = [Environment]::GetEnvironmentVariable($name, 'Process') }
    try {
        $env:CARGO_TARGET_DIR = $coreTarget
        Push-Location -LiteralPath (Join-Path $projectRoot 'native/ShellCore')
        try { & $cargo clean --offline --locked --package fenn-shell-core --release --target x86_64-pc-windows-msvc }
        finally { Pop-Location }
        if ($LASTEXITCODE) { throw "Cleaning the ShellCore Rust build failed: $LASTEXITCODE" }
    } finally {
        foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name], 'Process') }
    }
    $coreLib = Join-Path $coreTarget 'x86_64-pc-windows-msvc/release/fenn_shell_core.lib'
    if (Test-Path -LiteralPath $coreLib) { Remove-Item -LiteralPath $coreLib -Force }
    if (Test-Path -LiteralPath $coreLib) { throw "Could not remove the stale ShellCore library: $coreLib" }
}
