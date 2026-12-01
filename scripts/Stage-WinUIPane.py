"""Stage the framework-dependent pane and opt-in shell peers beside fenn.exe.

Only the unpackaged bootstrapper is app-local; the shared Windows App SDK runtime
comes from the package graph or bootstrapper. Test outputs are never staged.
"""
import hashlib
import json
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import shutil
import struct
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "build/winui-pane/x64/Release"
DEST = ROOT / "build/firefox/dist/bin"
RECORD = ROOT / "artifacts/setup/winui-pane-staging.json"
SHELL_SOURCE = ROOT / "build/shell/x64/Release"
LINK_SOURCE = ROOT / "build/engine-link/x64/Release"
STAGED = ("FennPane.dll", "Microsoft.WindowsAppRuntime.Bootstrap.dll",
          "fenn-shell.exe", "fenn-shell.pri", "FennEngineLink.dll")


def production_sources(source_dir=SOURCE, shell_dir=SHELL_SOURCE, link_dir=LINK_SOURCE):
    return [source_dir / STAGED[0], source_dir / STAGED[1],
            shell_dir / STAGED[2], shell_dir / STAGED[3], link_dir / STAGED[4]]


def image_digest(path):
    """SHA-256 of a PE image without its certificate, its directory entry and checksum."""
    data = bytearray(path.read_bytes())
    if path.suffix.lower() == ".dll" and data[:2] == b"MZ":
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            raise ValueError(f"Invalid PE: {path}")
        optional = pe + 24
        if struct.unpack_from("<H", data, optional)[0] != 0x20B:
            raise ValueError(f"Expected x64 PE: {path}")
        security = optional + 112 + 4 * 8
        offset, size = struct.unpack_from("<II", data, security)
        if offset:
            if offset + size != len(data):
                raise ValueError(f"Unexpected certificate layout: {path}")
            del data[offset:]
        data[optional + 64:optional + 68] = bytes(4)
        data[security:security + 8] = bytes(8)
    return hashlib.sha256(data).hexdigest()


def _is_inside(path, root):
    """True when root is path or one of its parents. Compares file identity, not path text:
    Windows path equality ignores case, which can equate a case-only sibling on a case-sensitive volume."""
    return any(candidate.exists() and os.path.samefile(candidate, root) for candidate in (path, *path.parents))


def remove_self_contained_staging(dest_dir, record):
    """Delete the runtime files a self-contained staging copied into dest_dir.

    Its record lists the pane's whole runtime. ("preserved" only meant that a
    file already existed, which re-staging made true for all of them.) The record
    is only a local file, so every entry must resolve inside dest_dir before the
    first file is deleted. The final name must be a plain file name (no drive or
    stream qualifier); a final file symlink is removed as a link, never followed,
    and a directory symlink or junction is left alone (as far as the platform reports it:
    a broken directory link may look like a file link and be removed as a link).
    Metadata checks follow links, but only the link itself is ever unlinked; its referent is never deleted."""
    if record.is_symlink() or not record.is_file():
        return 0  # A record reached through a link is not read or trusted; staging replaces it.
    data = record.read_bytes()  # A read error propagates: the receipt may be valid.
    try:
        previous = json.loads(data.decode("utf-8"))  # Strict: malformed UTF-8 is invalid content, never repaired.
    except ValueError:  # Includes UnicodeDecodeError and JSONDecodeError.
        previous = None
    if not isinstance(previous, dict) or not isinstance(previous.get("files", []), list):
        # Not a staging record (for example a hardlink to another file): nothing to retire, nothing trusted.
        print(f"Ignoring {record}: it is not a usable staging record; staging will replace it.", file=sys.stderr)
        return 0
    root = dest_dir.resolve()
    targets = []
    for entry in previous.get("files", []):
        if not isinstance(entry, dict) or "imageSha256" not in entry:
            continue  # A framework-dependent record.
        name = entry.get("file")
        # Text checks first: resolving an anchored path (UNC, drive or root) can touch the network or disk.
        plain = (isinstance(name, str) and name and ":" not in name
                 and not PureWindowsPath(name).anchor and not PurePosixPath(name).anchor)
        target = dest_dir / name if plain else None
        parent = target.parent.resolve() if target else None
        if (target is None or target.name in ("", ".", "..") or "\\" in target.name or "/" in target.name
                or not _is_inside(parent, root)):
            raise ValueError(f"Staging record entry {name!r} is outside the staging directory {dest_dir}; "
                             f"nothing was deleted. Remove {record} if it is not trustworthy.")
        final = parent / target.name
        if final.parent != parent:
            raise ValueError(f"Staging record entry {name!r} is not a plain file name in {dest_dir}; "
                             f"nothing was deleted. Remove {record} if it is not trustworthy.")
        targets.append(final)
    removed = 0
    for target in targets:
        if target.is_symlink():
            if target.is_dir():
                continue  # A directory symlink or junction is not a runtime file.
        elif not target.is_file():
            continue
        target.unlink()
        removed += 1
        parent = target.parent
        while not os.path.samefile(parent, root) and parent.is_dir() and not any(parent.iterdir()):
            parent.rmdir()
            parent = parent.parent
    return removed


def copy_replacing(source, target):
    """Copy source to target without writing through a link at target.

    shutil.copyfile opens an existing destination for writing, which follows a symlink and writes
    through a hardlink, changing a file outside the staging directory. Remove the existing entry
    (a link or file; the link's referent is untouched) and create the file exclusively: "x" mode
    never follows a link and fails if something reappears between the two steps. As before, a
    killed run can leave a partial output, and a DLL loaded by a running process cannot be removed."""
    with source.open("rb") as stream:  # Open the source first: an unreadable one must not cost the existing output.
        if os.path.lexists(target):
            target.unlink()
        with target.open("xb") as output:
            shutil.copyfileobj(stream, output)


def write_record(record, text):
    """Write the staging record without following a link at its path.

    Path.write_text opens an existing path for writing, so a symlink there (even a dangling one)
    would redirect the write. Write an exclusively created sibling file and replace the entry; a
    failure keeps the previous record and removes the temporary file. The directory holding the
    record (artifacts/setup) is the trusted boundary: a link in its own path is not checked."""
    record.parent.mkdir(parents=True, exist_ok=True)
    descriptor, name = tempfile.mkstemp(dir=record.parent, prefix=f".{record.name}.", suffix=".tmp")
    temporary = Path(name)
    try:
        try:
            output = os.fdopen(descriptor, "w", encoding="utf-8")
        except BaseException:
            os.close(descriptor)  # Windows cannot delete a file that is still open.
            raise
        with output:
            output.write(text)
        os.replace(temporary, record)
    finally:
        temporary.unlink(missing_ok=True)


def stage(source_dir=SOURCE, dest_dir=DEST, record=RECORD, *, shell_dir=SHELL_SOURCE, link_dir=LINK_SOURCE):
    sources = production_sources(source_dir, shell_dir, link_dir)
    missing = [str(p) for p in sources if not p.is_file()]
    if missing:
        raise RuntimeError(f"Build the pane and shell peers first (Build-WinUIPane.ps1, Build-FennShellMilestone.ps1); missing {missing}")
    removed = remove_self_contained_staging(dest_dir, record)
    for source in sources:
        copy_replacing(source, dest_dir / source.name)
    write_record(record, json.dumps({
        "runtime": "Microsoft.WindowsAppRuntime.2 framework (bootstrapped when unpackaged)",
        "files": [{"file": p.name, "sha256": hashlib.sha256(p.read_bytes()).hexdigest()} for p in sources],
    }, indent=2))
    print(f"Staged {', '.join(STAGED)}; removed {removed} self-contained runtime files; record: {record}")


if __name__ == "__main__":
    stage()
