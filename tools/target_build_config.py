#!/usr/bin/env python3
"""Validate one target JSON and emit make-safe versioned build settings.

``--make`` prints the profile as ``key=value`` tokens (menu-ctl.sh reads them). ``--make-fragment
PATH`` writes every value make needs for the target, so make/config.mk includes one file instead of
running the target tools on every parse: the profile, the loader readiness values and pin flags
(target_loader_config.py), the worker's target flags with and without the vehicle-preview sprite
native (feature_menu_target_cflags.py) and the manifest's sha256. The fragment also lists the
manifest's inputs as its own prerequisites, so make rewrites it when one of them changes.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:  # `python3 -I` drops the script directory
    sys.path.insert(0, str(_HERE))

from feature_menu_target_cflags import target_cflags  # noqa: E402
from gtavmenu_tools.target_profile import TargetProfileError, load_manifest  # noqa: E402
from target_loader_config import loader_cflags, readiness_values  # noqa: E402

# make/config.mk rewrites a fragment whose GTAV_TARGET_CONFIG_FORMAT differs; bump both together
# when the fragment gains or loses a value.
FRAGMENT_FORMAT = 2
# The manifest's build.* inputs: load_manifest checks each JSON's sha256 and that its header exists.
INPUT_KEYS = ("nativeAddresses", "scriptGlobals", "customLane", "bootPools")


def profile_values(profile: dict[str, object]) -> dict[str, object]:
    features = profile["features"]
    injection = profile["injection"]
    native = profile["nativeAddresses"]
    globals_input = profile["scriptGlobals"]
    custom_lane = profile.get("customLane")
    boot_pools = profile.get("bootPools")
    assert isinstance(features, dict)
    assert isinstance(injection, dict)
    assert isinstance(native, dict)
    assert isinstance(globals_input, dict)
    values = {
        "profile_ok": 1,
        "target_id": profile["targetId"],
        "title_id": profile["titleId"],
        "content_id": profile["contentId"],
        "content_version": profile["contentVersion"],
        "channel": profile["channel"],
        "native_json": native["json"],
        "native_header": native["header"],
        "native_sha256": native["sha256"],
        "script_json": globals_input["json"],
        "script_header": globals_input["header"],
        "script_sha256": globals_input["sha256"],
        "native_features": features["nativeFeatures"],
        "worker_text": features["workerTextOverlay"],
        "toasts": features["toasts"],
        "vehicle_preview": features["vehiclePreview"],
        "instructional_scaleform": features["instructionalScaleform"],
        "script_globals": features["scriptGlobals"],
        "phase_intercept": features["phaseIntercept"],
        "phase_draw_list": features["phaseDrawList"],
        "custom_packs": features["customPacks"],
        "custom_lane_header": custom_lane["header"] if custom_lane else "",
        "boot_pools": features["bootPools"],
        "boot_pools_header": boot_pools["header"] if boot_pools else "",
        "injection_lane": injection["lane"],
        "probe_nostop": injection["probeNoStop"],
        "nostop_io": injection["noStopIo"],
        "nostop_strict": injection["noStopStrict"],
        "verify_writes": injection["verifyWrites"],
        "cave_bootstrap": injection["caveBootstrap"],
        "cave_inject": injection["caveInject"],
        "self_start": injection["selfStartWorker"],
        "install_phase": injection["installRenderPhase"],
    }
    return values


def make_tokens(profile: dict[str, object]) -> list[str]:
    return [f"{key}={value}" for key, value in profile_values(profile).items()]


def _make_value(value: object) -> str:
    text = str(value)
    if "\n" in text:
        raise ValueError(f"a make value cannot span lines: {text!r}")
    return text.replace("$", "$$").replace("#", "\\#")


def make_fragment(manifest_path: Path, fragment_path: Path, profile: dict[str, object]) -> str:
    """The target's make settings: ``GTAV_TARGET_<NAME> := value`` lines and the fragment's inputs."""
    stem = str(profile["stem"])
    values: dict[str, object] = {"CONFIG_FORMAT": FRAGMENT_FORMAT}
    for key, value in profile_values(profile).items():
        if key != "profile_ok":
            values["ID" if key == "target_id" else key.upper()] = value
    anchor, offset, cave, allocation = readiness_values(manifest_path)
    values.update(PLAYER_PED_ANCHOR=anchor, PLAYER_PED_OFFSET=offset, CAVE_ADDR=cave, CAVE_ALLOC=allocation)
    values["LOADER_CFLAGS"] = " ".join(loader_cflags(manifest_path))
    values["FEATURE_CFLAGS"] = " ".join(target_cflags(stem))
    values["FEATURE_CFLAGS_PREVIEW"] = " ".join(target_cflags(stem, include_preview=True))
    values["MANIFEST_SHA256"] = hashlib.sha256(manifest_path.read_bytes()).hexdigest()
    inputs = [manifest_path.as_posix()]
    for key in INPUT_KEYS:
        item = profile.get(key)
        if isinstance(item, dict):
            inputs += [str(item["json"]), f"include/{item['header']}"]
    lines = [f"# AUTO-GENERATED by tools/target_build_config.py from {manifest_path.as_posix()}. Do not edit."]
    for name, value in values.items():
        text = _make_value(value)
        lines.append(f"GTAV_TARGET_{name} := {text}" if text else f"GTAV_TARGET_{name} :=")
    lines.append(f"{fragment_path.as_posix()}: {' '.join(inputs)}")
    # An empty rule per input (like gcc -MP): an input that was renamed or removed then makes the
    # fragment out of date, so make rewrites it instead of stopping with "No rule to make target".
    lines += [f"{item}:" for item in inputs] + [""]
    return "\n".join(lines)


def write_fragment(path: Path, text: str) -> None:
    """Replace ``path`` in one step (parallel makes may write it at once) and always renew its mtime,
    which tells make that the fragment was remade."""
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f"{path.name}.{os.getpid()}.tmp")
    temporary.write_text(text, encoding="utf-8")
    os.replace(temporary, path)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target-manifest", required=True, type=Path)
    parser.add_argument("--make", action="store_true", help="emit whitespace-delimited key=value tokens")
    parser.add_argument("--make-fragment", type=Path, help="write the target's make settings to this file")
    args = parser.parse_args(argv)
    try:
        _, profile = load_manifest(args.target_manifest)
        if profile["platform"] != "ps5":
            raise TargetProfileError(
                f"{profile['stem']} is a {profile['platform']} target; this build makes PS5 workers only"
            )
        text = make_fragment(args.target_manifest, args.make_fragment, profile) if args.make_fragment else ""
    except (OSError, KeyError, TypeError, ValueError) as exc:  # TargetProfileError is a ValueError
        print(f"target_build_config: {exc}", file=sys.stderr)
        if args.make_fragment:
            # A fragment that no longer matches its inputs must not outlive a failed rewrite.
            args.make_fragment.unlink(missing_ok=True)
        return 1
    if args.make_fragment:
        write_fragment(args.make_fragment, text)
    elif args.make:
        print(" ".join(make_tokens(profile)))
    else:
        print(f"{profile['stem']} ({profile['channel']}) is reproducible")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
