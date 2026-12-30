#!/usr/bin/env python3
"""Stage a target-validated OnionHEN plugin with a hashed package manifest."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:  # `python3 -I` drops the script directory
    sys.path.insert(0, str(_HERE))

from gtavmenu_tools.packaging import (  # noqa: E402
    README_USAGE,
    PackageError,
    check_plugin_build_config,
    package_manifest_path,  # noqa: F401 (part of this tool's API)
    stage_plugin_package,
)

REPO_ROOT = Path(__file__).resolve().parents[1]


def render_readme(title_id: str, content_version: str) -> str:
    return f"""# GTAV-Menu — OnionHEN

OnionHEN v0.0.13 plugin for GTA V Enhanced (**{title_id}, version {content_version}**).
The plugin watches for GTA V launches and injects the menu after Story Mode loads.

1. Copy `GTAV00001.elf` to `/data/OnionHEN/plugins/`.
2. In OnionHEN Toolbox, open **Payloads & Kernel → Plugins → GTAV Menu**. Enable **Running** to start
   watching now, or **Auto-start** to start watching when OnionHEN launches.
{README_USAGE}To stop or remove the plugin, disable `GTAV00001` in OnionHEN Toolbox before deleting its ELF.
"""


def validate_build_config(
    config: dict[str, object], target_manifest: dict[str, object], target: str
) -> dict[str, object]:
    return check_plugin_build_config(config, target_manifest, target, delivery="onionhen", label="OnionHEN")


def stage_package(
    *,
    plugin: Path,
    output: Path,
    plugin_id: str,
    version: str,
    target: str,
    target_manifest: Path,
    build_config: Path,
) -> dict[str, object]:
    return stage_plugin_package(
        repo_root=REPO_ROOT,
        plugin=plugin,
        output=output,
        plugin_id=plugin_id,
        version=version,
        target=target,
        target_manifest=target_manifest,
        build_config=build_config,
        delivery="onionhen",
        label="OnionHEN",
        suffix=".elf",
        readme=render_readme,
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plugin", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--plugin-id", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--target", required=True)
    parser.add_argument("--target-manifest", required=True, type=Path)
    parser.add_argument("--build-config", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        manifest = stage_package(
            plugin=args.plugin,
            output=args.output,
            plugin_id=args.plugin_id,
            version=args.version,
            target=args.target,
            target_manifest=args.target_manifest,
            build_config=args.build_config,
        )
    except (OSError, KeyError, TypeError, ValueError, json.JSONDecodeError, PackageError) as exc:
        parser.error(str(exc))
    print(f"staged {len(manifest['files'])} files to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
