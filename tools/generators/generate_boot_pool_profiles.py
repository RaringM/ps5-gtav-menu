#!/usr/bin/env python3
"""Emit the loader's per-target boot-pool profile headers from data/boot_pools.

Every target manifest with ``build.bootPools`` gets ``include/<build.bootPools.header>``: one
``GTAV_BOOT_POOL_PROFILE`` initializer built from the pins in ``build.bootPools.json`` (call site,
cave, config manager, stock values) and the growth policy shared by all targets
(``data/boot_pools/policy.json``). ``enabled`` mirrors ``build.features.bootPools``. A single-target
loader includes its target's header (make passes it as GTAV_BOOT_POOL_PROFILE_HEADER) and checks
the bound build pin's target id against the profile's. The universal registry renders the same
profile from ``gtavmenu_tools.boot_pool_profile``; this generator adds the full lane-schema review.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
for _path in (REPO_ROOT, REPO_ROOT / "tools"):
    if str(_path) not in sys.path:
        sys.path.insert(0, str(_path))

from generators.generate_custom_lane_header import LaneValidationError, validate_payload  # noqa: E402
from gtavmenu_tools import boot_pool_profile as profiles  # noqa: E402

ProfileError = profiles.BootPoolProfileError
POLICY = profiles.POLICY_PATH
TARGETS = REPO_ROOT / "data/targets"
KINDS = profiles.KINDS
ENTRIES_MAX = profiles.ENTRIES_MAX
CFG_OFFSET_MAX = profiles.CFG_OFFSET_MAX
REQUIRED_CONSTS = profiles.REQUIRED_CONSTS
render = profiles.render_target_header


def load_policy(path: Path = POLICY) -> list[dict]:
    return profiles.load_policy(path)


def _review(pins: dict, pins_path: Path) -> None:
    try:
        validate_payload(pins, pins_path)
    except LaneValidationError as exc:
        raise ProfileError(str(exc)) from exc


def profile_row(manifest_path: Path, policy: list[dict]) -> dict | None:
    return profiles.load_row(manifest_path, policy, review=_review)


def collect(targets: Path = TARGETS, policy_path: Path = POLICY) -> list[dict]:
    policy = load_policy(policy_path)
    rows = [row for path in sorted(targets.glob("*.json")) if (row := profile_row(path, policy))]
    ids = [row["targetId"] for row in rows]
    if len(ids) != len(set(ids)):
        raise ProfileError("two manifests share a target id")
    return rows


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail when a header is stale instead of writing")
    args = parser.parse_args(argv)
    try:
        rows = collect()
    except (OSError, KeyError, ValueError) as exc:
        print(f"generate_boot_pool_profiles: {exc}", file=sys.stderr)
        return 1
    stale = []
    for row in rows:
        path = REPO_ROOT / "include" / row["header"]
        header = render(row)
        if args.check:
            if not path.is_file() or path.read_text(encoding="utf-8") != header:
                stale.append(str(path.relative_to(REPO_ROOT)))
        else:
            path.write_text(header, encoding="utf-8")
            print(f"wrote {path.relative_to(REPO_ROOT)}")
    if stale:
        print(f"stale; run tools/generators/generate_boot_pool_profiles.py: {', '.join(stale)}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
