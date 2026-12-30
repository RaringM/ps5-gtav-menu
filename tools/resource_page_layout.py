#!/usr/bin/env python3
"""Multi-page RSC7 system layouts (resources larger than one page).

Retail fragments split the system region into many pages (tornado6_hi: 19 pages, none above
512 KiB); at load every page is its own allocation, so an object must never cross a page boundary.
Here every page has one size P (256 KiB, or the next power of two above the largest object) except
the least-used page, which shrinks to the smallest power of two that holds it (>= P/16) and goes
last. Pages are concatenated largest first; resource pointers stay `0x50000000 | offset` into that
concatenated space. Flags use base = P/16 so the P pages sit in the 7-bit 16 x base class (<= 127).

`pack` places named blocks first-fit in their given order (the first block lands at offset 0);
`TailAllocator` appends objects to an existing multi-page payload (LOD tools) and rewrites the
ResourcePagesInfo block when the page count changes.

  python3 tools/resource_page_layout.py --synthetic   # > 16 MiB self-check
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:  # `python3 -I` drops the script directory
    sys.path.insert(0, str(_HERE))

from gtavmenu_tools.asset_formats import AssetError  # noqa: E402

# The layout library; its names stay importable from here for the tools that import this module.
from gtavmenu_tools.resources.page_layout import (  # noqa: E402, F401
    INFO_GRAPHICS_COUNT,
    INFO_HEADER,
    INFO_RECORD,
    INFO_SYSTEM_COUNT,
    MAX_PAGED_BYTES,
    MAX_PAGES,
    PAGE_BYTES,
    PC_FIELDS,
    ROOT_INFO_POINTER,
    SYS,
    PageBudgetError,
    TailAllocator,
    check_blocks,
    flags_for_pages,
    logical_view,
    pack,
    page_size_for,
    pages_of,
    pc_pages,
)


def _synthetic() -> int:
    """A > 16 MiB arena with cross-page pointers: paginate, encode, decode, compare."""
    import random

    from gtavmenu_tools.asset_formats import decode_resource
    from gtavmenu_tools.resources import resource_envelope
    from gtavmenu_tools.resources.native_resource_builder import ObjectArena

    rng = random.Random(7)
    arena = ObjectArena(limit=MAX_PAGED_BYTES)
    names = []
    for i in range(400):
        size = rng.choice((0x30, 0xA0, 0x140, 0x4000, 0x21000, 0x3FF00))
        data = bytearray(rng.randbytes(size))
        for at in range(0, min(size, 0x40), 8):
            data[at : at + 8] = bytes(8)  # pointer slots
        names.append(arena.add(f"b{i}", bytes(data), alignment=rng.choice((16, 16, 256))))
    for at in names:
        for k in range(4):
            target = rng.choice(names)
            arena.pointer(at + 8 * k, target + (8 * k if arena.contains(target + 8 * k, 1) else 0))
    page = page_size_for(max(b["bytes"] for b in arena.blocks.values()))
    paged, mapping = arena.paginate(page)
    logical, placement = arena.render(SYS)
    system, _ = paged.render(SYS)
    flags = flags_for_pages(paged.pages)
    envelope = resource_envelope.encode(0x2B, flags | 0x20000000, 0xB0000000, system, b"", max_bytes=MAX_PAGED_BYTES)
    header, payload = decode_resource(envelope, MAX_PAGED_BYTES)
    if payload != system or header["systemBytes"] != sum(paged.pages):
        raise AssetError("synthetic envelope readback differs")
    check_blocks([(b["offset"], b["bytes"]) for b in paged.blocks.values()], paged.pages)
    for row in placement["pointerSlots"]:
        at, target = mapping(row["offset"]), mapping(row["targetOffset"])
        if struct.unpack_from("<Q", payload, at)[0] != SYS + target:
            raise AssetError("synthetic pointer differs after pagination")
    flat, mp = bytearray(logical), bytearray(payload)
    for at in arena.fixups:
        flat[at : at + 8] = bytes(8)
    for at in paged.fixups:
        mp[at : at + 8] = bytes(8)
    for name, block in arena.blocks.items():
        a, b, n = block["offset"], paged.blocks[name]["offset"], block["bytes"]
        if flat[a : a + n] != mp[b : b + n]:
            raise AssetError(f"synthetic block {name} bytes differ")
    print(
        f"synthetic OK logical={len(logical):#x} paged={len(system):#x} pages={len(paged.pages)} "
        f"x {page // 1024} KiB (tail {paged.pages[-1] // 1024} KiB) flags={flags | 0x20000000:#010x} "
        f"blocks={len(arena.blocks)} pointers={len(placement['pointerSlots'])}"
    )
    return 0


if __name__ == "__main__":
    if sys.argv[1:] != ["--synthetic"]:
        raise SystemExit(__doc__)
    raise SystemExit(_synthetic())
