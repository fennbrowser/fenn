param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$MachArguments
)
$ErrorActionPreference = 'Stop'
# A checkout is paired explicitly with a prepared Linux mirror. Only development
# builds and their matching clean package use that mirror.
$root = Split-Path $PSScriptRoot
$paired = Test-Path -LiteralPath (Join-Path $root '.cache/wsl-build.json')
$backend = $env:FENN_FIREFOX_BACKEND
if ($backend -and $backend -notin 'windows','wsl') { throw "Unknown Firefox backend: $backend" }
$development = !$env:FENN_MOZCONFIG -or $env:FENN_MOZCONFIG -eq 'mozconfig'
if ($env:FENN_MOZCONFIG -eq 'mozconfig.release' -and $MachArguments.Count -and
    $MachArguments[0] -in 'build','configure','package' -and
    (Test-Path -LiteralPath (Join-Path $root 'build/firefox-release/fenn-wsl-release'))) {
    throw 'This release payload was built in WSL. Use the release worker to build and package Firefox.'
}
if ($development -and $MachArguments.Count -and $MachArguments[0] -in 'build','configure','package') {
    if ($backend -eq 'wsl' -or ($paired -and $backend -ne 'windows')) {
        if (!$paired) { throw 'Configure .cache/wsl-build.json before selecting WSL.' }
        & C:/mozilla-build/python3/python.exe (Join-Path $PSScriptRoot 'WslMach.py') @MachArguments
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        exit 0
    }
    if (Test-Path -LiteralPath (Join-Path $root 'build/firefox/fenn-wsl-object')) {
        throw 'This runtime came from WSL. Use a separate native Windows checkout.'
    }
}
. (Join-Path $PSScriptRoot 'Enter-DevEnvironment.ps1')
$bash = 'C:\mozilla-build\msys2\usr\bin\bash.exe'
if (-not (Test-Path -LiteralPath $bash)) { throw 'Install MozillaBuild before running mach.' }
$env:MSYSTEM = 'MSYS'
$env:CHERE_INVOKING = '1'
$env:MSYS2_PATH_TYPE = 'inherit'
$env:EXTERNAL_TO_MOZILLABUILD_SSH_DIR = 'C:\Windows\System32\OpenSSH'
$machScript = (Join-Path $PSScriptRoot 'mach.sh').Replace('\', '/')
& $bash --login $machScript @MachArguments
exit $LASTEXITCODE
