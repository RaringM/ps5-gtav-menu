"""Per-target menu capability policy: report, bitmap header, and evidence checks.

A target that cannot run every shell action carries ``build.capabilities`` in its target manifest:
a policy JSON (``data/capabilities/<stem>.json``) that classifies each ``GTAV_NATIVE_SHELL_ACTION_*``.

- ``defaultAction`` applies to every action the policy does not name.
- ``lockedGroups`` lock actions outright, each with a user-facing reason.
- ``featureGroups`` expose actions only while every named ``build.features`` key is on.
- ``actions`` override one action: support, thread class, host coverage, hardware evidence IDs,
  the menu path that reaches it and the natives it calls.

An action is exposed (its bitmap bit set) when the policy supports it and all of its required
build features are on. Hardware evidence is recorded as IDs (``attempt-024``); the private research
tree maps each ID to its session record, so production inputs never name research paths.
"""

from __future__ import annotations

import json
import re
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[2]
POLICY_KIND = "gtavmenu-target-capabilities"
EVIDENCE_KIND = "gtavmenu-target-capability-evidence"
# One row of include/gtavmenu/feature_actions.def: GTAV_ACTION_NAME(SUFFIX, id, "name") or
# GTAV_MOD_SLOT_NAME(SUFFIX, id, "name"). The rows are the GTAV_NATIVE_SHELL_ACTION_* enum.
ACTION_ROW_RE = re.compile(r'^GTAV_(?:ACTION|MOD_SLOT)_NAME\((\w+),\s*(\d+),\s*"([^"]+)"\)', re.MULTILINE)
EVIDENCE_ID_RE = re.compile(r"attempt-\d{3}\Z")
SUPPORT_VALUES = {"supported", "locked"}
THREAD_CLASSES = {"game-thread", "unreviewed"}


def load_json(path: Path) -> dict[str, Any]:
    value = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(value, dict):
        raise ValueError(f"expected a JSON object: {path}")
    return value


def load_policy(path: Path) -> dict[str, Any]:
    policy = load_json(path)
    if policy.get("kind") != POLICY_KIND or policy.get("schemaVersion") != 2:
        raise ValueError(f"unexpected capability policy schema: {path}")
    return policy


def load_target(root: Path, manifest_path: Path) -> tuple[dict[str, Any], dict[str, Any], dict[str, bool]]:
    """Return (manifest, policy, build features) for a target manifest with build.capabilities."""
    manifest = load_json(manifest_path)
    build = manifest.get("build", {})
    capabilities = build.get("capabilities")
    if not isinstance(capabilities, dict):
        raise ValueError(f"target manifest has no build.capabilities: {manifest_path}")
    policy = load_policy(root / capabilities["json"])
    features = {key: bool(value) for key, value in build.get("features", {}).items()}
    return manifest, policy, features


def gate_macro(feature: str) -> str:
    return "GTAV_CAPABILITY_GATE_" + re.sub(r"(?<!^)(?=[A-Z])", "_", feature).upper()


def action_rows(root: Path = REPO_ROOT) -> list[tuple[str, int, str]]:
    """(suffix, id, name) of every feature_actions.def row, in file order."""
    text = (root / "include/gtavmenu/feature_actions.def").read_text(encoding="utf-8")
    rows = [(suffix, int(value), name) for suffix, value, name in ACTION_ROW_RE.findall(text)]
    if not rows:
        raise ValueError("no shell actions parsed")
    return rows


def _action_names(root: Path) -> dict[str, str]:
    return {suffix: name for suffix, _value, name in action_rows(root)}


def shell_actions(root: Path = REPO_ROOT) -> list[tuple[str, int]]:
    """Every GTAV_NATIVE_SHELL_ACTION_* id by value: NONE (0, not a .def row) and the .def rows."""
    rows = [("NONE", 0)] + [(suffix, value) for suffix, value, _name in action_rows(root)]
    return sorted(rows, key=lambda row: row[1])


def build_report(policy: dict[str, Any], features: dict[str, bool], root: Path = REPO_ROOT) -> dict[str, Any]:
    enum = shell_actions(root)
    names = _action_names(root)
    defaults = policy["defaultAction"]
    overrides = policy.get("actions", {})
    locked: dict[str, dict[str, Any]] = {}
    for group in policy.get("lockedGroups", []):
        for action in group["actions"]:
            if action in locked:
                raise ValueError(f"duplicate capability lock: {action}")
            locked[action] = group
    gated: dict[str, list[str]] = {}
    for group in policy.get("featureGroups", []):
        for action in group["actions"]:
            if action in gated or action in locked:
                raise ValueError(f"action is in more than one capability group: {action}")
            gated[action] = list(group["requires"])
    known = {suffix for suffix, _ in enum}
    unknown = sorted((set(overrides) | set(locked) | set(gated)) - known)
    if unknown:
        raise ValueError(f"policy names unknown actions: {unknown}")

    records = []
    for suffix, value in enum:
        override = overrides.get(suffix, {})
        group = locked.get(suffix)
        support = override.get("support", defaults["support"])
        if support not in SUPPORT_VALUES:
            raise ValueError(f"unknown support value for {suffix}: {support}")
        requires = list(defaults.get("requires", []))
        requires += [key for key in (group or {}).get("requires", []) if key not in requires]
        requires += [key for key in gated.get(suffix, []) if key not in requires]
        requires += [key for key in override.get("requires", []) if key not in requires]
        missing_features = [key for key in requires if key not in features]
        if missing_features:
            raise ValueError(f"{suffix} requires unknown build features: {missing_features}")
        supported = suffix == "NONE" or (support == "supported" and group is None)
        gates_on = all(features[key] for key in requires)
        effective = suffix == "NONE" or (supported and gates_on)
        host_status = override.get("hostStatus", defaults["hostStatus"])
        evidence = list(override.get("evidence", defaults.get("evidence", [])))
        for item in evidence:
            if not EVIDENCE_ID_RE.fullmatch(item):
                raise ValueError(f"{suffix} evidence must be an attempt ID: {item}")
        natives = override.get("natives", defaults["natives"])
        thread_class = override.get("threadClass", defaults["threadClass"])
        if thread_class not in THREAD_CLASSES:
            raise ValueError(f"unknown thread class for {suffix}: {thread_class}")
        if suffix != "NONE" and suffix not in names:
            raise ValueError(f"action has no feature_actions.def name: {suffix}")
        if not effective:
            status = "locked"
        elif evidence:
            status = "hardware-validated"
        elif host_status != "missing":
            status = "host-validated"
        else:
            status = "implemented-unvalidated"
        if group:
            reason = group["reason"]
        elif not gates_on:
            reason = "build feature disabled: " + ", ".join(key for key in requires if not features[key])
        else:
            reason = None
        records.append(
            {
                "action": suffix,
                "id": value,
                "name": names.get(suffix, "none" if suffix == "NONE" else ""),
                "supported": supported,
                "effectiveSupport": effective,
                "status": status,
                "lockReason": reason,
                "requires": requires,
                "threadClass": thread_class,
                "hostStatus": host_status,
                "evidence": evidence,
                "menuPath": override.get("menuPath", defaults["menuPath"]),
                "natives": natives,
                "dependencyStatus": "mapped" if natives else "unmapped",
            }
        )
    summary = {
        "actions": len(records),
        "supported": sum(record["supported"] for record in records),
        "effectiveSupported": sum(record["effectiveSupport"] for record in records),
        "hostValidated": sum(record["hostStatus"] != "missing" for record in records),
        "hardwareValidated": sum(bool(record["evidence"]) for record in records),
        "locked": sum(not record["effectiveSupport"] for record in records),
    }
    return {
        "kind": "gtavmenu-target-capability-report-v2",
        "targetId": policy["targetId"],
        "summary": summary,
        "features": dict(sorted(features.items())),
        "actions": records,
    }


def capability_header(report: dict[str, Any], source: str) -> str:
    records = report["actions"]
    action_count = max(record["id"] for record in records) + 1
    bitmap = bytearray((action_count + 7) // 8)
    for record in records:
        if record["effectiveSupport"]:
            bitmap[record["id"] // 8] |= 1 << (record["id"] % 8)
    lines = [
        "// AUTO-GENERATED by tools/generators/generate_capability_header.py",
        f"// Source: {source}",
        "// Do not edit by hand. One bit per GTAV_NATIVE_SHELL_ACTION_*; see target_capabilities.h.",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        f'#define GTAV_CAPABILITY_TARGET "{report["targetId"]}"',
    ]
    for feature, enabled in report["features"].items():
        lines.append(f"#define {gate_macro(feature)} {1 if enabled else 0}")
    lines += [
        "",
        f"#define GTAV_CAPABILITY_ACTION_COUNT {action_count}u",
        f"#define GTAV_CAPABILITY_BITMAP_SIZE {len(bitmap)}u",
        "static const uint8_t gtav_capability_bitmap[GTAV_CAPABILITY_BITMAP_SIZE] = {",
    ]
    for offset in range(0, len(bitmap), 12):
        chunk = ", ".join(f"0x{byte:02x}" for byte in bitmap[offset : offset + 12])
        lines.append(f"    {chunk},")
    lines.extend(["};", ""])
    return "\n".join(lines)


def load_evidence_map(path: Path) -> dict[str, Any]:
    sidecar = load_json(path)
    if sidecar.get("kind") != EVIDENCE_KIND or sidecar.get("schemaVersion") != 1:
        raise ValueError(f"unexpected capability evidence sidecar schema: {path}")
    return sidecar


def validate_evidence(report: dict[str, Any], sidecar: dict[str, Any], root: Path = REPO_ROOT) -> None:
    """Check every evidence ID against the private sidecar and its recorded session file."""
    attempts = sidecar["attempts"]
    for action in report["actions"]:
        for item in action["evidence"]:
            if item not in attempts:
                raise ValueError(f"unknown hardware evidence for {action['action']}: {item}")
            path = root / attempts[item]
            if not path.is_file():
                raise ValueError(f"missing hardware evidence for {action['action']}: {attempts[item]}")
            record = load_json(path)
            if record.get("targetId") != report["targetId"]:
                raise ValueError(f"{item} records another target: {record.get('targetId')}")
        if action["evidence"] and not action["menuPath"]:
            raise ValueError(f"hardware-validated action has no menu path: {action['action']}")
        if action["evidence"] and not action["natives"]:
            raise ValueError(f"hardware-validated action has no native mapping: {action['action']}")
