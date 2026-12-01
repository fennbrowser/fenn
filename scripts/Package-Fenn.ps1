param(
    [string]$AdblockAssets,
    [string]$AdblockTrustedRoot,
    # Default: one build step past the installed and newest built versions.
    [ValidatePattern('^\d+\.\d+\.\d+\.0$')]
    [string]$Version,
    # The clean Firefox payload is refreshed with `mach package` only when dist/bin
    # changed since the last one. -ReusePayload never refreshes it;
    # -RefreshPayload always does.
    [switch]$ReusePayload,
    [switch]$RefreshPayload,
    [switch]$KeepIntermediates,
    # Register the layout as Fenn.DevLoose under Developer Mode instead of packing.
    [switch]$RegisterInPlace,
    # Build the unsigned fallback (elevated -AllowUnsigned install) instead of signing.
    [switch]$Unsigned,
    # Build the unsigned release package (FennBrowser.FennBrowser) for upload to
    # Partner Center, in artifacts/msix-store. The Store signs it; it is not installable here.
    [switch]$Store,
    # Package the PGO/LTO release build (build/firefox-release, configs/mozconfig.release)
    # as Fenn.DevRelease, to install and test the build that ships beside Fenn.Dev
    # without replacing it. -Store always uses the release build.
    [switch]$ReleaseBuild,
    # Publish the signed package to the local App Installer feed (artifacts/msix-feed);
    # an installation made from the feed then updates itself from it.
    [switch]$Publish,
    [switch]$CurrentUpdate,
    # Install the new package (the loose lane registers itself), then smoke-test it.
    # With -Publish, -Install installs through the feed.
    [switch]$Install,
    [switch]$Smoke,
    [string]$SdkBin = 'C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64'
)
$ErrorActionPreference = 'Stop'
if ($CurrentUpdate) {
    if ($Unsigned -or $ReleaseBuild -or $Store -or $RegisterInPlace -or $ReusePayload -or $RefreshPayload -or
        $Install -or $Smoke -or $AdblockAssets -or $Version) { throw '-CurrentUpdate requires standard signed development packaging.' }
    $Publish = $true
}
if ($AdblockTrustedRoot -and -not $AdblockAssets) { throw '-AdblockTrustedRoot requires -AdblockAssets.' }
if ($AdblockAssets -and ($Store -or $ReleaseBuild)) { throw 'Adblock test assets are development-only.' }
if ($AdblockAssets) { $AdblockAssets = (Resolve-Path -LiteralPath $AdblockAssets).Path }
if ($AdblockTrustedRoot) { $AdblockTrustedRoot = (Resolve-Path -LiteralPath $AdblockTrustedRoot).Path }
if ($ReleaseBuild -and $Publish) { throw '-Publish feeds the Fenn.Dev development package only; it cannot be combined with -ReleaseBuild.' }
if ($ReusePayload -and $RefreshPayload) { throw 'Use -ReusePayload or -RefreshPayload, not both.' }
if ($Store -and ($RegisterInPlace -or $Unsigned -or $Publish -or $Install -or $Smoke)) {
    throw '-Store builds an upload package only; it cannot be combined with -RegisterInPlace, -Unsigned, -Publish, -Install or -Smoke.'
}
$projectRoot = Split-Path -Parent $PSScriptRoot
$mach = Join-Path $PSScriptRoot 'Invoke-Mach.ps1'
$python = 'C:\mozilla-build\python3\python.exe'
$packager = Join-Path $PSScriptRoot 'Package-FennDev.py'
$started = Get-Date
# Development builds iterate; only the release build is optimized for shipping.
$release = $Store -or $ReleaseBuild
# These commands share the Firefox object directory and the clean package cache.
$buildLock = $null
$origin = $null
try {
    if ($release) {
        $state = [IO.Directory]::CreateDirectory((Join-Path $projectRoot '.cache/release-worker'))
        $buildLock = [IO.File]::Open((Join-Path $state.FullName 'worker.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
        $latestAttempt = Get-ChildItem -LiteralPath $state.FullName -Directory |
            Where-Object { $_.Name -match '^\d{6}$' } | Sort-Object Name -Descending | Select-Object -First 1
        if ($latestAttempt -and !(Test-Path -LiteralPath (Join-Path $latestAttempt.FullName 'result.json') -PathType Leaf)) {
            throw 'Release worker attempt incomplete. Complete the release build before packaging.'
        }
    }
    $devObj = Join-Path $projectRoot 'build/firefox'
    if (-not $release -and (Test-Path -LiteralPath $devObj -PathType Container)) {
        $buildLock = [IO.File]::Open((Join-Path $devObj 'fenn-build.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    }
    if ($CurrentUpdate) {
        # A native UI that no longer matches the checkout is rebuilt and staged here, but only when
        # nothing the full build produces could be stale; otherwise the preflight asks for a full build.
        $ticket = Join-Path ([IO.Path]::GetTempPath()) ("fenn-native-" + [guid]::NewGuid() + ".json")
        try {
            & $python (Join-Path $PSScriptRoot 'BuildProvenance.py') native-status $ticket
            if ($LASTEXITCODE -eq 10) {
                # Fresh production outputs only: a clean rebuild, and no inherited test-build switches.
                $testSwitches = 'FennShellTesting', 'FennEngineLinkTesting', 'WinUIPaneTesting'
                $savedSwitches = @{}
                foreach ($name in $testSwitches) { $savedSwitches[$name] = [Environment]::GetEnvironmentVariable($name, 'Process') }
                try {
                    foreach ($name in $testSwitches) { [Environment]::SetEnvironmentVariable($name, $null, 'Process') }
                    foreach ($step in @(@('Build-WinUIPane.ps1', '-Rebuild'), @('Build-FennShellMilestone.ps1', '-Rebuild', '-Stage'))) {
                        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot $step[0]) @($step | Select-Object -Skip 1)
                        if ($LASTEXITCODE) { throw "Native UI rebuild failed in $($step[0]): $LASTEXITCODE" }
                    }
                } finally {
                    foreach ($name in $testSwitches) { [Environment]::SetEnvironmentVariable($name, $savedSwitches[$name], 'Process') }
                }
                & $python (Join-Path $PSScriptRoot 'BuildProvenance.py') native-restamp $ticket
                if ($LASTEXITCODE) { throw "Recording the rebuilt native UI failed: $LASTEXITCODE" }
            }
        } finally { [IO.File]::Delete($ticket) }
        & $python $packager --check-update --sdk-bin $SdkBin
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
    # The normal development lane gets a verified feed baseline without asset flags.
    # Explicit asset/root overrides retain their existing test-only path.
    if (-not $release -and -not $AdblockAssets) {
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Stage-FennAdblock.ps1')
        if ($LASTEXITCODE) { throw "Adblock preparation failed: $LASTEXITCODE" }
    }
    $buildArgs = @()
    if ($Store) { $buildArgs += '--store' }
    elseif ($ReleaseBuild) { $buildArgs += '--release-build' }

    $repackage = [bool]$RefreshPayload
    if (-not $ReusePayload -and -not $RefreshPayload) {
        & $python $packager --payload-status @buildArgs
        if ($LASTEXITCODE -eq 10) { $repackage = $true }
        elseif ($LASTEXITCODE) { throw "Firefox payload check failed: $LASTEXITCODE" }
    }
    if ($repackage) {
        if (-not $release) {
            $origin = & $python (Join-Path $PSScriptRoot 'BuildProvenance.py') refresh-token
            if ($LASTEXITCODE) { throw "Build origin check failed: $LASTEXITCODE" }
        }
        # mach.sh selects the mozconfig, and with it the object directory, from FENN_MOZCONFIG.
        $previousMozconfig = $env:FENN_MOZCONFIG
        $env:FENN_MOZCONFIG = $(if ($release) { 'mozconfig.release' } else { 'mozconfig' })
        try { & powershell -NoProfile -ExecutionPolicy Bypass -File $mach package }
        finally { $env:FENN_MOZCONFIG = $previousMozconfig }
        if ($LASTEXITCODE) { throw "Firefox packaging failed: $LASTEXITCODE" }
        if (-not $release) {
            & $python (Join-Path $PSScriptRoot 'BuildProvenance.py') clean-refreshed
            if ($LASTEXITCODE) { throw "Updating the clean Firefox payload record failed: $LASTEXITCODE" }
        }
    }
    $packageArgs = @($packager, '--sdk-bin', $SdkBin) + $buildArgs
    if ($origin) { $packageArgs += '--refreshed-build-id', $origin }
    if ($AdblockAssets) { $packageArgs += '--adblock-assets', $AdblockAssets }
    if ($AdblockTrustedRoot) { $packageArgs += '--adblock-trusted-root', $AdblockTrustedRoot }
    if ($Version) { $packageArgs += '--version', $Version }
    if ($KeepIntermediates) { $packageArgs += '--keep-intermediates' }
    if ($RegisterInPlace) { $packageArgs += '--loose' }
    if ($Unsigned) { $packageArgs += '--unsigned' }
    if ($CurrentUpdate) { $packageArgs += '--current-update' }
    if ($Publish) { $packageArgs += '--publish' }
    & powershell -NoProfile -ExecutionPolicy Bypass -File $mach python --virtualenv build @packageArgs
    if ($LASTEXITCODE) { throw "MSIX generation failed: $LASTEXITCODE" }
} finally {
    if ($buildLock) { $buildLock.Dispose() }
}
if (-not ($Install -or $Smoke)) { return }

# The packager records what it just produced; never act on an older build's record.
$runs = Join-Path $projectRoot $(if ($RegisterInPlace) { 'artifacts/msix-loose' }
    elseif ($ReleaseBuild) { 'artifacts/msix-devrelease' } else { 'artifacts/msix-dev' })
$record = Get-Item (Join-Path $runs 'latest.json')
if ($record.LastWriteTime -lt $started) { throw "No new build record in $runs" }
$latest = Get-Content $record.FullName -Raw | ConvertFrom-Json
if ($Install -and -not $latest.loose) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Install-FennDevPackage.ps1') `
        -PackagePath $(if ($latest.feed) { $latest.feed } else { $latest.package })
    if ($LASTEXITCODE) { throw "Installing $($latest.package) failed: $LASTEXITCODE" }
}
if ($Smoke) {
    $installed = @(Get-AppxPackage -Name $latest.identity | Where-Object Version -eq $latest.version)
    if (-not $installed) { throw "$($latest.identity) $($latest.version) is not installed; add -Install." }
    & $python (Join-Path $PSScriptRoot 'Test-FennDevPackage.py') `
        --exe (Join-Path $env:LOCALAPPDATA "Microsoft\WindowsApps\$($latest.alias)") --package-name $latest.identity
    if ($LASTEXITCODE) { throw "Smoke test of $($latest.identity) $($latest.version) failed: $LASTEXITCODE" }
}
