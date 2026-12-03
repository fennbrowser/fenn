"""Summarize a profile's native fallback log.

Groups fenn-fallback.log by surface and reason, failures first, with each
reason's meaning and where to look (recorded in the log by the browser) and the
most common detail values, so a recurring fallback points at its cause.

    python scripts/Summarize-FennFallbackLog.py                 # newest Fenn profile
    python scripts/Summarize-FennFallbackLog.py <profile-or-log> --since 2026-11-17T15:00
    python scripts/Summarize-FennFallbackLog.py --json
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from collections import Counter
from pathlib import Path

LOG_NAME = "fenn-fallback.log"
ORDER = ["failure", "unknown", "layout", "limit", "opt-out", "designed"]


def default_log() -> Path | None:
    root = Path(os.environ.get("APPDATA", "")) / "Fenn" / "Firefox" / "Profiles"
    logs = [p / LOG_NAME for p in root.glob("*") if (p / LOG_NAME).is_file()]
    return max(logs, key=lambda p: p.stat().st_mtime, default=None)


def resolve(path: str | None) -> Path | None:
    if not path:
        return default_log()
    candidate = Path(path)
    return candidate / LOG_NAME if candidate.is_dir() else candidate


def parse(text: str) -> list[dict]:
    entries = []
    for line in text.splitlines():
        fields = line.split("\t")
        if len(fields) < 4 or fields[2] not in ("fallback", "restored"):
            continue
        fields += [""] * (7 - len(fields))
        details = {}
        for pair in fields[5].split(" "):
            key, sep, value = pair.partition("=")
            if sep and key:
                details[key] = value
        entries.append({"time": fields[0], "surface": fields[1], "state": fields[2],
                        "reason": fields[3], "kind": fields[4] or "unknown",
                        "details": details, "explanation": fields[6]})
    return entries


def summarize(entries: list[dict], since: str | None = None) -> list[dict]:
    groups: dict[tuple[str, str], dict] = {}
    for entry in entries:
        if since and entry["time"] < since:
            continue
        key = (entry["surface"], entry["reason"])
        group = groups.setdefault(key, {
            "surface": entry["surface"], "reason": entry["reason"], "kind": entry["kind"],
            "fallbacks": 0, "restored": 0, "first": entry["time"], "last": entry["time"],
            "explanation": "", "details": {}})
        if entry["state"] == "restored":
            group["restored"] += 1
            continue
        group["fallbacks"] += 1
        group["last"] = entry["time"]
        group["kind"] = entry["kind"]
        group["explanation"] = entry["explanation"] or group["explanation"]
        for name, value in entry["details"].items():
            group["details"].setdefault(name, Counter())[value] += 1
    rank = {kind: i for i, kind in enumerate(ORDER)}
    result = sorted(groups.values(),
                    key=lambda g: (rank.get(g["kind"], len(ORDER)), -g["fallbacks"]))
    for group in result:
        group["details"] = {name: dict(counts.most_common())
                            for name, counts in group["details"].items()}
    return result


def render(groups: list[dict], top: int = 5) -> str:
    if not groups:
        return "No fallbacks logged."
    out = []
    for g in groups:
        restored = f", restored {g['restored']}" if g["restored"] else ""
        out.append(f"[{g['kind']}] {g['surface']} / {g['reason']}: "
                   f"{g['fallbacks']} fallback(s){restored} ({g['first']} .. {g['last']})")
        if g["explanation"]:
            out.append(f"    {g['explanation']}")
        for name, counts in g["details"].items():
            shown = list(counts.items())[:top]
            more = f", +{len(counts) - top} more" if len(counts) > top else ""
            out.append(f"    {name}: " + ", ".join(f"{v} x{n}" for v, n in shown) + more)
    return "\n".join(out)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("path", nargs="?", help="profile directory or log file")
    parser.add_argument("--since", help="ISO time; ignore earlier entries")
    parser.add_argument("--json", action="store_true", help="print the groups as JSON")
    args = parser.parse_args(argv)
    log = resolve(args.path)
    if not log or not log.is_file():
        print(f"No {LOG_NAME} found{f' at {log}' if log else ''}.", file=sys.stderr)
        return 1
    text = log.read_text(encoding="utf-8", errors="replace")
    rotated = log.with_name(log.name + ".1")
    if rotated.is_file():
        text = rotated.read_text(encoding="utf-8", errors="replace") + text
    groups = summarize(parse(text), args.since)
    print(json.dumps(groups, indent=2) if args.json else f"{log}\n{render(groups)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
