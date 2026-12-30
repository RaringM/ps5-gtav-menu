#!/usr/bin/env python3
"""Stage the stock etaHEN Toolbox plugin as a minimal install bundle."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:  # `python3 -I` drops the script directory
    sys.path.insert(0, str(_HERE))

from gtavmenu_tools.etahen import inspect_container  # noqa: E402
from gtavmenu_tools.packaging import (  # noqa: E402
    README_USAGE,
    PackageError,
    check_plugin_build_config,
    package_manifest_path,  # noqa: F401 (part of this tool's API)
    stage_plugin_package,
)

REPO_ROOT = Path(__file__).resolve().parents[1]


def render_readme(title_id: str, content_version: str) -> str:
    return f"""# GTAV-Menu — etaHEN

Toolbox-managed plugin for stock **etaHEN 2.5B or newer**, GTA V Enhanced
**{title_id}, version {content_version}**.

1. Copy `GTAV00001.plugin` to `/data/etaHEN/plugins/GTAV00001.plugin` on the PS5.
2. Open etaHEN Toolbox, select **Plugins**, and enable `GTAV00001` under **Running**. Enable
   **Auto-start** too if the menu should watch for GTA V after every etaHEN launch.
{README_USAGE}
To stop or update the plugin, disable **Auto-start** and **Running** in Toolbox. Toolbox stops its
visible process immediately; the embedded runtime then detects that shutdown, asks the menu worker
to stop, verifies the render callback and frame hook were restored, and exits. Wait until
`/data/GTAVMenu/daemon.lock` disappears before replacing or deleting the plugin file.

The helper runtime is embedded in `GTAV00001.plugin`; do not install a separate `GTAV00002` file.
"""


def validate_build_config(
    config: dict[str, object], target_manifest: dict[str, object], target: str
) -> dict[str, object]:
    return check_plugin_build_config(config, target_manifest, target, delivery="etahen", label="etaHEN")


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
    def check_plugin(path: Path) -> None:
        try:
            inspect_container(path.read_bytes(), expect_id=plugin_id, expect_version=version)
        except ValueError as exc:
            raise PackageError(f"invalid etaHEN plugin: {exc}") from exc

    return stage_plugin_package(
        repo_root=REPO_ROOT,
        plugin=plugin,
        output=output,
        plugin_id=plugin_id,
        version=version,
        target=target,
        target_manifest=target_manifest,
        build_config=build_config,
        delivery="etahen",
        label="etaHEN",
        suffix=".plugin",
        readme=render_readme,
        check_plugin=check_plugin,
        extra={"minimumEtaHENVersion": "2.5B", "toolboxShutdown": "supervisor-lease-cooperative-retirement"},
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
