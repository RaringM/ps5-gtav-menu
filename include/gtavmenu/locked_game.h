#pragma once

// Reaching a game whose code the console has locked (PS5 firmware 14.40 and newer, official
// copies).
//
// Such code runs, but touching it through the kernel's direct map takes the console down. So this
// lane writes only two things: a shared memory region the loader and the game both map, through the
// loader's own mapping, and single pointers in the game's data, each after the page tables have
// shown that its page is data. The game's side of the region is made by kstuff's remote system
// call; without a kstuff that offers it, nothing here can start.
//
// 0 on success, -1 on failure unless noted; gtav_locked_error() says why.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// From here until gtav_locked_end, the backend refuses every write and protection change in `pid`
// that is not in the shared region.
void gtav_locked_begin(int pid);
int gtav_locked_active(int pid);
// Forget the game and drop the loader's half of the region. The game keeps its own.
void gtav_locked_end(void);

// 1 when kstuff runs system calls in `pid` for us, 0 when it does not (yet).
int gtav_locked_remote_ready(int pid);

// Create zeroed memory, map it in the game readable and writable, and confirm the mapping in the
// game's memory map. One region at a time.
int gtav_locked_region_create(int pid, size_t size, uintptr_t* base_out);
// The loader's view of [addr, addr + n) of the region, or NULL when it is not all in there.
void* gtav_locked_region_at(int pid, uintptr_t addr, size_t n);
// Make whole pages of the region runnable and no longer writable by the game.
int gtav_locked_region_run_only(int pid, uintptr_t addr, size_t n);

// Replace one pointer in the game's data. Fails without writing unless it holds `expected` on a
// page that is neither executable nor locked.
int gtav_locked_replace_pointer(int pid, uintptr_t slot, uint64_t expected, uint64_t value);

// 1 when the page at `addr` can be run but not read, 0 when it is ordinary or not in memory, -1
// when the page tables could not be followed.
int gtav_locked_page_is_run_only(int pid, uintptr_t addr);

// 1 when the game's memory map lists `addr` as executable, 0 when not, -1 when it is not mapped.
int gtav_locked_is_code(int pid, uintptr_t addr);

const char* gtav_locked_error(void);

#ifdef __cplusplus
}
#endif
