"""PS4 worker build settings derived from one validated PS4 target manifest.

The manifest's ``build.features`` is the single source for the worker's feature macros: this module
maps each key to its -D flag (``make/ps4-plugin.mk`` and the host tests both consume the result), and the
generated capability header repeats the same keys as ``GTAV_CAPABILITY_GATE_*`` so a mismatch fails
the compile (``src/module/ps4/bridge.cpp``).
"""

from __future__ import annotations

import json
import os
from pathlib import Path

from gtavmenu_tools.target_profile import PS4_FEATURE_KEYS, REPO_ROOT, load_manifest

# make/ps4-plugin.mk's GTAV_PS4_TARGET default; it must be a shipped target.
DEFAULT_TARGET = "cusa00411-01.57"
# The gateway page is the plugin's own layout, not a game fact: its relay sits at this offset
# (GTAV_PS4_PLUGIN_RELAY_OFFSET in the generated plugin header).
GATEWAY_RELAY_OFFSET = 0x100

# Fixed for every PS4 one-shot worker: the menu, features and drawing all run inside the hooked
# PLAYER_PED_ID call on the game thread; there is no scePad import, render-phase callback, rootdir
# escape or log file.
PLATFORM_DEFINES = (
    "__ORBIS__=1",
    "GTAV_MENU_PHASE_DRAW_LIST=1",
    "GTAV_RENDER_PHASE_INTERCEPT=1",
    "GTAV_MENU_ENABLE_PAD_INPUT=0",
    "GTAV_MENU_ENABLE_FRAME_HOOK=1",
    "GTAV_FEATURES_SKIP_FRAME_HOOK_SETUP=1",
    # gtav_features_init runs from _main on the debugger's ELF thread, and a profile import calls
    # natives, so init never loads the profile. Storage builds load it on the first ready game frame.
    "GTAV_FEATURES_SKIP_PROFILE_LOAD=1",
    "GTAV_MENU_NO_ROOTDIR=1",
    "GTAV_MENU_DISABLE_LOG_IO=1",
    # No kernel log in the freestanding worker: the host reads the control block instead.
    "GTAV_MENU_HAS_WORKER_KLOG=0",
    # The menu ticks once per game frame; menu_timing.h rescales its 60 Hz durations, and there is
    # no worker loop for the Worker Hz row to tune.
    "GTAV_MENU_TICK_HZ=30u",
    "GTAV_MENU_HAS_WORKER_LOOP=0",
    # Host telemetry and the Legacy native argument lists for the shared draw-list consumer.
    "GTAV_MENU_PHASE_DRAW_COUNTERS=1",
    "GTAV_MENU_NATIVE_LEGACY_TRAILING_ARGS=1",
    # The catalog comes from the Enhanced build: warm vehicle classes 64 models a frame and only for
    # models the Legacy CD image has.
    "GTAV_MENU_VEHICLE_CLASS_WARM_CHUNK=64",
    # /data is granted by the host once the menu is active, when the load-time probe saw it.
    'GTAV_CUSTOM_DATA_UNAVAILABLE="Storage unavailable: /data was not visible when the menu loaded"',
    'GTAV_CUSTOM_DATA_FIX_ROW="Storage needs /data at load"',
    'GTAV_CUSTOM_DATA_RETRY_ROW="Restart GTA"',
)

# build.features key -> (macro, inverted). Inverted macros are on when the feature is off.
FEATURE_MACROS: dict[str, tuple[str, bool] | None] = {
    "nativeFeatures": ("GTAV_MENU_ENABLE_NATIVE_FEATURES", False),
    "mainThreadActions": ("GTAV_MENU_GATE_MAINTHREAD_ACTIONS", False),
    "coldModelStreaming": ("GTAV_MENU_STREAM_RESIDENT_ONLY", True),
    "toasts": ("GTAV_MENU_ENABLE_TOASTS", False),
    "workerTextOverlay": ("GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY", False),
    "hud": ("GTAV_MENU_ENABLE_HUD", False),
    "effects": ("GTAV_MENU_ENABLE_EFFECTS", False),
    "vehicleClasses": ("GTAV_MENU_ENABLE_VEHICLE_CLASSES", False),
    "scriptGlobals": ("GTAV_MENU_ENABLE_SCRIPT_GLOBALS", False),
    "vehiclePreview": ("GTAV_MENU_ENABLE_VEHICLE_PREVIEW", False),
    "instructionalScaleform": ("GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM", False),
    "customPacks": ("GTAV_MENU_ENABLE_CUSTOM_PACKS", False),
    # Source-selection features: make/ps4-plugin.mk adds or drops translation units for these.
    "localization": None,
    # Compiles the shared profile parser and the deferred profile load; the /data layer itself
    # stays closed at runtime until the host sets GTAV_PS4_HOST_STORAGE_READY.
    "storage": ("GTAV_PS4_ENABLE_STORAGE", False),
    # The scePadReadState GOT swap (src/module/ps4/pad_hook.c), installed only while the menu's
    # Touchpad setting is on.
    "touchpad": ("GTAV_PS4_ENABLE_TOUCHPAD", False),
    "bootPools": None,
}
assert set(FEATURE_MACROS) == set(PS4_FEATURE_KEYS), "every PS4 feature key needs a build mapping"

# Defines a reviewed argument shape adds (the manifest's build.nativeShapes), with the feature that uses
# it: the PS4 native table binds DRAW_SPRITE and the streamed texture natives only where their
# argument lists are reviewed for that build.
SHAPE_DEFINES: dict[str, tuple[str, str]] = {
    "spriteNatives": ("vehiclePreview", "GTAV_MENU_BIND_SPRITE_NATIVES=1"),
}

# build.features key -> the shared translation units it adds, as (directory, stem) pairs relative to
# src/. make/ps4-plugin.mk and the host tests (tests/csources.py) both read this list.
FEATURE_SOURCES: dict[str, tuple[tuple[str, str], ...]] = {
    "storage": (("common", "feature_profile"), ("common", "ini_parse")),
    "scriptGlobals": (("module", "script_globals"),),
    # The descriptor parser, refusal texts, archive hashing and TOC encryption.
    "customPacks": (
        ("common", "custom_pack_runtime"),
        ("common", "custom_pack_checks"),
        ("common", "sha256"),
        ("common", "aes256"),
    ),
}


def feature_sources(features: dict[str, object]) -> list[tuple[str, str]]:
    """The extra shared translation units the enabled features compile in, in a stable order."""
    units: list[tuple[str, str]] = []
    for key in PS4_FEATURE_KEYS:
        if features.get(key):
            units.extend(FEATURE_SOURCES.get(key, ()))
    return units


def ps4_targets(root: Path = REPO_ROOT) -> tuple[str, ...]:
    """Every PS4 target with a manifest in data/targets/ps4/, by stem."""
    return tuple(sorted(path.stem for path in (root / "data/targets/ps4").glob("*.json")))


def shipped_targets(root: Path = REPO_ROOT) -> tuple[str, ...]:
    """The PS4 targets a release ships, in release order: those whose manifest has a `release` block.

    A target is added to the release only after it passes the hardware ladder; until then it builds
    and tests like the others but has no release block.
    """
    shipped = []
    for stem in ps4_targets(root):
        release = _read(target_manifest_path(stem, root)).get("release")
        if isinstance(release, dict):
            shipped.append((release.get("order"), stem))
    return tuple(
        stem for _, stem in sorted(shipped, key=lambda row: (row[0] if isinstance(row[0], int) else 1 << 30, row[1]))
    )


def plugin_file(target: str, root: Path = REPO_ROOT) -> str:
    """The PRX file name the target installs as (its manifest's delivery.plugin)."""
    delivery = _read(target_manifest_path(target, root)).get("delivery")
    if not isinstance(delivery, dict) or not isinstance(delivery.get("plugin"), str):
        raise ValueError(f"{target} names no delivery.plugin")
    return delivery["plugin"]


def _read(path: Path) -> dict[str, object]:
    return json.loads(path.read_text(encoding="utf-8"))


def identity_key(manifest: dict[str, object]) -> tuple[object, ...]:
    """What the PRX's preflight compares on a console: the text and data mappings, the version and
    hook bytes, and the enabled natives' prologue fingerprints. Two targets with the same key could not
    be told apart there."""
    loader, mappings = manifest["loader"], manifest["mappings"]
    assert isinstance(loader, dict) and isinstance(mappings, dict)
    natives = manifest["enabledNatives"]
    assert isinstance(natives, list)
    return (
        json.dumps(mappings, sort_keys=True),
        str(loader["versionBytes"]).lower(),
        str(loader["hookBytes"]).lower(),
        tuple(sorted(str(row["sha256"]) for row in natives)),
    )


def validate_targets(root: Path = REPO_ROOT) -> list[str]:
    """Problems between PS4 targets (empty when none): each one must validate on its own, no two may
    share a title and version or a console identity, a title ships at most one target (plugins.ini
    picks the PRX by title section), and shipped PRX file names are distinct."""
    problems: list[str] = []
    seen_versions: dict[tuple[str, str], str] = {}
    seen_identities: dict[tuple[object, ...], str] = {}
    shipped_titles: dict[str, str] = {}
    shipped_orders: dict[object, str] = {}
    title_files: dict[str, str] = {}
    file_titles: dict[str, str] = {}
    for stem in ps4_targets(root):
        path = target_manifest_path(stem, root)
        try:
            manifest, profile = load_manifest(path)
        except (OSError, ValueError) as exc:
            problems.append(f"{stem}: {exc}")
            continue
        version = (str(profile["titleId"]), str(profile["contentVersion"]))
        if version in seen_versions:
            problems.append(f"{stem} and {seen_versions[version]} are both {version[0]} {version[1]}")
        seen_versions[version] = stem
        key = identity_key(manifest)
        if key in seen_identities:
            problems.append(f"{stem} and {seen_identities[key]} have the same console identity")
        seen_identities[key] = stem
        # One PRX file name per title: every version of a title installs over the same file.
        title, name = version[0], str(profile["plugin"])
        if title_files.setdefault(title, name) != name:
            problems.append(f"{stem} names {name}, but {title} installs as {title_files[title]}")
        if file_titles.setdefault(name, title) != title:
            problems.append(f"{stem} and {file_titles[name]}'s title both install as {name}")
        release = profile["release"]
        if isinstance(release, dict):
            if title in shipped_titles:
                problems.append(f"{stem} and {shipped_titles[title]} both ship for {title}")
            shipped_titles[title] = stem
            order = release["order"]
            if order in shipped_orders:
                problems.append(f"{stem} and {shipped_orders[order]} share release order {order}")
            shipped_orders[order] = stem
    if sorted(o for o in shipped_orders if isinstance(o, int)) != list(range(len(shipped_orders))):
        problems.append("shipped release orders must run 0..n-1")
    if DEFAULT_TARGET not in shipped_titles.values():
        problems.append(f"the default target {DEFAULT_TARGET} is not shipped")
    return problems


def default_target() -> str:
    """The PS4 target stem the tools use: ``GTAV_PS4_TARGET`` (as for make), else the default."""
    return os.environ.get("GTAV_PS4_TARGET") or DEFAULT_TARGET


def target_manifest_path(target: str | None = None, root: Path = REPO_ROOT) -> Path:
    return root / "data/targets/ps4" / f"{target or default_target()}.json"


def load_config(manifest_path: Path) -> dict[str, object]:
    manifest, profile = load_manifest(manifest_path)
    if profile["platform"] != "ps4":
        raise ValueError(f"{manifest_path} is not a PS4 target manifest")
    features = profile["features"]
    shapes = profile["nativeShapes"]
    assert isinstance(features, dict) and isinstance(shapes, dict)
    defines = list(PLATFORM_DEFINES)
    for key in PS4_FEATURE_KEYS:
        mapping = FEATURE_MACROS[key]
        if mapping is None:
            continue
        macro, inverted = mapping
        enabled = bool(features[key])
        defines.append(f"{macro}={int(enabled != inverted)}")
        if enabled:
            defines.extend(define for shape, (user, define) in SHAPE_DEFINES.items() if user == key and shapes[shape])
    native = profile["nativeAddresses"]
    capabilities = profile["capabilities"]
    assert isinstance(native, dict) and isinstance(capabilities, dict)
    defines += [
        f'GTAV_MENU_NATIVE_ADDRESSES_HEADER="{native["header"]}"',
        f'GTAV_MENU_CAPABILITIES_HEADER="{capabilities["header"]}"',
        f'GTAV_PS4_TARGET_HEADER="{profile["targetHeader"]}"',
        f'GTAV_PS4_PLUGIN_HEADER="gtavmenu/ps4_plugin_{profile["stem"]}_generated.h"',
    ]
    # The data-method boot-pool layout the PRX grows the pools with (src/module/ps4/plugin_boot_pools.cpp).
    boot_pools = profile["bootPools"]
    if boot_pools is not None:
        assert isinstance(boot_pools, dict)
        defines.append(f'GTAV_PS4_BOOT_POOL_DATA_HEADER="{boot_pools["header"]}"')
    script_globals = profile["scriptGlobals"]
    if script_globals is not None:
        assert isinstance(script_globals, dict)
        defines.append(f'GTAV_MENU_SCRIPT_GLOBALS_HEADER="{script_globals["header"]}"')
    custom_lane = profile["customLane"]
    if custom_lane is not None:
        assert isinstance(custom_lane, dict)
        defines.append(f'GTAV_MENU_CUSTOM_LANE_HEADER="{custom_lane["header"]}"')
    defines.append(f"GTAV_MENU_CUSTOM_PACK_ENGINE={int(custom_lane is not None)}")
    return {
        "stem": profile["stem"],
        "targetId": profile["targetId"],
        "manifest": manifest,
        "features": dict(features),
        "defines": defines,
        "nativeJson": native["json"],
        "nativeHeader": f"include/{native['header']}",
        "capabilityJson": capabilities["json"],
        "capabilityHeader": f"include/{capabilities['header']}",
        "targetHeader": f"include/{profile['targetHeader']}",
        "scriptGlobalsJson": script_globals["json"] if script_globals else "",
        "scriptGlobalsHeader": f"include/{script_globals['header']}" if script_globals else "",
        "customLaneJson": custom_lane["json"] if custom_lane else "",
        "customLaneHeader": f"include/{custom_lane['header']}" if custom_lane else "",
        "featureSources": feature_sources(features),
        "llvmMajor": int(manifest["build"]["toolchain"]["llvmMajor"]),
    }


def runtime_defines(target: str | None = None, root: Path = REPO_ROOT) -> list[str]:
    """The exact -D list the PS4 worker compiles with (host tests reuse it to avoid drift)."""
    return list(load_config(target_manifest_path(target, root))["defines"])


def make_fragment(config: dict[str, object]) -> str:
    def quote(define: str) -> str:
        name, _, value = define.partition("=")
        return f"-D{name}='{value}'" if value.startswith('"') else f"-D{define}"

    features = config["features"]
    assert isinstance(features, dict)
    defines = config["defines"]
    assert isinstance(defines, list)
    sources = config["featureSources"]
    assert isinstance(sources, list)
    lines = [
        "# AUTO-GENERATED by tools/ps4_build.py from the PS4 target manifest. Do not edit.",
        f"PS4_TARGET_ID := {config['targetId']}",
        f"PS4_NATIVE_JSON := {config['nativeJson']}",
        f"PS4_FEATURE_HEADER := {config['nativeHeader']}",
        f"PS4_CAPABILITY_POLICY := {config['capabilityJson']}",
        f"PS4_CAPABILITY_HEADER := {config['capabilityHeader']}",
        f"PS4_HEADER := {config['targetHeader']}",
        f"PS4_LLVM_MAJOR := {config['llvmMajor']}",
        f"PS4_FEATURE_LOCALIZATION := {int(bool(features['localization']))}",
        f"PS4_FEATURE_STORAGE := {int(bool(features['storage']))}",
        f"PS4_FEATURE_TOUCHPAD := {int(bool(features['touchpad']))}",
        f"PS4_FEATURE_SCRIPT_GLOBALS := {int(bool(features['scriptGlobals']))}",
        f"PS4_SCRIPT_GLOBALS_JSON := {config['scriptGlobalsJson']}",
        f"PS4_SCRIPT_GLOBALS_HEADER := {config['scriptGlobalsHeader']}",
        f"PS4_CUSTOM_LANE_JSON := {config['customLaneJson']}",
        f"PS4_CUSTOM_LANE_HEADER := {config['customLaneHeader']}",
        "PS4_FEATURE_MODULE_C := " + " ".join(stem for kind, stem in sources if kind == "module"),
        "PS4_FEATURE_COMMON_C := " + " ".join(stem for kind, stem in sources if kind == "common"),
        "PS4_TARGET_DEFINES := " + " ".join(quote(define) for define in defines),
        "",
    ]
    return "\n".join(lines)
