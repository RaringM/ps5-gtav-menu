"""What the PS5 delivery packagers share (package_payload.py, package_etahen.py, package_onionhen.py).

Each packager validates its build config against the target manifest, stages its files into a fresh
directory and writes a hashed package manifest beside, not inside, that directory.
"""

from __future__ import annotations

import json
import shutil
import subprocess
from collections.abc import Callable
from pathlib import Path

from .io import sha256_file, write_json
from .target_profile import expected_build_config, validate_manifest


class PackageError(RuntimeError):
    """A package input is missing, invalid or does not match the production profile."""


def source_commit(repo_root: Path) -> str:
    """The checkout's HEAD commit, or "unknown" outside a git checkout."""
    result = subprocess.run(
        ["git", "rev-parse", "HEAD"],
        cwd=repo_root,
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
    )
    return result.stdout.strip() if result.returncode == 0 else "unknown"


def package_manifest_path(output: Path) -> Path:
    """Internal verification metadata kept beside, not inside, the user bundle."""
    return output.with_name(f"{output.name}.package-manifest.json")


def config_integer(config: dict[str, object], key: str) -> int:
    value = config.get(key)
    if not isinstance(value, (str, int)):
        raise PackageError(f"build config is missing {key}")
    try:
        return int(value, 0) if isinstance(value, str) else value
    except ValueError as exc:
        raise PackageError(f"build config has invalid {key}: {value}") from exc


def config_mismatches(config: dict[str, object], expected: dict[str, object]) -> list[str]:
    """`key=actual (expected value)` for every expected build-config value the build does not have."""
    mismatches: list[str] = []
    for key, value in expected.items():
        actual = config_integer(config, key) if isinstance(value, int) else config.get(key)
        if actual != value:
            mismatches.append(f"{key}={actual!r} (expected {value!r})")
    return mismatches


def release_channel(profile: dict[str, object]) -> str:
    return "local-publication-candidate" if profile["channel"] == "primary" else "local-development-candidate"


def file_entry(path: Path, *, role: str, name: str | None = None) -> dict[str, object]:
    return {
        "path": path.name if name is None else name,
        "role": role,
        "size": path.stat().st_size,
        "sha256": sha256_file(path),
    }


def fresh_directory(output: Path) -> None:
    """Replace OUTPUT with an empty directory."""
    if output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True)


def write_package_manifest(output: Path, manifest: dict[str, object]) -> None:
    write_json(package_manifest_path(output), manifest, sort_keys=True)


# The README lines every PS5 package shares: the last two install steps, the controls and the
# custom-asset requirement.
README_USAGE = """3. Start Story Mode in GTA V Enhanced.
4. When the “GTAVMenu injected” notification appears, press **R1 + D-pad Left** to open the menu.

Use D-pad Up/Down to move, Left/Right to change values, Cross to select, and Circle to go back.

Custom assets require 01.010.002 and the console `/data` shared with GTA through ShadowMountPlus
or the HEN setup. Without it the regular menu remains usable, with custom assets unavailable.
"""


def check_plugin_build_config(
    config: dict[str, object],
    target_manifest: dict[str, object],
    target: str,
    *,
    delivery: str,
    label: str,
) -> dict[str, object]:
    """The target profile of a HEN plugin build (DELIVERY etahen/onionhen, LABEL its name in messages)."""
    profile = validate_manifest(target_manifest)
    if config.get("profile") != "production" or config.get("delivery") != delivery or config.get("target") != target:
        raise PackageError(f"refusing to package a non-production or mismatched {label} build")
    if profile["stem"] != target:
        raise PackageError(f"target manifest identifies {profile['stem']}, expected {target}")
    mismatches = config_mismatches(config, expected_build_config(target_manifest, delivery))
    if mismatches:
        raise PackageError(f"unsafe {label} build config: " + "; ".join(mismatches))
    return profile


def stage_plugin_package(
    *,
    repo_root: Path,
    plugin: Path,
    output: Path,
    plugin_id: str,
    version: str,
    target: str,
    target_manifest: Path,
    build_config: Path,
    delivery: str,
    label: str,
    suffix: str,
    readme: Callable[[str, str], str],
    check_plugin: Callable[[Path], None] | None = None,
    extra: dict[str, object] | None = None,
) -> dict[str, object]:
    """Stage a HEN plugin bundle (the plugin and its README) and write its package manifest.

    REPO_ROOT is the checkout whose commit the manifest records, SUFFIX the staged plugin's extension, README renders the README from the title id and content
    version, CHECK_PLUGIN validates the plugin file and EXTRA adds delivery-specific manifest fields.
    """
    if not plugin.is_file() or not build_config.is_file() or not target_manifest.is_file():
        raise PackageError(f"required {label} package input is missing")
    if check_plugin is not None:
        check_plugin(plugin)
    config = json.loads(build_config.read_text(encoding="utf-8"))
    manifest_data = json.loads(target_manifest.read_text(encoding="utf-8"))
    profile = check_plugin_build_config(config, manifest_data, target, delivery=delivery, label=label)

    fresh_directory(output)
    staged_plugin = output / f"{plugin_id}{suffix}"
    shutil.copy2(plugin, staged_plugin)
    readme_path = output / "README.md"
    readme_path.write_text(
        readme(str(profile["titleId"]), str(profile["contentVersion"])),
        encoding="utf-8",
    )

    manifest = {
        "schemaVersion": 1,
        "kind": f"gtavmenu-{delivery}-production",
        "target": target,
        "targetId": manifest_data["targetId"],
        "titleId": manifest_data["titleId"],
        "contentId": manifest_data["contentId"],
        "contentVersion": manifest_data["contentVersion"],
        "profile": "production",
        "delivery": delivery,
        "pluginId": plugin_id,
        "version": version,
        **(extra or {}),
        "releaseChannel": release_channel(profile),
        "targetChannel": profile["channel"],
        "requiresHardwareValidation": True,
        "sourceCommit": source_commit(repo_root),
        "targetManifestSha256": sha256_file(target_manifest),
        "buildConfigSha256": sha256_file(build_config),
        "files": [
            file_entry(staged_plugin, role=f"{delivery}-plugin"),
            file_entry(readme_path, role="documentation"),
        ],
    }
    write_package_manifest(output, manifest)
    return manifest
