#!/usr/bin/env python3
"""Stage the minimal standalone GTAVMenu production bundle."""

from __future__ import annotations

import argparse
import json
import shutil
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:  # `python3 -I` drops the script directory
    sys.path.insert(0, str(_HERE))

from gtavmenu_tools.io import sha256_file  # noqa: E402
from gtavmenu_tools.packaging import (  # noqa: E402
    README_USAGE,
    PackageError,
    config_mismatches,
    file_entry,
    fresh_directory,
    package_manifest_path,  # noqa: F401 (part of this tool's API)
    release_channel,
    source_commit,
    write_package_manifest,
)
from gtavmenu_tools.target_profile import expected_build_config, validate_manifest  # noqa: E402

REPO_ROOT = Path(__file__).resolve().parents[1]
DAEMON_NAME = "gtav-menu-daemon.elf"


def render_readme(title_id: str, content_version: str) -> str:
    return f"""# GTAV-Menu — Standalone

GTA V Enhanced (**{title_id}, version {content_version}**) mod menu daemon.
`{DAEMON_NAME}` watches for GTA V launches and injects the menu after Story Mode loads.

1. Copy the `GTAVMenu` folder to `/data/` on the PS5.
2. Deploy `{DAEMON_NAME}` with a PS5 payload manager before starting GTA V.
{README_USAGE}The daemon stays running and injects again after each GTA V relaunch. To stop it, create an empty
`/data/GTAVMenu/daemon.stop` file using FTP or a file manager; it exits after safely retiring the menu.
"""


def validate_build_config(config: dict[str, object], target: dict[str, object]) -> dict[str, object]:
    profile = validate_manifest(target)
    if (
        config.get("profile") != "production"
        or config.get("delivery") != "standalone"
        or config.get("target") != profile["stem"]
    ):
        raise PackageError("refusing to package a non-production or mismatched standalone build")
    mismatches = config_mismatches(config, expected_build_config(target, "standalone"))
    if mismatches:
        raise PackageError("unsafe standalone daemon build config: " + "; ".join(mismatches))
    return profile


def copy_entry(
    source: Path,
    destination: Path,
    package_root: Path,
    entries: list[dict[str, object]],
    *,
    role: str,
    remote: str | None = None,
) -> None:
    if not source.is_file():
        raise PackageError(f"required package input is missing: {source}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)
    entry = file_entry(destination, role=role, name=destination.relative_to(package_root).as_posix())
    if remote is not None:
        entry["remote"] = remote
    entries.append(entry)


def stage_package(
    *,
    output: Path,
    loader: Path,
    worker: Path,
    target_manifest: Path,
    build_config: Path,
) -> dict[str, object]:
    target = json.loads(target_manifest.read_text(encoding="utf-8"))
    config = json.loads(build_config.read_text(encoding="utf-8"))
    profile = validate_build_config(config, target)

    fresh_directory(output)
    entries: list[dict[str, object]] = []
    copy_entry(
        loader,
        output / DAEMON_NAME,
        output,
        entries,
        role="daemon",
    )
    copy_entry(
        worker,
        output / "GTAVMenu/gtav-menu-feature-menu.elf",
        output,
        entries,
        role="menu-worker",
        remote="/data/GTAVMenu/gtav-menu-feature-menu.elf",
    )
    readme_path = output / "README.md"
    readme_path.write_text(render_readme(str(profile["titleId"]), str(profile["contentVersion"])), encoding="utf-8")
    entries.append(file_entry(readme_path, role="documentation"))

    manifest = {
        "schemaVersion": 1,
        "kind": "gtavmenu-standalone-production",
        "releaseChannel": release_channel(profile),
        "target": profile["stem"],
        "targetChannel": profile["channel"],
        "targetId": target["targetId"],
        "titleId": target["titleId"],
        "contentId": target["contentId"],
        "contentVersion": target["contentVersion"],
        "profile": config["profile"],
        "delivery": config["delivery"],
        "sourceCommit": source_commit(REPO_ROOT),
        "daemonElfName": DAEMON_NAME,
        "workerElfPath": "/data/GTAVMenu/gtav-menu-feature-menu.elf",
        "primaryLaunchSurface": "generic PS5 payload launcher",
        "ps5debugDependency": False,
        "requiresHardwareValidation": True,
        "loaderLog": "/data/GTAVMenu/gtav-menu.log",
        "targetManifestSha256": sha256_file(target_manifest),
        "buildConfigSha256": sha256_file(build_config),
        "files": entries,
    }
    write_package_manifest(output, manifest)
    return manifest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--loader", required=True, type=Path)
    parser.add_argument("--worker", required=True, type=Path)
    parser.add_argument("--target-manifest", required=True, type=Path)
    parser.add_argument("--build-config", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        manifest = stage_package(
            output=args.output,
            loader=args.loader,
            worker=args.worker,
            target_manifest=args.target_manifest,
            build_config=args.build_config,
        )
    except (OSError, KeyError, TypeError, ValueError, json.JSONDecodeError, PackageError) as exc:
        parser.error(str(exc))
    print(f"staged {len(manifest['files'])} files to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
