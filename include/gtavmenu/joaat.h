#pragma once

#include <stdint.h>

// Lowercase joaat: Jenkins one-at-a-time over the bytes with ASCII A-Z lowered, the engine's
// model, label, weapon and script name hash. NULL hashes to 0. Every C and C++ caller uses this
// one definition. For an ASCII name it equals gtavmenu_tools.hashes.joaat, so the catalogs'
// precomputed hashes match a runtime hash of the same name. Not inlined: the custom-pack lane
// hashes names at many call sites, so each translation unit that calls it keeps one copy.
__attribute__((noinline, unused)) static uint32_t gtav_joaat(const char* text) {
  uint32_t hash = 0;
  for (const char* p = text; p && *p; ++p) {
    const uint8_t c = (uint8_t)*p;
    hash += c >= 'A' && c <= 'Z' ? (uint32_t)(c - 'A' + 'a') : c;
    hash += hash << 10;
    hash ^= hash >> 6;
  }
  hash += hash << 3;
  hash ^= hash >> 11;
  hash += hash << 15;
  return hash;
}
