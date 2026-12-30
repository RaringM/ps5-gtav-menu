#pragma once

// Read-only walk of a process's page tables on the PS5. It tells memory that may be read from code
// the console has locked (gtavmenu/locked_game.h) without touching the memory itself.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GTAV_PTE_PRESENT (1ull << 0)
#define GTAV_PTE_WRITABLE (1ull << 1)
#define GTAV_PTE_USER (1ull << 2)
#define GTAV_PTE_LARGE (1ull << 7)
#define GTAV_PTE_RUN_ONLY (1ull << 58)
#define GTAV_PTE_NO_EXECUTE (1ull << 63)
#define GTAV_PTE_ADDRESS 0x000ffffffffff000ull

typedef struct GtavPageTables {
  uint64_t kernel;  // this process's; the kernel's half is the same for every process
  uint64_t game;
} GtavPageTables;

typedef struct GtavPage {
  uint64_t all;       // bits that every level has
  uint64_t any;       // bits that at least one has
  uint64_t physical;  // of the address looked up
  uint64_t rest;      // bytes from there to the end of the page
} GtavPage;

enum { GTAV_PAGE_FOUND = 0, GTAV_PAGE_MISSING = 1, GTAV_PAGE_ERROR = -1 };

// The first page tables of this process and of `pid`. 0 on success, -1 when they are not where this
// firmware's offsets say.
int gtav_page_tables(int pid, GtavPageTables* tables);
// Look an address up in the game's half, or in the kernel's.
int gtav_page_find(const GtavPageTables* tables, int in_game, uint64_t address, GtavPage* page);
// Physical memory the kernel itself may read as data.
int gtav_page_kernel_can_read(const GtavPageTables* tables, uint64_t physical, size_t n,
                              GtavPage* page);

// What the game's page at an address is.
enum {
  GTAV_PAGE_UNKNOWN = -1,  // the tables could not be followed
  GTAV_PAGE_ABSENT = 0,    // not in memory
  GTAV_PAGE_READABLE,
  GTAV_PAGE_RUN_ONLY,
};
int gtav_page_kind(const GtavPageTables* tables, uint64_t address);

#ifdef __cplusplus
}
#endif
