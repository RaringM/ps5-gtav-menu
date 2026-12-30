"""Stable names shared by asset intake and catalog generators: Jenkins one-at-a-time hashes."""

from __future__ import annotations

from collections.abc import Iterable


def one_at_a_time(values: Iterable[int]) -> int:
    """Jenkins one-at-a-time hash of byte (or character) values, as the engine computes it."""
    h = 0
    for value in values:
        h = (h + value) & 0xFFFFFFFF
        h = (h + (h << 10)) & 0xFFFFFFFF
        h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF
    h ^= h >> 11
    return (h + (h << 15)) & 0xFFFFFFFF


def joaat(text: str) -> int:
    """GTA's lowercased Jenkins one-at-a-time name hash."""
    return one_at_a_time(map(ord, text.lower()))


def joaat_cs(text: str) -> int:
    """Case-kept Jenkins one-at-a-time hash (parser struct and member names)."""
    return one_at_a_time(text.encode("ascii"))
