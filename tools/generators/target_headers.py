#!/usr/bin/env python3
"""Regenerate, or check, every committed header generated from the target manifests.

    python3 tools/generators/target_headers.py                  write every header that is out of date
    python3 tools/generators/target_headers.py --check          fail when any header is out of date
    python3 tools/generators/target_headers.py --target STEM    only that target's headers
    python3 tools/generators/target_headers.py --refresh-hashes rewrite each manifest's build.*.sha256

(`make target-headers` and `make target-headers-check` run the first two.)

Each PS5 manifest (`data/targets/<stem>.json`) and PS4 manifest (`data/targets/ps4/<stem>.json`) names
its inputs under `build`: the native address table, script-global anchors and custom-lane constants,
each `{json, header, sha256}`. PS4 targets also have a loader-anchor, plugin, capability and boot-pool
header made from the manifest itself. The loader pin table and the PS5 boot-pool profiles cover every
target at once. Every header is rendered into a scratch folder first, so `--check` never writes.

After editing an input JSON, run `--refresh-hashes`, then this tool, then the tests.
"""

from __future__ import annotations

import argparse
import difflib
import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
INPUT_KEYS = ("nativeAddresses", "scriptGlobals", "customLane", "capabilities", "bootPools")
# build.<key> -> the generator that turns its JSON into its header (None: made from the manifest).
JSON_GENERATORS = {
    "nativeAddresses": "generate_feature_native_header.py",
    "scriptGlobals": "generate_script_globals_header.py",
    "customLane": "generate_custom_lane_header.py",
}
# PS4 headers rendered from the manifest itself; each writes its own fixed path.
PS4_MANIFEST_GENERATORS = (
    "generate_ps4_target_header.py",
    "generate_ps4_plugin_header.py",
    "generate_capability_header.py",
    "generate_boot_pool_data_header.py",
)


@dataclass(frozen=True)
class Target:
    stem: str
    platform: str  # "ps5" or "ps4"
    manifest: Path


def targets(root: Path = REPO_ROOT) -> list[Target]:
    found = [Target(p.stem, "ps5", p) for p in sorted((root / "data/targets").glob("*.json"))]
    found += [Target(p.stem, "ps4", p) for p in sorted((root / "data/targets/ps4").glob("*.json"))]
    return found


def build_inputs(target: Target) -> dict[str, dict]:
    build = json.loads(target.manifest.read_text(encoding="utf-8"))["build"]
    return {key: build[key] for key in INPUT_KEYS if isinstance(build.get(key), dict) and "json" in build[key]}


def run(script: str, *args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-I", str(HERE / script), *args], cwd=REPO_ROOT, capture_output=True, text=True
    )


def render_json_header(key: str, item: dict, scratch: Path) -> tuple[Path, str]:
    """(committed header path, rendered text) for one build.<key> JSON input."""
    out = scratch / Path(item["header"]).name
    result = run(JSON_GENERATORS[key], "--json-in", item["json"], "--header-out", str(out))
    if result.returncode != 0:
        raise RuntimeError(f"{JSON_GENERATORS[key]} {item['json']}: {result.stderr.strip() or result.stdout.strip()}")
    return REPO_ROOT / "include" / item["header"], out.read_text(encoding="utf-8")


def check_script(script: str, *args: str) -> bool:
    """True when a generator with its own --check finds its committed output current."""
    return run(script, *args, "--check").returncode == 0


def refresh_hashes(selected: list[Target]) -> int:
    changed = 0
    for target in selected:
        text = target.manifest.read_text(encoding="utf-8")
        data = json.loads(text)
        for key, item in build_inputs(target).items():
            actual = hashlib.sha256((REPO_ROOT / item["json"]).read_bytes()).hexdigest()
            if data["build"][key].get("sha256") != actual:
                data["build"][key]["sha256"] = actual
                print(f"{target.stem}: build.{key}.sha256 -> {actual[:16]}")
                changed += 1
        new = json.dumps(data, indent=2) + "\n"
        if new != text:
            target.manifest.write_text(new, encoding="utf-8")
    print(f"{changed} hash(es) refreshed")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="fail when a header is out of date; write nothing")
    parser.add_argument("--target", help="only this target stem (default: every target)")
    parser.add_argument("--refresh-hashes", action="store_true", help="rewrite build.*.sha256 from the input files")
    args = parser.parse_args(argv)
    selected = targets()
    if args.target:
        selected = [t for t in selected if t.stem == args.target]
        if not selected:
            parser.error(f"unknown target: {args.target}")
    if args.refresh_hashes:
        return refresh_hashes(selected)

    stale: list[str] = []
    with tempfile.TemporaryDirectory(prefix="gtavmenu-headers-") as name:
        scratch = Path(name)
        for target in selected:
            for key, item in build_inputs(target).items():
                if key not in JSON_GENERATORS:
                    continue
                committed, text = render_json_header(key, item, scratch)
                current = committed.read_text(encoding="utf-8") if committed.is_file() else ""
                if current != text:
                    stale.append(committed.relative_to(REPO_ROOT).as_posix())
                    if args.check:
                        diff = difflib.unified_diff(current.splitlines(), text.splitlines(), lineterm="", n=1)
                        print("\n".join(list(diff)[:12]), file=sys.stderr)
                    else:
                        shutil.copyfile(scratch / committed.name, committed)
            if target.platform == "ps4":
                for script in PS4_MANIFEST_GENERATORS:
                    manifest = ["--target-manifest", str(target.manifest.relative_to(REPO_ROOT))]
                    if not check_script(script, *manifest):
                        stale.append(f"{script} for {target.stem}")
                        if not args.check:
                            result = run(script, *manifest)
                            if result.returncode != 0:
                                raise RuntimeError(f"{script}: {result.stderr.strip()}")
        if not args.target:
            for script in ("emit_loader_pins.py", "generate_boot_pool_profiles.py"):
                if not check_script(script):
                    stale.append(script)
                    if not args.check and run(script).returncode != 0:
                        raise RuntimeError(f"{script} failed")
    if args.check and stale:
        print("out of date: " + ", ".join(stale), file=sys.stderr)
        print("regenerate with: make target-headers", file=sys.stderr)
        return 1
    print(
        f"{'updated' if stale and not args.check else 'current'}: {len(selected)} targets"
        + (f", {len(stale)} written" if stale and not args.check else "")
    )
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except RuntimeError as exc:
        print(f"target_headers: {exc}", file=sys.stderr)
        raise SystemExit(1) from None
