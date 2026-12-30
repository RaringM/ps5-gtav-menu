"""Fixed engine tables and asset stores a set of active packs fills, per game version.

The worker gates a load by the live headroom of the engine tables and stores it adds to
(src/module/features/custom_pack_select.inc before Load, custom_rpf.inc / custom_pack_data.inc at
registration and per data row), so a selection past a table's capacity is refused in the game. Where
a table has a fixed capacity and its retail count is the same in every fresh single-player process
of a game version, the host can count what the selected packs add and refuse the set up front, with
the in-game wording ("Vehicle slots full (3 free, need 4)").

Baselines are per target, in data/engine_caps/<stem>.json; the stem comes from `--target` or
$GTAV_TARGET, and without one the strictest known value of each table and store is used (its game
version is named). PPSA04263 01.010.002 runs PPSA04264 01.010.002's code and shares its baseline.

Counting follows the worker: a WEAPONINFO_FILE row takes one weapon-info blob record whatever it
holds; a model or components row takes one slot per element child of its <InitDatas> / <Infos>
list (any child name, the structural bound the worker checks, not only the names it recognises).

Stores (gtavmenu_tools.rpf7.STORES): a set needs, per store, the members its archives add
(rpf7.store_member_counts, an upper bound: a name the store already holds adds no slot) plus the
slots its data rows add by name (each vehicle model a txd, each ped model a txd and a dwd for
itself and one each for its props), plus the store's margin when the set adds anything to it
(src/common/custom_pack_checks.c gtav_custom_pack_store_need). Store free counts are those of a
fresh process at the recorded census; the world streams into some of them, so the worker's live
gate stays the authority and a store without a census is not checked here.

Boot-time pool growth (data/boot_pools): where a target's loader grows pools at boot
(build.features.bootPools, or BOOT_POOLS=1 in the environment), its model caps and store sizes
include the shared policy's deltas (boot_pool_growth).
CUSA00419 01.56 defaults to stock headroom even with BOOT_POOLS=1: configured growth is not
proof of the runtime mode. Its observed model-only growth is recorded in the baseline evidence.
Explicit capacity_mode selects a labeled offline stock/model-only/full assumption; unknown
falls back to stock. None retains existing defaults. No mode is live telemetry.
Unmeasured, unsupported tables have null retail/cap values and refuse any positive usage;
the untargeted check still uses the tightest known numeric baseline.
"""

from __future__ import annotations

import hashlib
import json
import os
import xml.etree.ElementTree as ET
from collections.abc import Iterable, Mapping, Sequence
from dataclasses import dataclass, replace
from pathlib import Path

from gtavmenu_tools.rpf7 import STORES

TARGET_010 = "ppsa04264-01.010.002"
TARGET_011 = "ppsa04264-01.011.001"
TARGET_PS4 = "cusa00411-01.57"
TARGET_PS4_156 = "cusa00419-01.56"
STRICTEST = "strictest"
CAPACITY_MODES = ("stock", "model-only", "full", "unknown")


@dataclass(frozen=True)
class EngineTable:
    name: str
    data_type: str  # the pack.cfg data row type that appends to it
    list_name: str | None  # element whose children each take a slot; None = one slot per row
    retail: int | None  # entries in a fresh process; None = unknown, unsupported
    cap: int | None
    evidence: str
    label: str = ""  # the worker's store label: "<label> slots full (...)"
    target: str = ""  # the game version the baseline was measured on
    measured: bool = True  # False: assumed from another version, or unknown (null retail/cap)


@dataclass(frozen=True)
class StoreBaseline:
    free: int  # free slots in a fresh single-player process
    size: int
    evidence: str
    target: str = ""


# name, data type, list, worker label (custom_pack_checks.c kStores model rows).
_SHAPES: tuple[tuple[str, str, str | None, str], ...] = (
    ("weapon components", "WEAPONCOMPONENTSINFO_FILE", "Infos", "Component"),
    ("weapon info files", "WEAPONINFO_FILE", None, "Weapon file"),
    ("weapon models", "WEAPON_METADATA_FILE", "InitDatas", "Weapon model"),
    ("vehicle models", "VEHICLE_METADATA_FILE", "InitDatas", "Vehicle"),
    ("ped models", "PED_METADATA_FILE", "InitDatas", "Ped model"),
)
# Per-target baselines: data/engine_caps/<stem>.json. Each file has `tables` ({name: retail, cap,
# measured, evidence}: `evidence` is the line the retail count and capacity come from, a pack-notes
# line of a recorded hardware run or a snapshot in a fresh process) and optional `stores` ({store:
# free, size, evidence}: free slots in a fresh process, store +0x50 - used). A target that runs another
# target's code has only `sameAs`. Without a target, ties between equally tight baselines go to the
# first in load order: PS5 targets before PS4, then by stem.
ENGINE_CAPS_DIR = Path(__file__).resolve().parents[2] / "data/engine_caps"


def _load_baselines(
    folder: Path,
) -> tuple[
    dict[str, dict[str, tuple[int | None, int | None, str, bool]]],
    dict[str, dict[str, tuple[int, int, str]]],
    dict[str, str],
]:
    table_rows: dict[str, dict[str, tuple[int | None, int | None, str, bool]]] = {}
    store_rows: dict[str, dict[str, tuple[int, int, str]]] = {}
    aliases: dict[str, str] = {}
    for path in sorted(folder.glob("*.json"), key=lambda p: (p.stem.startswith("cusa"), p.stem)):
        doc = json.loads(path.read_text(encoding="utf-8"))
        if doc.get("schemaVersion") != 1 or doc.get("target") != path.stem:
            raise ValueError(f"{path}: expected schemaVersion 1 and target {path.stem}")
        if "sameAs" in doc:
            aliases[path.stem] = doc["sameAs"]
            continue
        rows = doc["tables"]
        missing = [name for name, _, _, _ in _SHAPES if name not in rows]
        if missing:
            raise ValueError(f"{path}: tables missing {', '.join(missing)}")
        for name, row in rows.items():
            if (row["retail"] is None or row["cap"] is None) and (
                row["retail"] is not None or row["cap"] is not None or row["measured"] is not False
            ):
                raise ValueError(f"{path}: {name}: unknown tables need null retail/cap and measured false")
        table_rows[path.stem] = {
            name: (row["retail"], row["cap"], row["evidence"], row["measured"]) for name, row in rows.items()
        }
        if "stores" in doc:
            store_rows[path.stem] = {
                store: (row["free"], row["size"], row["evidence"]) for store, row in doc["stores"].items()
            }
    for alias, canonical in aliases.items():
        if canonical not in table_rows:
            raise ValueError(f"{alias}: sameAs names {canonical}, which has no baseline file")
    return table_rows, store_rows, aliases


_TABLE_BASELINES, _STORE_BASELINES, TARGET_ALIASES = _load_baselines(ENGINE_CAPS_DIR)
# The worker's store labels (custom_pack_checks.c kStores) and margins (kMemberMargins): a set that
# adds to a store needs this many slots more than it adds.
STORE_LABELS = {
    "frag": "Fragment",
    "drawable": "Drawable",
    "txd": "Texture",
    "typ": "Archetype",
    "mapdata": "Map data",
    "bounds": "Collision",
    "metadata": "Ped metadata",
    "dwd": "Ped drawable",
    "ptfx": "Particle",
}
STORE_MARGINS = {
    "frag": 16,
    "drawable": 16,
    "txd": 16,
    "typ": 8,
    "mapdata": 8,
    "bounds": 8,
    "metadata": 1,
    "dwd": 16,
    "ptfx": 2,
}
TARGETS = tuple(_TABLE_BASELINES)

REPO_ROOT = Path(__file__).resolve().parents[2]
BOOT_POOL_POLICY = REPO_ROOT / "data/boot_pools/policy.json"
# Boot-pool policy entry -> the table or store it grows (data/boot_pools/policy.json).
_BOOT_POOL_NAMES = {"ped": "ped models", "vehicle": "vehicle models", "weapon": "weapon models"}


def boot_pool_growth(target: str | None, environ: Mapping[str, str] | None = None) -> dict[str, int]:
    """Slots the loader's boot-time pool growth adds for `target` ({table or store name: slots}).

    Empty without a target, for a target without boot-pool pins, or when the target's manifest has
    not enabled it (build.features.bootPools). BOOT_POOLS=1/0 in the environment forces it on/off,
    like the make variable of the same name.
    CUSA00419 01.56 always stays stock: neither its manifest nor BOOT_POOLS confirms runtime growth.
    """
    if not target or target == TARGET_PS4_156:
        return {}
    manifest_path = REPO_ROOT / "data/targets" / f"{target}.json"
    try:
        build = json.loads(manifest_path.read_text(encoding="utf-8")).get("build", {})
        policy = json.loads(BOOT_POOL_POLICY.read_text(encoding="utf-8"))["entries"]
    except (OSError, ValueError, KeyError):
        return {}
    forced = (environ if environ is not None else os.environ).get("BOOT_POOLS", "")
    enabled = forced == "1" or (forced != "0" and bool(build.get("features", {}).get("bootPools", False)))
    if not enabled or "bootPools" not in build:
        return {}
    return {_BOOT_POOL_NAMES.get(entry["name"], entry["name"]): int(entry["delta"]) for entry in policy}


def pack_targets() -> tuple[str, ...]:
    """Targets with host capacity checks; this does not qualify every asset or metadata family."""
    return tuple(sorted({*_TABLE_BASELINES, *TARGET_ALIASES}))


def planning_growth(target: str | None, capacity_mode: str | None = None) -> dict[str, int]:
    """Explicit offline assumptions; None preserves the existing configured default.

    Unknown outcomes use stock budgets, not inferred growth. This accepts no live
    telemetry and grants no runtime admission: the process still checks its own headroom.
    """
    if capacity_mode is None:
        return boot_pool_growth(target)
    if capacity_mode not in CAPACITY_MODES:
        raise ValueError(f"unknown capacity mode {capacity_mode!r}")
    if not target:
        raise ValueError("--capacity-mode requires an explicit --target (or $GTAV_TARGET)")
    canonical_target(target)
    if capacity_mode in ("stock", "unknown"):
        return {}
    paths = (REPO_ROOT / "data/targets" / f"{target}.json", REPO_ROOT / "data/targets/ps4" / f"{target}.json")
    try:
        path = next(p for p in paths if p.is_file())
        build = json.loads(path.read_text(encoding="utf-8"))["build"]
        pins = build["bootPools"]
        raw = (REPO_ROOT / pins["json"]).read_bytes()
        if hashlib.sha256(raw).hexdigest() != pins["sha256"] or json.loads(raw)["target"] != target:
            raise ValueError("boot-pool input identity/hash mismatch")
        policy = json.loads(BOOT_POOL_POLICY.read_text(encoding="utf-8"))["entries"]
    except (OSError, ValueError, KeyError, StopIteration) as exc:
        raise ValueError(
            f"cannot plan {capacity_mode} growth for {target}: no matching boot-pool contract ({exc})"
        ) from exc
    return {
        _BOOT_POOL_NAMES.get(entry["name"], entry["name"]): int(entry["delta"])
        for entry in policy
        if capacity_mode == "full" or entry["name"] in _BOOT_POOL_NAMES
    }


def capacity_note(target: str | None, capacity_mode: str | None) -> str | None:
    """Validate and describe an explicit plan without presenting it as an observation."""
    planning_growth(target, capacity_mode)
    if capacity_mode is None:
        return None
    assumed = "unknown outcome; using stock fallback" if capacity_mode == "unknown" else capacity_mode
    return (
        f"capacity assumption: {assumed} for {target}; no live outcome or current occupancy verified; "
        "runtime headroom checks remain authoritative"
    )


def canonical_target(target: str | None) -> str | None:
    """The baseline stem for `target` (an alias maps to the target whose code it runs); None or ""
    for the strictest baseline. ValueError for a target without a baseline."""
    if not target:
        return None
    stem = TARGET_ALIASES.get(target, target)
    if stem not in _TABLE_BASELINES:
        known = ", ".join(sorted([*_TABLE_BASELINES, *TARGET_ALIASES]))
        raise ValueError(f"no engine baseline for target {target} (known: {known})")
    return stem


def target_from_env(environ: Mapping[str, str] | None = None) -> str | None:
    """$GTAV_TARGET, or None (strictest) when unset or empty."""
    return (environ if environ is not None else os.environ).get("GTAV_TARGET") or None


def tables(target: str | None = None, *, capacity_mode: str | None = None) -> tuple[EngineTable, ...]:
    """The fixed engine tables of `target`; without one, each table's tightest known baseline
    (fewest free slots; its game version is in EngineTable.target)."""
    stem = canonical_target(target)
    growth = planning_growth(target, capacity_mode)
    rows = []
    for name, data_type, list_name, label in _SHAPES:
        candidates = [stem] if stem else list(_TABLE_BASELINES)
        pick = min(
            candidates,
            key=lambda t: (
                _TABLE_BASELINES[t][name][1] - _TABLE_BASELINES[t][name][0]
                if _TABLE_BASELINES[t][name][1] is not None
                else float("inf")
            ),
        )
        retail, cap, evidence, measured = _TABLE_BASELINES[pick][name]
        if cap is not None and growth.get(name):
            cap += growth[name]
            qualifier = f"assumed {capacity_mode}" if capacity_mode else "configured"
            evidence += f"; +{growth[name]} {qualifier} boot-time pool growth (data/boot_pools/policy.json)"
            if capacity_mode is not None:
                measured = False
        rows.append(EngineTable(name, data_type, list_name, retail, cap, evidence, label, pick, measured))
    return tuple(rows)


def store_baselines(target: str | None = None, *, capacity_mode: str | None = None) -> dict[str, StoreBaseline]:
    """Fresh-process free slots per store of `target` (stores without a census are absent); without
    a target, each store's lowest free count across the versions that measured it."""
    stem = canonical_target(target)
    found: dict[str, StoreBaseline] = {}
    for candidate in [stem] if stem else list(_STORE_BASELINES):
        for store, (free, size, evidence) in _STORE_BASELINES.get(candidate, {}).items():
            if store not in found or free < found[store].free:
                found[store] = StoreBaseline(free, size, evidence, candidate)
    growth = planning_growth(target, capacity_mode)
    for store, slots in growth.items():
        if store in found:
            base = found[store]
            found[store] = replace(
                base,
                free=base.free + slots,
                size=base.size + slots if base.size else 0,
                evidence=f"{base.evidence}; +{slots} {capacity_mode or 'configured'} boot-time pool growth (data/boot_pools/policy.json)",
            )
    return {store: found[store] for store in STORES if store in found}


TABLES = tables()  # the strictest baseline (no target)
COUNTED_TYPES = frozenset(t.data_type for t in TABLES if t.list_name is not None)
ROW_TYPES = frozenset(t.data_type for t in TABLES)


def list_items(blob: bytes, list_name: str) -> int:
    """Element children of every `list_name` element of an XML data file (ValueError if not XML)."""
    try:
        text = blob.decode("utf-8-sig")
    except UnicodeDecodeError as exc:
        raise ValueError(f"not XML: {exc}") from exc
    if "<!" in text.replace("<!--", ""):  # DOCTYPE/ENTITY/CDATA: the worker refuses them too
        raise ValueError("not plain XML (declarations or CDATA)")
    try:
        root = ET.fromstring(text)
    except ET.ParseError as exc:
        raise ValueError(f"not XML: {exc}") from exc
    return sum(len(element) for element in root.iter(list_name))


def pack_usage(pack_id: str, data: Iterable[tuple[str, str, bytes | None]]) -> tuple[dict[str, int], list[str]]:
    """({table name: slots}, errors) one pack's (type, file, bytes) data rows take.

    Bytes are needed only for COUNTED_TYPES rows (None is fine for the others).
    """
    shapes = {data_type: (name, list_name) for name, data_type, list_name, _ in _SHAPES}
    usage: dict[str, int] = {}
    errors: list[str] = []
    for type_name, file, blob in data:
        shape = shapes.get(type_name)
        if shape is None:
            continue
        name, list_name = shape
        if list_name is None:
            count = 1
        else:
            try:
                count = list_items(blob or b"", list_name)
            except ValueError as exc:
                errors.append(f"{pack_id} {file}: {exc}; {name} not counted")
                continue
        usage[name] = usage.get(name, 0) + count
    return usage, errors


def _baseline_note(target: str | None, picked: str, numbers: str) -> str:
    if target:
        return f"{picked} baseline {numbers}"
    return f"strictest baseline, {picked} {numbers}; pass --target for another game version"


def _detail(parts: Sequence[tuple[str, int]]) -> str:
    return ", ".join(f"{pack_id} {n}" for pack_id, n in parts if n)


def problems(
    usages: Sequence[tuple[str, Mapping[str, int]]], target: str | None = None, *, capacity_mode: str | None = None
) -> list[str]:
    """One line per fixed table the (pack id, usage) set would overfill, in the worker's words, e.g.
    `Vehicle slots full (3 free, need 4): a 3, b 1 (ppsa04264-01.011.001 baseline 637/640 used)`."""
    found = []
    for table in tables(target, capacity_mode=capacity_mode):
        parts = [(pack_id, usage.get(table.name, 0)) for pack_id, usage in usages]
        added = sum(n for _, n in parts)
        if table.retail is None or table.cap is None:
            if added > 0:
                found.append(
                    f"{table.label} capacity unknown for {table.target}: {_detail(parts)} "
                    f"(need {added}); host refuses {table.data_type} without a measured baseline"
                )
            continue
        free = table.cap - table.retail
        if added <= free:
            continue
        numbers = f"{table.retail}/{table.cap} used" + ("" if table.measured else ", assumed")
        found.append(
            f"{table.label} slots full ({free} free, need {added}): {_detail(parts)} "
            f"({_baseline_note(target, table.target, numbers)}); the worker refuses this set at Load"
        )
    return found


def store_needs(members: Mapping[str, int], usage: Mapping[str, int]) -> dict[str, int]:
    """Slots one pack adds per store: its archives' members (rpf7.store_member_counts) plus the
    slots its model rows add by name (txd: one per vehicle and two per ped, dwd: two per ped,
    metadata: one per ped, its pmt; an archive .pmt of that name is found, not added: the worker
    over-counts it the same way)."""
    vehicles = usage.get("vehicle models", 0)
    peds = usage.get("ped models", 0)
    needs = {store: members.get(store, 0) for store in STORES}
    needs["txd"] += vehicles + 2 * peds
    needs["dwd"] += 2 * peds
    needs["metadata"] += peds
    return needs


def store_need(store: str, adds: int) -> int:
    """Free slots a set adding `adds` to `store` needs (gtav_custom_pack_store_need)."""
    return adds + STORE_MARGINS[store] if adds else 0


def store_problems(
    needs: Sequence[tuple[str, Mapping[str, int]]], target: str | None = None, *, capacity_mode: str | None = None
) -> list[str]:
    """One line per store the (pack id, store_needs) set needs more free slots of than a fresh
    process of `target` has, e.g. `Ped metadata slots full (1 free, need 2): p 1 (...)`."""
    found = []
    for store, baseline in store_baselines(target, capacity_mode=capacity_mode).items():
        parts = [(pack_id, need.get(store, 0)) for pack_id, need in needs]
        need = store_need(store, sum(n for _, n in parts))
        if need <= baseline.free:
            continue
        numbers = f"{baseline.free} free in a fresh process"
        found.append(
            f"{STORE_LABELS[store]} slots full ({baseline.free} free, need {need}): {_detail(parts)} "
            f"({_baseline_note(target, baseline.target, numbers)}); the worker refuses this set at Load"
        )
    return found
