#!/usr/bin/env python3
"""Assemble, verify, and publish deterministic GTAV Menu release assets."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import stat
import subprocess
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path, PurePosixPath
from typing import NamedTuple, NoReturn

REPO_ROOT = Path(__file__).resolve().parents[1]
# `python3 -I tools/release.py` leaves the script's folder off sys.path; gtavmenu_tools lives there.
if str(REPO_ROOT / "tools") not in sys.path:
    sys.path.insert(0, str(REPO_ROOT / "tools"))

from gtavmenu_tools import ps4_build  # noqa: E402  (needs the path above)
from gtavmenu_tools.io import sha256_file  # noqa: E402
from gtavmenu_tools.release_targets import universal_targets  # noqa: E402
from write_build_version import RELEASE_TAG_RE as TAG_RE  # noqa: E402  (GTAV_RELEASE_VERSION takes a tag)

# The universal release targets in registry order: data/targets/*.json `release` blocks.
TARGETS = universal_targets()
ZIP_TIMESTAMP = (1980, 1, 1, 0, 0, 0)
# release-manifest.json's format: 4 has the PS4 plugin bundle, and ps4Plugin is always present.
SCHEMA_VERSION = 4
# The git remote of each platform: publish needs the tag there, at the release's source commit.
DEFAULT_REMOTES = {"forgejo": "origin", "github": "github"}

# The PS4 plugin bundle, GTAVMenu-PS4-plugin.zip: every shipped PS4 target's staged release package
# (make ps4-plugin-release-all writes build/pkg/<stem>/ps4-plugin/) verbatim in a folder named for its
# title and game version, plus a README, both hosts' plugins.ini examples and the bundle manifest at
# the top. A target ships once its data/targets/ps4/<stem>.json has a release block; plugins.ini picks
# each title's PRX by its section, and the PRX's own byte preflight is the exact build check.
PS4_ROOT = REPO_ROOT  # the tree data/targets/ps4/ is read from
PS4_PLUGIN_DELIVERY = "ps4-plugin"
PS4_PLUGIN_ASSET = "GTAVMenu-PS4-plugin.zip"
PS4_PLUGIN_KIND = "gtavmenu-ps4-plugin-hardware-candidate"
PS4_BUNDLE_KIND = "gtavmenu-ps4-plugin-bundle"
PS4_PLUGIN_SELF_MAGIC = bytes.fromhex("4f153d1d")
PS4_PLUGIN_MANIFEST = "package-manifest.json"
# A staged package's members besides its PRX (delivery.plugin), by role; package-manifest.json is the
# inventory itself.
PS4_PLUGIN_FILES = {
    "goldhen-plugins.ini.example": "installation-config",
    "nexhen-plugins.ini.example": "installation-config",
    "validation.json": "validation",
    "README.md": "instructions",
}
# The bundle's top-level members besides its package-manifest.json, by role.
PS4_BUNDLE_FILES = {
    "README.md": "instructions",
    "goldhen-plugins.ini.example": "installation-config",
    "nexhen-plugins.ini.example": "installation-config",
}


class ReleaseError(RuntimeError):
    pass


def fail(message: str) -> NoReturn:
    raise ReleaseError(message)


def load_json(path: Path) -> dict[str, object]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        fail(f"cannot read {path}: {exc}")
    if not isinstance(value, dict):
        fail(f"expected a JSON object: {path}")
    return value


def package_manifest_path(package_root: Path) -> Path:
    return package_root.with_name(f"{package_root.name}.package-manifest.json")


def safe_path(raw: object) -> str:
    if not isinstance(raw, str):
        fail("package file entry has no string path")
    path = PurePosixPath(raw)
    if not raw or path.is_absolute() or ".." in path.parts or raw != path.as_posix():
        fail(f"unsafe package path: {raw!r}")
    return raw


def target_metadata(target: str) -> dict[str, object]:
    if target not in TARGETS:
        fail(f"unsupported release target: {target}")
    manifest = load_json(REPO_ROOT / "data/targets" / f"{target}.json")
    title, version = target.split("-", 1)
    if manifest.get("titleId") != title.upper() or manifest.get("contentVersion") != version:
        fail(f"target manifest identity mismatch: {target}")
    channel = manifest["build"]["channel"]
    if channel not in ("primary", "development"):
        fail(f"unsupported target channel: {channel}")
    return {
        "target": target,
        "targetId": manifest["targetId"],
        "titleId": manifest["titleId"],
        "contentId": manifest["contentId"],
        "contentVersion": manifest["contentVersion"],
        "releaseChannel": "local-publication-candidate" if channel == "primary" else "local-development-candidate",
    }


def write_zip(output: Path, members: list[tuple[str, bytes, int]]) -> None:
    """A deterministic ZIP of (name, bytes, permission bits): sorted names, a fixed timestamp, Unix modes."""
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data, mode in sorted(members, key=lambda member: member[0]):
            info = zipfile.ZipInfo(name, ZIP_TIMESTAMP)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | mode) << 16
            archive.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)


def file_member(path: Path, name: str) -> tuple[str, bytes, int]:
    if path.is_symlink() or not path.is_file():
        fail(f"archive member is missing: {path}")
    return name, path.read_bytes(), stat.S_IMODE(path.stat().st_mode)


def deterministic_zip(source: Path, output: Path, *, archive_root: str | None, members: list[str]) -> None:
    write_zip(
        output,
        [
            file_member(source / relative, f"{archive_root}/{relative}" if archive_root else relative)
            for relative in members
        ],
    )


def json_text(value: object) -> str:
    return json.dumps(value, indent=2, sort_keys=True) + "\n"


def package_members(manifest: dict[str, object]) -> list[str]:
    entries = manifest["files"]
    assert isinstance(entries, list)
    return [safe_path(entry.get("path")) for entry in entries if isinstance(entry, dict)]


def git_output(*args: str) -> str:
    result = subprocess.run(["git", *args], cwd=REPO_ROOT, check=False, text=True, capture_output=True)
    if result.returncode != 0:
        fail(f"git {' '.join(args)} failed: {result.stderr.strip() or f'exit {result.returncode}'}")
    return result.stdout.strip()


def validate_tag(tag: str, *, require_head: bool = True) -> None:
    if not TAG_RE.fullmatch(tag):
        fail("release tag must begin with v and contain only letters, digits, dots, underscores, or hyphens")
    if require_head:
        head = git_output("rev-parse", "HEAD")
        tagged = git_output("rev-list", "-n", "1", tag)
        if tagged != head:
            fail(f"tag {tag} resolves to {tagged}, but HEAD is {head}")


def ps4_manifest_path(target: str) -> Path:
    return PS4_ROOT / "data/targets/ps4" / f"{target}.json"


def ps4_shipped_targets() -> tuple[str, ...]:
    """The PS4 targets the bundle ships, in release order, once the targets pass their cross-checks
    (distinct titles, versions, console identities and PRX file names)."""
    problems = ps4_build.validate_targets(PS4_ROOT)
    if problems:
        fail("PS4 target manifests conflict: " + "; ".join(problems))
    return ps4_build.shipped_targets(PS4_ROOT)


def ps4_plugin_identity(target: str) -> dict[str, object]:
    """A PS4 target's identity, read from its target manifest."""
    path = ps4_manifest_path(target)
    manifest = load_json(path)
    title, version = target.split("-", 1)
    if (
        manifest.get("platform") != "ps4"
        or manifest.get("targetId") != target
        or manifest.get("titleId") != title.upper()
        or manifest.get("contentVersion") != version
    ):
        fail(f"PS4 target manifest identity mismatch: {target}")
    return {
        "targetId": manifest["targetId"],
        "titleId": manifest["titleId"],
        "contentId": manifest["contentId"],
        "contentVersion": manifest["contentVersion"],
        "targetManifestSha256": sha256_file(path),
    }


def ps4_folder(identity: dict[str, object]) -> str:
    """A target's folder in the bundle: its title ID and game version, e.g. CUSA00411-01.57."""
    return f"{identity['titleId']}-{identity['contentVersion']}"


def ps4_plugin_layout(target: str) -> dict[str, str]:
    """A staged package's members by role, its PRX (named by delivery.plugin) first."""
    return {ps4_build.plugin_file(target, PS4_ROOT): "ps4-plugin", **PS4_PLUGIN_FILES}


def ps4_plugin_llvm_major(target: str) -> int:
    """The LLVM major the PS4 target manifest pins for the plugin build (build.toolchain.llvmMajor)."""
    manifest = load_json(ps4_manifest_path(target))
    build = manifest.get("build")
    toolchain = build.get("toolchain") if isinstance(build, dict) else None
    major = toolchain.get("llvmMajor") if isinstance(toolchain, dict) else None
    if not isinstance(major, int) or isinstance(major, bool):
        fail(f"PS4 target manifest pins no LLVM major: {target}")
    return major


def verify_ps4_plugin_toolchain(validation: dict, target: str) -> None:
    """The validation report names the pinned OpenOrbis files and the pinned LLVM's compiler and linker."""
    from inspect_ps4_plugin import OPENORBIS_SHA256

    toolchain = validation.get("toolchain")
    open_orbis = toolchain.get("openOrbis") if isinstance(toolchain, dict) else None
    if not isinstance(open_orbis, dict) or open_orbis.get("files") != OPENORBIS_SHA256:
        fail("PS4 plugin was not built with the pinned OpenOrbis v0.5.4 toolchain")
    major = ps4_plugin_llvm_major(target)
    compiler = toolchain.get("compiler")
    lines = [line for line in compiler if isinstance(line, str)] if isinstance(compiler, list) else []
    # Vendors may prefix both lines ("Ubuntu clang version 20.1.8 ...", "Linker: Ubuntu LLD 20.1.8").
    clang = re.compile(rf"(?:^|\s)clang version {major}\.")
    lld = re.compile(rf"^Linker:(?:.*\s)?LLD {major}\.")
    if not any(clang.search(line) for line in lines) or not any(lld.search(line) for line in lines):
        fail(f"PS4 plugin was not compiled and linked by LLVM {major}: {compiler}")


def verify_ps4_plugin_package(package_root: Path, target: str, *, source_commit: str) -> dict[str, object]:
    """One target's staged PS4 plugin release package: full boot pools, a clean source at source_commit,
    the exact inventory, a validation report naming this PRX, and the pinned toolchains."""
    identity = ps4_plugin_identity(target)
    layout = ps4_plugin_layout(target)
    plugin = next(iter(layout))
    manifest = load_json(package_root / PS4_PLUGIN_MANIFEST)
    required = {
        "schemaVersion": 1,
        "kind": PS4_PLUGIN_KIND,
        "targetId": identity["targetId"],
        "titleId": identity["titleId"],
        "contentVersion": identity["contentVersion"],
        "bootPoolsMode": "full",
        "probeBuild": False,
        "sourceCommit": source_commit,
        "sourceDirty": False,
        "targetManifestSha256": identity["targetManifestSha256"],
    }
    for key, expected in required.items():
        if manifest.get(key) != expected:
            fail(f"PS4 plugin package {target} has {key}={manifest.get(key)!r}, expected {expected!r}")
    entries = manifest.get("files")
    if not isinstance(entries, list) or not entries:
        fail(f"PS4 plugin package {target} has no file inventory")
    declared = {}
    for entry in entries:
        if not isinstance(entry, dict):
            fail(f"PS4 plugin package {target} contains a malformed file entry")
        relative = safe_path(entry.get("path"))
        if relative in declared:
            fail(f"PS4 plugin package {target} declares {relative} more than once")
        declared[relative] = entry.get("role")
        member = package_root / relative
        if member.is_symlink() or not member.is_file():
            fail(f"PS4 plugin package {target} member is missing: {relative}")
        if entry.get("size") != member.stat().st_size or entry.get("sha256") != sha256_file(member):
            fail(f"PS4 plugin package {target} hash/size mismatch: {relative}")
    if declared != layout:
        fail(f"PS4 plugin package {target} has an unexpected layout: {declared}")
    actual = {path.relative_to(package_root).as_posix() for path in package_root.rglob("*") if not path.is_dir()}
    if actual != set(layout) | {PS4_PLUGIN_MANIFEST}:
        fail(f"PS4 plugin package {target} inventory mismatch: {sorted(actual)}")
    from inspect_ps4_plugin import ValidationError, boot_pools_mode

    prx = package_root / plugin
    prx_bytes = prx.read_bytes()
    if prx_bytes[:4] != PS4_PLUGIN_SELF_MAGIC:
        fail(f"PS4 plugin PRX {plugin} is not a fake SELF")
    # The mode the PRX was built with, from its own marker: the manifest and report only claim it.
    try:
        built_mode = boot_pools_mode(prx_bytes, f"PS4 plugin PRX {plugin}")
    except ValidationError as exc:
        fail(str(exc))
    if built_mode != "full":
        fail(f"PS4 plugin PRX {plugin} was built with boot pools {built_mode}, not full")
    validation = load_json(package_root / "validation.json")
    artifacts = validation.get("artifacts")
    prx_record = artifacts.get("prx") if isinstance(artifacts, dict) else None
    if (
        validation.get("kind") != "gtavmenu-ps4-plugin-validation"
        or validation.get("targetId") != identity["targetId"]
        or validation.get("bootPoolsMode") != "full"
        or validation.get("probeBuild") is not False
        or not isinstance(prx_record, dict)
        or prx_record.get("sha256") != sha256_file(prx)
    ):
        fail(f"PS4 plugin validation report does not match its PRX: {target}")
    verify_ps4_plugin_toolchain(validation, target)
    return manifest


class PS4Bundle(NamedTuple):
    """The PS4 plugin ZIP before it is written: its members, its manifest, each target's package manifest."""

    members: list[tuple[str, bytes, int]]
    manifest: dict[str, object]
    packages: list[dict[str, object]]


def ps4_bundle(packages: list[tuple[str, Path]], *, source_commit: str) -> PS4Bundle:
    """Verify each (target, staged package) in release order and lay out the bundle around them."""
    from package_ps4_plugin import bundle_readme, ini_example

    members, rows, manifests = [], [], []
    for target, root in packages:
        if not root.is_dir():
            fail(f"PS4 plugin package {target} is missing: {root} (make ps4-plugin-release-all builds it)")
        manifests.append(verify_ps4_plugin_package(root, target, source_commit=source_commit))
        identity = ps4_plugin_identity(target)
        folder = ps4_folder(identity)
        layout = ps4_plugin_layout(target)
        plugin = next(iter(layout))
        members += [file_member(root / name, f"{folder}/{name}") for name in [*layout, PS4_PLUGIN_MANIFEST]]
        rows.append(
            {
                **identity,
                "folder": folder,
                "plugin": plugin,
                "prxSha256": sha256_file(root / plugin),
                "packageManifestSha256": sha256_file(root / PS4_PLUGIN_MANIFEST),
            }
        )
    sections = [(str(row["titleId"]), str(row["plugin"])) for row in rows]
    texts = {
        "README.md": bundle_readme(rows),
        "goldhen-plugins.ini.example": ini_example("goldhen", sections),
        "nexhen-plugins.ini.example": ini_example("nexhen", sections),
    }
    files = []
    for name, role in PS4_BUNDLE_FILES.items():
        data = texts[name].encode("utf-8")
        members.append((name, data, 0o644))
        files.append({"path": name, "role": role, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()})
    manifest = {
        "schemaVersion": 1,
        "kind": PS4_BUNDLE_KIND,
        "sourceCommit": source_commit,
        "targets": rows,
        "files": files,
    }
    members.append((PS4_PLUGIN_MANIFEST, json_text(manifest).encode("utf-8"), 0o644))
    return PS4Bundle(members, manifest, manifests)


def ps4_plugin_bundle(package_root: Path, *, source_commit: str) -> PS4Bundle:
    """The bundle of every shipped PS4 target's staged package under package_root, verified."""
    targets = ps4_shipped_targets()
    return ps4_bundle(
        [(target, package_root / target / PS4_PLUGIN_DELIVERY) for target in targets], source_commit=source_commit
    )


def write_ps4_plugin(output: Path, bundle: PS4Bundle) -> dict[str, object]:
    """Write the bundle ZIP and return its release-manifest.json entry."""
    archive = output / PS4_PLUGIN_ASSET
    write_zip(archive, bundle.members)
    return {
        "delivery": PS4_PLUGIN_DELIVERY,
        "file": PS4_PLUGIN_ASSET,
        "size": archive.stat().st_size,
        "sha256": sha256_file(archive),
        "sourceCommit": bundle.manifest["sourceCommit"],
        "bootPoolsMode": "full",
        "packageManifest": bundle.manifest,
        "targetPackages": bundle.packages,
    }


def verify_ps4_plugin_artifact(assets: Path, entry: object, *, source_commit: str) -> None:
    """Re-verify a released PS4 plugin bundle from its bytes: each folder as a staged package, and the
    top-level files as exactly what assembly writes."""
    if not isinstance(entry, dict):
        fail("malformed PS4 plugin release entry")
    required = {
        "delivery": PS4_PLUGIN_DELIVERY,
        "file": PS4_PLUGIN_ASSET,
        "sourceCommit": source_commit,
        "bootPoolsMode": "full",
    }
    if any(entry.get(key) != value for key, value in required.items()):
        fail("PS4 plugin release entry name, provenance, or mode mismatch")
    path = assets / PS4_PLUGIN_ASSET
    if path.is_symlink() or not path.is_file():
        fail(f"release asset missing: {PS4_PLUGIN_ASSET}")
    if path.stat().st_size != entry.get("size") or sha256_file(path) != entry.get("sha256"):
        fail(f"release asset hash/size mismatch: {PS4_PLUGIN_ASSET}")
    targets = ps4_shipped_targets()
    folders = {target: ps4_folder(ps4_plugin_identity(target)) for target in targets}
    expected = set(PS4_BUNDLE_FILES) | {PS4_PLUGIN_MANIFEST}
    for target in targets:
        expected |= {f"{folders[target]}/{name}" for name in [*ps4_plugin_layout(target), PS4_PLUGIN_MANIFEST]}
    with tempfile.TemporaryDirectory(prefix="gtavmenu-release-verify-") as temporary:
        root = Path(temporary)
        try:
            with zipfile.ZipFile(path) as archive:
                infos = archive.infolist()
                if len(infos) != len(expected) or {info.filename for info in infos} != expected:
                    fail(f"unexpected PS4 plugin archive layout: {sorted(info.filename for info in infos)}")
                for info in infos:
                    mode = info.external_attr >> 16
                    if stat.S_ISLNK(mode) or info.is_dir():
                        fail(f"unsafe PS4 plugin archive member: {info.filename}")
                    member = root / info.filename
                    member.parent.mkdir(parents=True, exist_ok=True)
                    member.write_bytes(archive.read(info))
        except zipfile.BadZipFile as exc:
            fail(f"invalid release archive {PS4_PLUGIN_ASSET}: {exc}")
        bundle = ps4_bundle([(target, root / folders[target]) for target in targets], source_commit=source_commit)
        for name, data, _ in bundle.members:
            if "/" not in name and (root / name).read_bytes() != data:
                fail(f"{PS4_PLUGIN_ASSET} {name} is not what assembly writes")
    if bundle.manifest != entry.get("packageManifest") or bundle.packages != entry.get("targetPackages"):
        fail("PS4 plugin release entry does not match its archive")


def universal_layouts() -> dict[str, dict[str, str]]:
    """Each universal delivery's archive members and their roles."""
    from gtavmenu_tools.universal_package import LAYOUTS

    return LAYOUTS


def verify_universal_package(root: Path, manifest: dict, *, delivery: str, source_commit: str) -> None:
    """The full universal production contract for one delivery (gtavmenu_tools.universal_package)."""
    from gtavmenu_tools.universal_package import verify_package

    verify_package(root, manifest, delivery=delivery, source_commit=source_commit)


def worker_inventory(manifest: dict) -> list[dict]:
    """A universal package's embedded workers, without their delivery-specific offsets."""
    return [
        {key: value for key, value in entry.items() if key != "worker"}
        | {"worker": {key: value for key, value in entry["worker"].items() if key != "offset"}}
        for entry in manifest["supportedTargets"]
    ]


def newest_ps5_firmware() -> int:
    """The newest firmware the pinned PS5 SDK starts on (tools/ci/toolchains.env)."""
    text = (REPO_ROOT / "tools/ci/toolchains.env").read_text(encoding="utf-8")
    match = re.search(r"^PS5_SDK_NEWEST_FIRMWARE=(0x[0-9a-f]{8})$", text, re.M)
    if match is None:
        fail("tools/ci/toolchains.env has no PS5_SDK_NEWEST_FIRMWARE")
    return int(match[1], 16)


def verify_sdk_firmware(root: Path, manifest: dict) -> None:
    """The SDK's startup compares the console's firmware with each version it knows and exits without a
    message on any other, so a program built with an older SDK lacks the newest version's number."""
    newest = newest_ps5_firmware()
    for entry in manifest["files"]:
        if entry["role"] == "documentation":
            continue
        if newest.to_bytes(4, "little") not in (root / entry["path"]).read_bytes():
            fail(f"{entry['path']} was built with a PS5 SDK that does not know firmware 0x{newest:08x}")


def verify_universal_packages(package_root: Path) -> list[tuple[str, Path, dict]]:
    """Every universal delivery under package_root, verified at HEAD, built with the pinned SDK's firmware
    support and sharing one worker inventory."""
    commit = git_output("rev-parse", "HEAD")
    packages = []
    for delivery in universal_layouts():
        root = package_root / "universal" / delivery
        manifest = load_json(package_manifest_path(root))
        verify_universal_package(root, manifest, delivery=delivery, source_commit=commit)
        verify_sdk_firmware(root, manifest)
        if [entry.get("target") for entry in manifest["supportedTargets"]] != list(TARGETS):
            fail(f"universal {delivery} package does not embed the release targets in order")
        packages.append((delivery, root, manifest))
    # A mixed worker inventory across delivery wrappers is never a single release.
    inventories = [worker_inventory(manifest) for _, _, manifest in packages]
    if any(inventory != inventories[0] for inventory in inventories[1:]):
        fail("universal deliveries contain different worker inventories")
    return packages


def assemble(tag: str, output: Path, package_root: Path, *, ps4_plugin: bool = True) -> Path:
    """Write the release from the staged packages: the universal ZIPs, the PS4 plugin bundle (unless
    ps4_plugin is False, recorded as ps4Plugin: null), release-manifest.json and SHA256SUMS."""
    validate_tag(tag)
    if output.exists() and any(output.iterdir()):
        fail(f"release output must be empty: {output}")
    packages = verify_universal_packages(package_root)
    commit = git_output("rev-parse", "HEAD")
    # Every package is verified before any release asset is written.
    bundle = ps4_plugin_bundle(package_root, source_commit=commit) if ps4_plugin else None
    output.mkdir(parents=True, exist_ok=True)
    artifacts = []
    for delivery, root, manifest in packages:
        name = f"GTAVMenu-universal-{delivery}.zip"
        archive = output / name
        deterministic_zip(root, archive, archive_root=None, members=package_members(manifest))
        artifacts.append(
            {
                "delivery": delivery,
                "file": name,
                "size": archive.stat().st_size,
                "sha256": sha256_file(archive),
                "packageManifest": manifest,
            }
        )
    manifest = {
        "schemaVersion": SCHEMA_VERSION,
        "tag": tag,
        "targets": [target_metadata(target) for target in TARGETS],
        "sourceCommit": commit,
        "requiresHardwareValidation": True,
        "artifacts": artifacts,
        "ps4Plugin": None,
    }
    files = [entry["file"] for entry in artifacts]
    if bundle is not None:
        manifest["ps4Plugin"] = write_ps4_plugin(output, bundle)
        files.append(PS4_PLUGIN_ASSET)
    manifest_path = output / "release-manifest.json"
    manifest_path.write_text(json_text(manifest), encoding="utf-8")
    checksum_paths = sorted([manifest_path, *(output / name for name in files)])
    (output / "SHA256SUMS").write_text(
        "".join(f"{sha256_file(path)}  {path.name}\n" for path in checksum_paths), encoding="utf-8"
    )
    return output


def verify_release(tag: str, assets: Path, *, ps4_plugin: bool = True) -> dict:
    """Re-verify an assembled release from its bytes: every archive, its package proofs and the
    checksums. The PS4 plugin bundle must be there unless ps4_plugin is False, and then must not."""
    layouts = universal_layouts()
    manifest = load_json(assets / "release-manifest.json")
    commit = git_output("rev-parse", "HEAD")
    required = {
        "schemaVersion": SCHEMA_VERSION,
        "tag": tag,
        "sourceCommit": commit,
        "targets": [target_metadata(target) for target in TARGETS],
        "requiresHardwareValidation": True,
    }
    if any(manifest.get(key) != value for key, value in required.items()):
        fail("release manifest schema, target inventory, tag, or source commit mismatch")
    entries = manifest.get("artifacts")
    if not isinstance(entries, list) or len(entries) != len(layouts):
        fail("universal release artifact inventory mismatch")
    seen, inventories = set(), []
    for entry in entries:
        if not isinstance(entry, dict) or entry.get("delivery") not in layouts:
            fail("malformed universal release artifact")
        delivery = entry["delivery"]
        name = f"GTAVMenu-universal-{delivery}.zip"
        if entry.get("file") != name or name in seen:
            fail("unexpected or duplicate universal release artifact")
        seen.add(name)
        path = assets / name
        if path.is_symlink() or not path.is_file():
            fail(f"release asset missing: {name}")
        if path.stat().st_size != entry.get("size") or sha256_file(path) != entry.get("sha256"):
            fail(f"release asset hash/size mismatch: {name}")
        package = entry.get("packageManifest")
        if not isinstance(package, dict):
            fail("universal release artifact has no package proof")
        with tempfile.TemporaryDirectory(prefix="gtavmenu-release-verify-") as temporary:
            root = Path(temporary)
            try:
                with zipfile.ZipFile(path) as archive:
                    infos = archive.infolist()
                    if len(infos) != len(layouts[delivery]) or {info.filename for info in infos} != set(
                        layouts[delivery]
                    ):
                        fail(f"unexpected universal archive layout: {name}")
                    for info in infos:
                        mode = info.external_attr >> 16
                        if stat.S_ISLNK(mode) or info.is_dir():
                            fail(f"unsafe universal archive member: {info.filename}")
                        (root / info.filename).write_bytes(archive.read(info))
            except zipfile.BadZipFile as exc:
                fail(f"invalid release archive {name}: {exc}")
            verify_universal_package(root, package, delivery=delivery, source_commit=commit)
        inventories.append(worker_inventory(package))
    if any(inventory != inventories[0] for inventory in inventories[1:]):
        fail("universal deliveries contain different worker inventories")
    names = seen | {"release-manifest.json", "SHA256SUMS"}
    if "ps4Plugin" not in manifest:
        fail("release manifest does not record its PS4 plugin (ps4Plugin)")
    if manifest["ps4Plugin"] is None:
        if ps4_plugin:
            fail("release has no PS4 plugin; pass --no-ps4-plugin to accept a release without it")
    elif not ps4_plugin:
        fail("release ships the PS4 plugin, but --no-ps4-plugin was given")
    else:
        verify_ps4_plugin_artifact(assets, manifest["ps4Plugin"], source_commit=commit)
        names.add(PS4_PLUGIN_ASSET)
    if {path.name for path in assets.iterdir()} != names or any((assets / name).is_symlink() for name in names):
        fail("release asset inventory mismatch")
    checksums = "".join(
        f"{sha256_file(path)}  {path.name}\n" for path in sorted(assets / name for name in names - {"SHA256SUMS"})
    )
    if (assets / "SHA256SUMS").read_text(encoding="utf-8") != checksums:
        fail("release checksums mismatch")
    return manifest


def request_json(
    url: str,
    *,
    token: str,
    method: str = "GET",
    payload: dict[str, object] | None = None,
    data: bytes | None = None,
    content_type: str = "application/json",
    missing_ok: bool = False,
) -> dict[str, object] | None:
    """One release API call. With missing_ok, a 404 answers None instead of failing."""
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
    request = urllib.request.Request(url, data=data, method=method)
    request.add_header("Authorization", f"Bearer {token}")
    request.add_header("Accept", "application/json")
    if data is not None:
        request.add_header("Content-Type", content_type)
    try:
        with urllib.request.urlopen(request, timeout=120) as response:
            raw = response.read()
    except urllib.error.HTTPError as exc:
        if missing_ok and exc.code == 404:
            return None
        detail = exc.read().decode("utf-8", "replace")
        fail(f"release API {method} {url} failed ({exc.code}): {detail}")
    value = json.loads(raw or b"{}")
    if not isinstance(value, dict):
        fail(f"release API returned a non-object for {method} {url}")
    return value


def release_body(tag: str, manifest: dict[str, object], highlights: str = "") -> str:
    """The release notes: what the release is for, its highlights, then how to choose a download."""
    versions = ", ".join(f"{item['titleId']} v{item['contentVersion']}" for item in manifest["targets"])
    paragraphs = [f"GTAVMenu {tag} for {versions}."]
    if highlights:
        paragraphs.append(highlights)
    paragraphs.append(
        "Choose the Universal ZIP for standalone, OnionHEN, or etaHEN. The runtime selects the supported "
        "title/build automatically. Each archive contains its runtime and setup README. SHA-256 checksums "
        "and source provenance are provided separately. Rebuilt artifacts require on-hardware validation."
    )
    plugin = manifest.get("ps4Plugin")
    if isinstance(plugin, dict):
        games = ", ".join(f"{row['titleId']} v{row['contentVersion']}" for row in plugin["packageManifest"]["targets"])
        paragraphs.append(
            f"{plugin['file']}: the PS4 Legacy plugin for {games} (GoldHEN 2.3+ or nexHEN PS4 v1.00), "
            "one folder per game version. Its README installs it under either host."
        )
    return "\n\n".join(paragraphs)


def tag_highlights(tag: str) -> str:
    """The body of the annotated tag's message (after its subject line); a lightweight tag has none."""
    if git_output("tag", "-l", "--format=%(objecttype)", tag) != "tag":
        return ""
    return git_output("tag", "-l", "--format=%(contents:body)", tag)


def release_highlights(tag: str, *, notes: Path | None = None, no_notes: bool = False) -> str:
    """The release notes' highlights: --notes FILE, else the annotated tag's body. Without either,
    publishing is refused unless no_notes says to publish the fixed text alone."""
    if no_notes:
        return ""
    if notes is not None:
        try:
            text = notes.read_text(encoding="utf-8").strip()
        except OSError as exc:
            fail(f"cannot read release notes {notes}: {exc}")
        if not text:
            fail(f"release notes file is empty: {notes}")
        return text
    text = tag_highlights(tag)
    if not text:
        fail(
            f"no release highlights: the annotated tag {tag} has no message body; "
            "write them there or in --notes FILE, or pass --no-notes"
        )
    return text


def check_remote_tag(remote: str, tag: str, commit: str) -> None:
    """The tag must be on the remote, at the release's source commit, and be the same tag object as the
    local one the highlights come from."""
    ref = f"refs/tags/{tag}"
    refs = {}
    for line in git_output("ls-remote", "--tags", remote, ref, f"{ref}^{{}}").splitlines():
        sha, _, name = line.partition("\t")
        refs[name] = sha
    if ref not in refs:
        fail(f"tag {tag} is not on the {remote} remote; push it first")
    # An annotated tag's peeled line names its commit; a lightweight tag names the commit itself.
    tagged = refs.get(f"{ref}^{{}}", refs[ref])
    if tagged != commit:
        fail(f"tag {tag} on {remote} is at {tagged}, but the release was built from {commit}")
    local = git_output("rev-parse", ref)
    if local != refs[ref]:
        fail(f"the local tag {tag} ({local}) is not the one on {remote} ({refs[ref]})")


def api_settings(platform: str) -> tuple[str, str, str]:
    """(token, repository, API base URL) for the platform, from the environment."""
    if platform == "github":
        token = os.environ.get("GITHUB_TOKEN", "")
        repository = os.environ.get("GITHUB_REPOSITORY", "")
        server = os.environ.get("GITHUB_API_URL", "https://api.github.com").rstrip("/")
    else:
        token = os.environ.get("FORGEJO_TOKEN", "")
        repository = os.environ.get("FORGEJO_REPOSITORY") or os.environ.get("GITHUB_REPOSITORY", "")
        base = os.environ.get("FORGEJO_API_URL")
        if not base:
            host = os.environ.get("FORGEJO_SERVER_URL") or os.environ.get("GITHUB_SERVER_URL", "")
            base = f"{host.rstrip('/')}/api/v1" if host else ""
        server = base.rstrip("/")
    if not token or not repository or not server:
        fail(f"missing {platform} token, repository, or API URL environment")
    return token, repository, server


def publish(
    platform: str,
    tag: str,
    assets: Path,
    *,
    ps4_plugin: bool = True,
    remote: str | None = None,
    notes: Path | None = None,
    no_notes: bool = False,
    prerelease: bool = False,
) -> None:
    """Publish verified assets as the tag's release. Every check runs before the first API call: the
    assets, the platform settings, the highlights, and the tag on the platform's git remote at the
    release's source commit; then the platform must have no release for the tag yet. The release is
    a draft until every upload has succeeded; on any failure after that, the draft is deleted.
    PRERELEASE marks it as a pre-release on the platform."""
    validate_tag(tag)
    manifest = verify_release(tag, assets, ps4_plugin=ps4_plugin)
    files = sorted(assets.iterdir())
    token, repository, server = api_settings(platform)
    body = release_body(tag, manifest, release_highlights(tag, notes=notes, no_notes=no_notes))
    commit = str(manifest["sourceCommit"])
    check_remote_tag(remote or DEFAULT_REMOTES[platform], tag, commit)

    endpoint = f"{server}/repos/{repository}/releases"
    existing = request_json(f"{endpoint}/tags/{tag}", token=token, method="GET", missing_ok=True)
    if existing is not None:
        fail(f"{platform} already has a release for {tag} (id {existing.get('id')}); remove it or use a new tag")
    release = request_json(
        endpoint,
        token=token,
        method="POST",
        payload={
            "tag_name": tag,
            "target_commitish": commit,
            "name": tag,
            "body": body,
            "draft": True,
            "prerelease": prerelease,
        },
    )
    release_id = release.get("id") if release is not None else None
    if not isinstance(release_id, int):
        fail("release API response has no numeric id")

    try:
        if platform == "github":
            raw_upload = release.get("upload_url")
            if not isinstance(raw_upload, str):
                fail("GitHub release response has no upload_url")
            upload_base = raw_upload.split("{", 1)[0]
        else:
            upload_base = f"{endpoint}/{release_id}/assets"
        for path in files:
            url = f"{upload_base}?{urllib.parse.urlencode({'name': path.name})}"
            request_json(
                url, token=token, method="POST", data=path.read_bytes(), content_type="application/octet-stream"
            )
        request_json(
            f"{endpoint}/{release_id}",
            token=token,
            method="PATCH",
            payload={"draft": False, "name": tag, "body": body, "prerelease": prerelease},
        )
    except BaseException:
        # Never leave a half-uploaded draft behind for the next run to trip over.
        try:
            request_json(f"{endpoint}/{release_id}", token=token, method="DELETE")
        except Exception as cleanup:  # the original failure is the one to report
            print(f"release: could not delete draft release {release_id}: {cleanup}", file=sys.stderr)
        raise


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    no_ps4 = {
        "action": "store_true",
        "help": "a release without the PS4 plugin bundle (release-manifest.json records ps4Plugin: null)",
    }
    assemble_parser = sub.add_parser(
        "assemble", help="write the release assets from the staged packages (the tag must be at HEAD)"
    )
    assemble_parser.add_argument("--tag", required=True)
    assemble_parser.add_argument("--output", type=Path, default=REPO_ROOT / "build/release")
    assemble_parser.add_argument(
        "--package-root",
        type=Path,
        default=REPO_ROOT / "build/pkg",
        help="the staged packages: universal/<delivery>/ (make package-universal) and <ps4 target>/ps4-plugin/ "
        "(make ps4-plugin-release-all)",
    )
    assemble_parser.add_argument("--no-ps4-plugin", **no_ps4)
    packages_parser = sub.add_parser("verify-packages", help="verify built universal packages before assembly")
    packages_parser.add_argument("--package-root", type=Path, default=REPO_ROOT / "build/pkg")
    verify_parser = sub.add_parser("verify", help="re-verify assembled release assets from their bytes")
    verify_parser.add_argument("--tag", required=True)
    verify_parser.add_argument("--assets", type=Path, default=REPO_ROOT / "build/release")
    verify_parser.add_argument("--no-ps4-plugin", **no_ps4)
    publish_parser = sub.add_parser("publish", help="verify the assets, then publish them as a release")
    publish_parser.add_argument("--platform", choices=("forgejo", "github"), required=True)
    publish_parser.add_argument("--tag", required=True)
    publish_parser.add_argument("--assets", type=Path, default=REPO_ROOT / "build/release")
    publish_parser.add_argument("--no-ps4-plugin", **no_ps4)
    publish_parser.add_argument(
        "--remote",
        help="the git remote that must have the tag at the release's source commit "
        "(default: origin for forgejo, github for github)",
    )
    notes = publish_parser.add_mutually_exclusive_group()
    notes.add_argument(
        "--notes",
        type=Path,
        metavar="FILE",
        help="release highlights (Markdown); the default is the annotated tag's message body",
    )
    notes.add_argument("--no-notes", action="store_true", help="publish the fixed release text without highlights")
    publish_parser.add_argument(
        "--prerelease", action="store_true", help="mark the release as a pre-release (default: a full release)"
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    try:
        if args.command == "assemble":
            output = assemble(
                args.tag,
                args.output.expanduser().resolve(),
                args.package_root.expanduser().resolve(),
                ps4_plugin=not args.no_ps4_plugin,
            )
            print(f"release assets assembled: {output}")
        elif args.command == "verify-packages":
            packages = verify_universal_packages(args.package_root.expanduser().resolve())
            for delivery, root, manifest in packages:
                print(f"universal {delivery}: {root} ({len(manifest['supportedTargets'])} targets)")
        elif args.command == "verify":
            validate_tag(args.tag)
            verify_release(args.tag, args.assets.expanduser().resolve(), ps4_plugin=not args.no_ps4_plugin)
            print(f"release assets verified: {args.assets}")
        else:
            publish(
                args.platform,
                args.tag,
                args.assets.expanduser().resolve(),
                ps4_plugin=not args.no_ps4_plugin,
                remote=args.remote,
                notes=args.notes,
                no_notes=args.no_notes,
                prerelease=args.prerelease,
            )
            print(f"published {args.tag} to {args.platform}")
    except (OSError, KeyError, ValueError, ReleaseError, subprocess.CalledProcessError) as exc:
        print(f"release failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
