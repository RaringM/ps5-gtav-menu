"""The PS5 targets a release ships, read from the target manifests.

A target joins the universal packages when its manifest, `data/targets/<stem>.json`, has a
`release` block:

    "release": {"order": 3, "selectionTested": false}

`order` is the target's place in the loader's registry. The registry order is part of the package
inventory, so a new target takes the next number and existing numbers never change.
`selectionTested` says whether a release package has selected this target on a console; the package
README repeats it.

Standard library only: tools/release.py imports this module before anything is installed.
"""

from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
TARGETS_DIR = REPO_ROOT / "data/targets"


class ReleaseTargetError(ValueError):
    """A target manifest's release block is missing a field or conflicts with another one."""


@dataclass(frozen=True)
class ReleaseTarget:
    stem: str  # data/targets/<stem>.json, e.g. ppsa04264-01.011.001
    order: int
    selection_tested: bool
    manifest: dict

    @property
    def title_id(self) -> str:
        return self.stem.split("-", 1)[0].upper()

    @property
    def version(self) -> str:
        return self.stem.split("-", 1)[1]

    @property
    def label(self) -> str:
        """``PPSA04264 01.011.001``: how users and the package README name the target."""
        return f"{self.title_id} {self.version}"


def release_targets(targets_dir: Path = TARGETS_DIR) -> tuple[ReleaseTarget, ...]:
    """Every target with a release block, in registry order."""
    found = []
    for path in sorted(targets_dir.glob("*.json")):
        manifest = json.loads(path.read_text(encoding="utf-8"))
        release = manifest.get("release")
        if release is None:
            continue
        if not isinstance(release, dict) or set(release) != {"order", "selectionTested"}:
            raise ReleaseTargetError(f"{path.name}: release must be {{order, selectionTested}}")
        order, tested = release["order"], release["selectionTested"]
        if not isinstance(order, int) or isinstance(order, bool) or order < 0 or not isinstance(tested, bool):
            raise ReleaseTargetError(f"{path.name}: release.order must be a number >= 0, selectionTested a boolean")
        found.append(ReleaseTarget(path.stem, order, tested, manifest))
    found.sort(key=lambda target: target.order)
    if [target.order for target in found] != list(range(len(found))):
        orders = ", ".join(f"{target.stem}={target.order}" for target in found)
        raise ReleaseTargetError(f"release orders must run 0..{len(found) - 1} without gaps or repeats: {orders}")
    return tuple(found)


def universal_targets(targets_dir: Path = TARGETS_DIR) -> tuple[str, ...]:
    """The stems of the targets the universal packages embed, in registry order."""
    return tuple(target.stem for target in release_targets(targets_dir))
