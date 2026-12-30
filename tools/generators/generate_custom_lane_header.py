#!/usr/bin/env python3
"""Emit the per-target custom-lane address header from a reviewed JSON table.

Each constant becomes a ``#ifndef KNAME / #define KNAME value / #endif`` so a
command-line ``-D`` override wins.  Byte arrays become ``#ifndef`` guards around
a brace-initializer macro.  The header is data only — it enables nothing without
``GTAV_MENU_ENABLE_CUSTOM_PACKS``.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

CONST_KEYS = frozenset({"name", "file", "line", "value", "method", "confidence"})
ARRAY_KEYS = frozenset({"name", "file", "line", "hex", "len", "method", "confidence"})
# Confidence labels a relocation draft may carry that must never reach a build.
REFUSED_CONFIDENCE = frozenset({"low", "ambiguous", "missing", "conflict"})
PIN_BYTES = 32
IDENTIFIER_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
DEFAULT_MACRO_PREFIX = "GTAV_LANE_"
HEX_RE = re.compile(r"(?:[0-9a-f]{2})+")


class LaneValidationError(ValueError):
    """The lane JSON is not a well-formed, buildable table; ``problems`` lists every defect."""

    def __init__(self, source: Path, problems: list[str]) -> None:
        self.problems = problems
        super().__init__(f"{source}: invalid custom lane:\n" + "\n".join(f"  - {row}" for row in problems))


def _entry_problems(entry: object, kind: str, index: int, keys: frozenset[str]) -> list[str]:
    where = f"{kind}[{index}]"
    if not isinstance(entry, dict):
        return [f"{where} is not an object"]
    problems: list[str] = []
    name = entry.get("name")
    if isinstance(name, str):
        where = f"{kind}[{index}] {name}"
    if not isinstance(name, str) or not IDENTIFIER_RE.fullmatch(name):
        problems.append(f"{where}: name must be a C identifier")
    unknown = sorted(set(entry) - keys)
    if unknown:
        problems.append(f"{where}: unknown keys {unknown}")
    if not isinstance(entry.get("file"), str) or not entry["file"]:
        problems.append(f"{where}: file must be a non-empty string")
    line = entry.get("line")
    if line is not None and (isinstance(line, bool) or not isinstance(line, int) or line < 1):
        problems.append(f"{where}: line must be a positive integer")
    if "method" in entry and not isinstance(entry["method"], str):
        problems.append(f"{where}: method must be a string")
    if "confidence" in entry:
        confidence = entry["confidence"]
        if not isinstance(confidence, str) or not confidence:
            problems.append(f"{where}: confidence must be a non-empty string")
        elif confidence in REFUSED_CONFIDENCE:
            problems.append(f"{where}: confidence {confidence!r} needs review before it can be built")
    return problems


def _value_problems(entry: dict, index: int) -> list[str]:
    where = f"consts[{index}] {entry.get('name')}"
    value = entry.get("value")
    if isinstance(value, bool) or not isinstance(value, (str, int)):
        return [f"{where}: value must be a string or integer"]
    try:
        number = int(value, 0) if isinstance(value, str) else value
    except ValueError:
        return [f"{where}: value {value!r} is not an integer literal"]
    if not 0 <= number < 1 << 64:
        return [f"{where}: value {value!r} is outside 0..2^64-1"]
    return []


def _bytes_problems(entry: dict, index: int) -> list[str]:
    where = f"arrays[{index}] {entry.get('name')}"
    text = entry.get("hex")
    if not isinstance(text, str) or not HEX_RE.fullmatch(text):
        return [f"{where}: hex must be non-empty, lowercase and an even number of digits"]
    problems: list[str] = []
    size = len(text) // 2
    length = entry.get("len")
    if length is not None and (isinstance(length, bool) or length != size):
        problems.append(f"{where}: len {length!r} does not match the {size} hex bytes")
    name = entry.get("name")
    if isinstance(name, str) and name.endswith("_pin") and size != PIN_BYTES:
        problems.append(f"{where}: a _pin array must be {PIN_BYTES} bytes, not {size}")
    return problems


def validate_payload(payload: object, source: Path) -> None:
    """Refuse a lane table that would render a wrong or ambiguous header (raises LaneValidationError)."""
    if not isinstance(payload, dict):
        raise LaneValidationError(source, ["top level must be an object"])
    problems: list[str] = []
    unknown = sorted(set(payload) - {"target", "consts", "arrays"})
    if unknown:
        problems.append(f"unknown top-level keys {unknown}")
    if payload.get("target") != source.stem:
        problems.append(f"target {payload.get('target')!r} must equal the file stem {source.stem!r}")
    consts = payload.get("consts")
    arrays = payload.get("arrays")
    if not isinstance(consts, list) or not isinstance(arrays, list):
        raise LaneValidationError(source, [*problems, "consts and arrays must be lists"])
    seen: set[str] = set()
    for kind, entries, keys in (("consts", consts, CONST_KEYS), ("arrays", arrays, ARRAY_KEYS)):
        for index, entry in enumerate(entries):
            problems.extend(_entry_problems(entry, kind, index, keys))
            if not isinstance(entry, dict):
                continue
            name = entry.get("name")
            if isinstance(name, str):
                if name in seen:
                    problems.append(f"{kind}[{index}] {name}: duplicate name")
                seen.add(name)
            if kind == "consts":
                problems.extend(_value_problems(entry, index))
            else:
                problems.extend(_bytes_problems(entry, index))
    if problems:
        raise LaneValidationError(source, problems)


def _hex_literal(val: str, width: int = 0) -> str:
    n = int(val, 0) if isinstance(val, str) else val
    if width:
        return f"0x{n:0{width}x}"
    return hex(n)


def render_header(payload: dict, source: Path, macro_prefix: str = DEFAULT_MACRO_PREFIX) -> str:
    """Render the header; ``macro_prefix`` names the macros (another table must not reuse GTAV_LANE_)."""
    lines: list[str] = []
    lines.append("// AUTO-GENERATED by tools/generators/generate_custom_lane_header.py")
    lines.append(f"// Source: {source.absolute().relative_to(REPO_ROOT)}")
    lines.append("// Do not edit by hand.")
    lines.append("//")
    lines.append(f"// Custom-lane addresses for {payload['target']}.")
    lines.append(f"// {len(payload['consts'])} constants, {len(payload['arrays'])} byte arrays.")
    lines.append("")

    prev_file = None
    for c in payload["consts"]:
        if c["file"] != prev_file:
            if prev_file is not None:
                lines.append("")
            lines.append(f"// --- {c['file']} ---")
            prev_file = c["file"]

        name = c["name"]
        val = c["value"]
        n = int(val, 0) if isinstance(val, str) else val
        macro = f"{macro_prefix}{name}"
        lit = f"0x{n:x}u" if n < 65536 else f"0x{n:x}ull"
        lines.append(f"#ifndef {macro}")
        lines.append(f"#define {macro} {lit}")
        lines.append("#endif")

    lines.append("")
    lines.append("// --- byte arrays ---")
    prev_file = None
    for a in payload["arrays"]:
        if a["file"] != prev_file:
            if prev_file is not None:
                lines.append("")
            lines.append(f"// {a['file']}")
            prev_file = a["file"]

        name = a["name"]
        macro = f"{macro_prefix}{name}"
        hex_str = a["hex"]
        byte_vals = [f"0x{hex_str[i:i+2]}" for i in range(0, len(hex_str), 2)]
        init = ", ".join(byte_vals)
        lines.append(f"#ifndef {macro}")
        lines.append(f"#define {macro} {{{init}}}")
        lines.append("#endif")

    lines.append("")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--json-in",
        type=Path,
        required=True,
        help="Reviewed custom-lane JSON",
    )
    parser.add_argument(
        "--header-out",
        type=Path,
        required=True,
        help="Output C header path",
    )
    parser.add_argument(
        "--macro-prefix",
        default=DEFAULT_MACRO_PREFIX,
        help="Macro name prefix (default GTAV_LANE_; a research pin table uses its own so two "
        "force-included headers cannot silently override each other's #ifndef guards)",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Do not write; fail when --header-out differs from the header the JSON renders",
    )
    args = parser.parse_args(argv)

    if not IDENTIFIER_RE.fullmatch(args.macro_prefix):
        print(f"--macro-prefix {args.macro_prefix!r} is not a C identifier prefix", file=sys.stderr)
        return 1
    payload = json.loads(args.json_in.read_text())
    try:
        validate_payload(payload, args.json_in)
    except LaneValidationError as error:
        print(error, file=sys.stderr)
        return 1
    header = render_header(payload, args.json_in, args.macro_prefix)
    if args.check:
        current = args.header_out.read_text() if args.header_out.is_file() else None
        if current != header:
            print(f"{args.header_out} is stale; regenerate it from {args.json_in}", file=sys.stderr)
            return 1
        print(f"{args.header_out} matches {args.json_in}")
        return 0
    args.header_out.parent.mkdir(parents=True, exist_ok=True)
    args.header_out.write_text(header)
    print(f"Wrote {len(payload['consts'])} constants + {len(payload['arrays'])} arrays " f"to {args.header_out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
