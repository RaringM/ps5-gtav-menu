#!/usr/bin/env python3
"""Generate a target's capability bitmap header from its manifest and capability policy.

python3 tools/generators/generate_capability_header.py --target-manifest data/targets/ps4/cusa00411-01.57.json
python3 tools/generators/generate_capability_header.py --target-manifest ... --check
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

from gtavmenu_tools.capabilities import build_report, capability_header, load_target  # noqa: E402


def render(root: Path, manifest_path: Path) -> tuple[Path, str]:
    manifest, policy, features = load_target(root, manifest_path)
    if policy["targetId"] != manifest["targetId"]:
        raise ValueError(f"capability policy names {policy['targetId']}, manifest names {manifest['targetId']}")
    capabilities = manifest["build"]["capabilities"]
    source = f"{capabilities['json']} + {manifest_path.resolve().relative_to(root)} build.features"
    output = root / "include" / capabilities["header"]
    return output, capability_header(build_report(policy, features, root), source)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--target-manifest", type=Path, required=True)
    parser.add_argument("--check", action="store_true", help="fail if the checked-in header is stale")
    args = parser.parse_args(argv)
    output, text = render(REPO_ROOT, args.target_manifest)
    if args.check:
        if not output.is_file() or output.read_text(encoding="utf-8") != text:
            print(f"stale capability header: {output.relative_to(REPO_ROOT)}", file=sys.stderr)
            return 1
        return 0
    output.write_text(text, encoding="utf-8")
    print(f"wrote {output.relative_to(REPO_ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
