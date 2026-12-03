#!/usr/bin/env bash
set -euo pipefail
project_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
# Windows (Git Bash/MSYS) hands mach mixed-style paths; macOS uses them as they are.
if command -v cygpath >/dev/null 2>&1; then
    windows=1
    mixed() { cygpath -m "$1"; }
    unix() { cygpath -u "$1"; }
else
    windows=0
    mixed() { printf '%s' "$1"; }
    unix() { printf '%s' "$1"; }
fi
export MOZBUILD_STATE_PATH="$(mixed "$project_root/.cache/mozbuild")"
# Read-mostly toolchains may be shared between checkouts; see Enter-DevEnvironment.ps1.
shared_cache="${FENN_SHARED_CACHE:-$project_root/.cache}"
export CARGO_HOME="$(mixed "$shared_cache/cargo")"
export RUSTUP_HOME="$(mixed "$shared_cache/rustup")"
export PIP_CACHE_DIR="$(mixed "$shared_cache/pip")"
export SCCACHE_DIR="$(mixed "$project_root/.cache/sccache")"
# The development and release objdirs share this cache; sccache's 10G default
# would evict one build's objects while the other builds.
export SCCACHE_CACHE_SIZE="${SCCACHE_CACHE_SIZE:-40G}"
# MSYS's login profile forces TMP/TEMP to its own /tmp (C:\mozilla-build\msys2\tmp)
# and keeps the Windows values in ORIGINAL_*; give mach and the compilers the
# original Windows temp directory.
if [ -n "${ORIGINAL_TEMP:-}" ]; then
    export TEMP="$(cygpath -w "$ORIGINAL_TEMP")" TMP="$(cygpath -w "${ORIGINAL_TMP:-$ORIGINAL_TEMP}")"
fi
# FENN_MOZCONFIG selects another file in configs/, e.g. mozconfig.release.
default_mozconfig=mozconfig
[ "$(uname -s)" = Darwin ] && default_mozconfig=mozconfig.macos
mozconfig_name="${FENN_MOZCONFIG:-$default_mozconfig}"
mozconfig="$project_root/configs/$mozconfig_name"
[ -f "$mozconfig" ] || { echo "mach.sh: no such mozconfig: $mozconfig" >&2; exit 1; }
export MOZCONFIG="$(mixed "$mozconfig")"
export PATH="$(unix "$CARGO_HOME")/bin:$PATH"
# Always run mach with MozillaBuild's Python on Windows. mach's virtualenvs record
# the interpreter that built them and are rebuilt when another one runs mach; if a
# process still holds a venv DLL (glean_ffi.dll), that rebuild stops half done
# and later commands hang. Git Bash and an inherited PATH resolve python3 elsewhere.
# Elsewhere use the first Python new enough for mach: macOS ships 3.9, and a
# python.org install lives in /usr/local/bin, which SSH sessions omit from PATH.
python="/c/mozilla-build/python3/python3.exe"
if [ ! -x "$python" ]; then
    python=
    for candidate in python3 /usr/local/bin/python3 /opt/homebrew/bin/python3; do
        if command -v "$candidate" >/dev/null 2>&1 &&
            "$candidate" -c 'import sys; sys.exit(sys.version_info < (3, 10))' 2>/dev/null; then
            python="$candidate"
            break
        fi
    done
    [ -n "$python" ] || { echo "mach.sh: mach needs Python 3.10 or newer" >&2; exit 1; }
fi
# Every mozconfig builds with the project-owned Fenn branding; mirror it first.
"$python" "$project_root/scripts/Stage-FennBranding.py"
cd -- "$project_root/upstream/firefox"
"$python" mach "$@"
# A successful normal development build includes the default-off blocker.
# Release/Store admission is a separate gate; no staging on configure/test/package.
# The staging script is PowerShell and Windows-only so far.
if [[ "$windows" == 1 && "${1:-}" == "build" && "$mozconfig_name" == "mozconfig" && "${FENN_FRONTEND_ONLY:-0}" != 1 ]]; then
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$project_root/scripts/Stage-FennAdblock.ps1")"
fi
