#include "gtavmenu/page_tables.h"

#include <string.h>
#include <unistd.h>

#ifndef GTAV_LOCKED_HOST_TEST
#include <ps5/kernel.h>

// In the SDK, but not declared by its header.
extern const unsigned long KERNEL_ADDRESS_DMAP_BASE;
#endif

// struct pmap: the first page table, by kernel address and by physical address.
#define PMAP_TABLE 0x20u

static int physical_read(uint64_t physical, void* out, size_t n) {
  return kernel_copyout((intptr_t)(KERNEL_ADDRESS_DMAP_BASE + physical), out, n);
}

int gtav_page_kernel_can_read(const GtavPageTables* tables, uint64_t physical, size_t n,
                              GtavPage* page) {
  return gtav_page_find(tables, 0, KERNEL_ADDRESS_DMAP_BASE + physical, page) == GTAV_PAGE_FOUND &&
         page->physical == physical && page->rest >= n && !(page->any & GTAV_PTE_RUN_ONLY);
}

int gtav_page_find(const GtavPageTables* tables, int in_game, uint64_t address, GtavPage* page) {
  uint64_t table = in_game ? tables->game : tables->kernel;
  memset(page, 0, sizeof(*page));
  page->all = ~0ull;
  for (int shift = 39; shift >= 12; shift -= 9) {
    const uint64_t place =
        (table & GTAV_PTE_ADDRESS) + ((address >> shift) & 511u) * sizeof(uint64_t);
    uint64_t entry = 0;
    GtavPage own;
    // The kernel's own tables are always readable; a game's are checked first.
    if (in_game && !gtav_page_kernel_can_read(tables, place, sizeof(entry), &own))
      return GTAV_PAGE_ERROR;
    if (physical_read(place, &entry, sizeof(entry)) != 0) return GTAV_PAGE_ERROR;
    if (!(entry & GTAV_PTE_PRESENT)) return GTAV_PAGE_MISSING;
    page->all &= entry;
    page->any |= entry;
    if (shift == 12 || (shift != 39 && (entry & GTAV_PTE_LARGE))) {
      const uint64_t size = 1ull << shift;
      page->physical = (entry & GTAV_PTE_ADDRESS & ~(size - 1u)) | (address & (size - 1u));
      page->rest = size - (address & (size - 1u));
      return GTAV_PAGE_FOUND;
    }
    table = entry;
  }
  return GTAV_PAGE_ERROR;
}

// The first page table of a process. That its two addresses differ by the direct map's base also
// shows that the offsets are right for this firmware.
static int first_table(int pid, uint64_t* physical) {
  uint64_t space = 0, table[2] = {0, 0};
  const intptr_t proc = kernel_get_proc(pid);
  if (!proc || kernel_copyout(proc + KERNEL_OFFSET_PROC_P_VMSPACE, &space, sizeof(space)) != 0 ||
      !space ||
      kernel_copyout((intptr_t)space + KERNEL_OFFSET_VMSPACE_VM_PMAP + PMAP_TABLE, table,
                     sizeof(table)) != 0 ||
      !table[1] || table[0] - table[1] != KERNEL_ADDRESS_DMAP_BASE)
    return -1;
  *physical = table[1];
  return 0;
}

int gtav_page_tables(int pid, GtavPageTables* tables) {
  return first_table(getpid(), &tables->kernel) == 0 && first_table(pid, &tables->game) == 0 ? 0
                                                                                             : -1;
}

int gtav_page_kind(const GtavPageTables* tables, uint64_t address) {
  GtavPage page, kernel;
  const int found = gtav_page_find(tables, 1, address, &page);
  if (found == GTAV_PAGE_MISSING) return GTAV_PAGE_ABSENT;
  if (found != GTAV_PAGE_FOUND) return GTAV_PAGE_UNKNOWN;
  if ((page.any & GTAV_PTE_RUN_ONLY) ||
      !gtav_page_kernel_can_read(tables, page.physical, 1, &kernel))
    return GTAV_PAGE_RUN_ONLY;
  return GTAV_PAGE_READABLE;
}
