#!/usr/bin/env python3
"""Generate a data-method boot-pool header from a target manifest's build.bootPools pins and policy."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

from gtavmenu_tools.boot_pool_data_profile import load_data_row, render_data_header  # noqa: E402


def render(root: Path, manifest_path: Path) -> tuple[Path, str]:
    row = load_data_row(manifest_path, root=root)
    return root / "include" / row["header"], render_data_header(row)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target-manifest", type=Path, required=True)
    parser.add_argument("--check", action="store_true", help="fail if the checked-in header is stale")
    args = parser.parse_args(argv)
    output, text = render(REPO_ROOT, args.target_manifest)
    if args.check:
        if not output.is_file() or output.read_text(encoding="utf-8") != text:
            print(f"stale boot-pool data header: {output.relative_to(REPO_ROOT)}", file=sys.stderr)
            return 1
        return 0
    output.write_text(text, encoding="utf-8")
    print(f"wrote {output.relative_to(REPO_ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
