// See gtavmenu/locked_game.h. Built only into the on-console loader; the host tests include this
// file with a simulated console in place of the SDK calls.

#include "gtavmenu/locked_game.h"

#include "gtavmenu/log.h"
#include "gtavmenu/page_tables.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef GTAV_LOCKED_HOST_TEST
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
#include <sys/sysctl.h>

// In the SDK, but not declared by its header.
extern const unsigned long KERNEL_ADDRESS_DMAP_BASE;
unsigned long kernel_get_vmem_entry(int pid, unsigned long addr);

// The SDK has no library call for this. On failure `out` keeps what it held.
static void kernel_random(void* out, size_t n) {
  int name[] = {CTL_KERN, KERN_ARND};
  uint8_t bytes[16];
  size_t got = sizeof(bytes);
  if (n <= sizeof(bytes) && sysctl(name, 2, bytes, &got, NULL, 0) == 0 && got >= n)
    memcpy(out, bytes, n);
  else
    gtav_logf("locked: no kernel random numbers (errno %d)", errno);
}

// The system calls below have 64-bit numbers, which no library function takes.
static int64_t raw_syscall(uint64_t number, uint64_t a, uint64_t b, uint64_t c, int* error) {
  register uint64_t d __asm__("r10") = 0;
  register uint64_t e __asm__("r8") = 0;
  register uint64_t f __asm__("r9") = 0;
  int64_t value;
  uint8_t failed;
  __asm__ volatile("syscall"
                   : "=a"(value), "=@ccc"(failed), "+r"(d), "+r"(e), "+r"(f), "+D"(a), "+S"(b),
                     "+d"(c)
                   : "0"(number)
                   : "rcx", "r11", "memory");
  *error = failed ? (int)value : 0;
  return failed ? -1 : value;
}
#endif

#define GAME_PAGE 0x4000u   // what mmap, mprotect and mlock work on
#define TABLE_PAGE 0x1000u  // the smallest page of the page tables

// kstuff's own system calls.
#define KSTUFF_REMOTE_CALL 0x500000027ull
#define KSTUFF_PRESENT 0xffffffff00000027ull
enum {
  REMOTE_CLOSE = 6,
  REMOTE_GETPID = 20,
  REMOTE_MPROTECT = 74,
  REMOTE_MLOCK = 203,
  REMOTE_MMAP = 477,
  REMOTE_SHM_OPEN = 482,
};

// struct vm_map_entry, as the SDK's kernel_set_vmem_protection reads it.
#define VM_ENTRY_START 0x20u
#define VM_ENTRY_END 0x28u
#define VM_ENTRY_PROTECTION 0x64u
#define VM_LOOKUP_ATTEMPTS 20
#define VM_LOOKUP_WAIT_USEC 200u

static int g_locked_pid = -1;
static struct {
  int pid;
  uintptr_t base;
  uint8_t* local;
  size_t size;
} g_region = {.pid = -1};
static char g_error[192] = "none";

static int fail(const char* format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(g_error, sizeof(g_error), format, args);
  va_end(args);
  return -1;
}

const char* gtav_locked_error(void) {
  return g_error;
}

void gtav_locked_begin(int pid) {
  if (g_locked_pid != pid) gtav_locked_end();
  g_locked_pid = pid;
}

int gtav_locked_active(int pid) {
  return pid > 0 && pid == g_locked_pid;
}

void gtav_locked_end(void) {
  if (g_region.local) munmap(g_region.local, g_region.size);
  memset(&g_region, 0, sizeof(g_region));
  g_region.pid = -1;
  g_locked_pid = -1;
}

// ---- kstuff's remote system call ---------------------------------------------------------------

// Runs on the game's first thread, whose own system calls can overwrite the returned value. So a
// result is a hint that callers confirm from the kernel's records.
static int remote_call(int pid, uint64_t number, const uint64_t arguments[6], uint64_t* value) {
  int error = 0;
  const int64_t result = raw_syscall(KSTUFF_REMOTE_CALL, (uint32_t)pid, number,
                                     (uint64_t)(uintptr_t)arguments, &error);
  if (error) return error;
  if (value) *value = (uint64_t)result;
  return 0;
}

int gtav_locked_remote_ready(int pid) {
  static const uint64_t none[6];
  uint64_t value = 0;
  int error = 0;
  if (pid <= 0) return 0;
  // Without kstuff this number is an ordinary one that never returns 0.
  if (raw_syscall(KSTUFF_PRESENT, 0, 0, 0, &error) != 0 || error) return 0;
  return remote_call(pid, REMOTE_GETPID, none, &value) == 0 && value == (uint64_t)pid;
}

static int remote_protect(int pid, uintptr_t addr, size_t n, int protection) {
  const uint64_t arguments[6] = {addr, n, (uint64_t)protection};
  const int error = remote_call(pid, REMOTE_MPROTECT, arguments, NULL);
  if (error) return fail("remote mprotect 0x%lx: error %d", (unsigned long)addr, error);
  return 0;
}

// ---- The game's memory map ---------------------------------------------------------------------

typedef struct VmRange {
  uint64_t start, end;
  int protection;
} VmRange;

static int vm_range_once(int pid, uintptr_t addr, VmRange* range) {
  const unsigned long entry = (unsigned long)kernel_get_vmem_entry(pid, addr);
  uint8_t protection = 0;
  if (!entry || kernel_copyout(entry + VM_ENTRY_START, &range->start, sizeof(range->start)) != 0 ||
      kernel_copyout(entry + VM_ENTRY_END, &range->end, sizeof(range->end)) != 0 ||
      kernel_copyout(entry + VM_ENTRY_PROTECTION, &protection, sizeof(protection)) != 0 ||
      addr < range->start || addr >= range->end)
    return -1;
  range->protection = protection & (PROT_READ | PROT_WRITE | PROT_EXEC);
  return 0;
}

// The map is a tree that the running game keeps rearranging while it is walked here, so a lookup
// can miss an address that is mapped. Only repeated misses count.
static int vm_range(int pid, uintptr_t addr, VmRange* range) {
  for (int attempt = 0; attempt < VM_LOOKUP_ATTEMPTS; ++attempt) {
    if (attempt) usleep(VM_LOOKUP_WAIT_USEC);
    if (vm_range_once(pid, addr, range) == 0) return 0;
  }
  return -1;
}

// The SDK looks the record up in the same way.
static int set_protection(int pid, uintptr_t addr, size_t n, int protection) {
  for (int attempt = 0; attempt < VM_LOOKUP_ATTEMPTS; ++attempt) {
    if (attempt) usleep(VM_LOOKUP_WAIT_USEC);
    if (kernel_set_vmem_protection(pid, (intptr_t)addr, n, protection) == 0) return 0;
  }
  return -1;
}

int gtav_locked_is_code(int pid, uintptr_t addr) {
  VmRange range;
  if (vm_range(pid, addr, &range) != 0) return -1;
  return (range.protection & PROT_EXEC) != 0;
}

// ---- One pointer in the game's data ------------------------------------------------------------

static int read_tables(int pid, GtavPageTables* tables) {
  if (gtav_page_tables(pid, tables) != 0)
    return fail("the page tables of pid %d are not where they should be", pid);
  return 0;
}

int gtav_locked_page_is_run_only(int pid, uintptr_t addr) {
  GtavPageTables tables;
  if (read_tables(pid, &tables) != 0) return -1;
  switch (gtav_page_kind(&tables, addr)) {
    case GTAV_PAGE_ABSENT:
    case GTAV_PAGE_READABLE:
      return 0;
    case GTAV_PAGE_RUN_ONLY:
      return 1;
    default:
      return fail("no page table entry for 0x%lx", (unsigned long)addr);
  }
}

// Write 8 bytes to a page that every level says is present, writable data.
static int write_data(int pid, uintptr_t addr, uint64_t expected, uint64_t value) {
  const uint64_t needed = GTAV_PTE_PRESENT | GTAV_PTE_WRITABLE | GTAV_PTE_USER;
  const unsigned long shown = (unsigned long)addr;
  GtavPageTables tables;
  GtavPage page, kernel;
  uint64_t now = 0;
  if (read_tables(pid, &tables) != 0) return -1;
  if (gtav_page_find(&tables, 1, addr, &page) != GTAV_PAGE_FOUND)
    return fail("0x%lx is not in memory", shown);
  if ((page.all & needed) != needed || !(page.any & GTAV_PTE_NO_EXECUTE) ||
      (page.any & GTAV_PTE_RUN_ONLY))
    return fail("0x%lx is not writable data (all=0x%llx any=0x%llx)", shown,
                (unsigned long long)page.all, (unsigned long long)page.any);
  if (!gtav_page_kernel_can_read(&tables, page.physical, sizeof(now), &kernel) ||
      !(kernel.all & GTAV_PTE_WRITABLE))
    return fail("the kernel cannot write the page of 0x%lx", shown);
  const intptr_t place = (intptr_t)(KERNEL_ADDRESS_DMAP_BASE + page.physical);
  if (kernel_copyout(place, &now, sizeof(now)) != 0 || now != expected)
    return fail("0x%lx holds 0x%llx, not 0x%llx", shown, (unsigned long long)now,
                (unsigned long long)expected);
  if (kernel_copyin(&value, place, sizeof(value)) != 0 ||
      kernel_copyout(place, &now, sizeof(now)) != 0 || now != value)
    return fail("writing 0x%lx failed", shown);
  return 0;
}

int gtav_locked_replace_pointer(int pid, uintptr_t slot, uint64_t expected, uint64_t value) {
  const uintptr_t page = slot & ~(uintptr_t)(GAME_PAGE - 1u);
  const uint64_t lock[6] = {page, GAME_PAGE};
  VmRange range;
  int result = -1;
  if (slot % sizeof(uint64_t)) return fail("0x%lx is not aligned", (unsigned long)slot);
  if (vm_range(pid, slot, &range) != 0) return fail("0x%lx is not mapped", (unsigned long)slot);
  if ((range.protection & PROT_EXEC) || !(range.protection & PROT_READ))
    return fail("0x%lx is not data (protection %d)", (unsigned long)slot, range.protection);
  // The slot is read-only to the game. Opening and locking the page gives the game a private copy
  // that is in memory; the game only ever sees its own data.
  const int read_only = !(range.protection & PROT_WRITE);
  if (read_only && remote_protect(pid, page, GAME_PAGE, PROT_READ | PROT_WRITE) != 0) return -1;
  const int error = remote_call(pid, REMOTE_MLOCK, lock, NULL);
  if (error)
    fail("remote mlock 0x%lx: error %d", (unsigned long)page, error);
  else
    result = write_data(pid, slot, expected, value);
  if (read_only) {
    char kept[sizeof(g_error)];
    memcpy(kept, g_error, sizeof(kept));
    if (remote_protect(pid, page, GAME_PAGE, range.protection) != 0)
      gtav_logf("locked: the page at 0x%lx stays writable: %s", (unsigned long)page, g_error);
    memcpy(g_error, kept, sizeof(g_error));
  }
  return result;
}

// ---- The shared region -------------------------------------------------------------------------

// Any process could open the memory while it has a name, so the name cannot be guessed and lasts
// only until the game has opened it.
static uint8_t* create_shared(size_t size, char name[40]) {
  uint8_t* local = NULL;
  uint32_t random[4] = {(uint32_t)getpid(), (uint32_t)time(NULL)};
  kernel_random(random, sizeof(random));
  snprintf(name, 40, "/%08x%08x%08x%08x", random[0], random[1], random[2], random[3]);
  const mode_t before = umask(0);
  // The game is another user.
  const int fd = shm_open(name, O_CREAT | O_EXCL | O_RDWR, 0666);
  umask(before);
  if (fd < 0) {
    fail("shm_open: errno %d", errno);
    return NULL;
  }
  if (ftruncate(fd, (off_t)size) == 0) {
    void* mapped = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mapped != MAP_FAILED) local = mapped;
  }
  if (!local) {
    fail("shared memory of 0x%zx bytes: errno %d", size, errno);
    shm_unlink(name);
  }
  close(fd);
  return local;
}

// The mapping starts where the call says, spans the region, and shows what the loader wrote.
static int confirm_mapping(int pid, uintptr_t base, uint8_t* local, size_t size) {
  const uint64_t mark = 0x6b72616d76617467ull ^ ((uint64_t)getpid() << 32) ^ base;
  uint8_t* const place = local + size - GAME_PAGE;
  VmRange range;
  uint64_t seen = 0;
  if (base < 0x10000u || base >= 0x800000000000ull || base % GAME_PAGE ||
      vm_range(pid, base, &range) != 0 || range.start != base || range.end != base + size ||
      range.protection != (PROT_READ | PROT_WRITE))
    return fail("0x%lx is not the shared region in the game's memory map", (unsigned long)base);
  memcpy(place, &mark, sizeof(mark));
  const int read = mdbg_copyout(pid, (intptr_t)(base + size - GAME_PAGE), &seen, sizeof(seen));
  memset(place, 0, sizeof(mark));
  if (read != 0)
    gtav_logf("locked: the region's content is unchecked, the debug service cannot read it");
  else if (seen != mark)
    return fail("the game sees other memory at 0x%lx", (unsigned long)base);
  return 0;
}

int gtav_locked_region_create(int pid, size_t size, uintptr_t* base_out) {
  uint64_t fd = 0, base = 0;
  int result = -1;
  *base_out = 0;
  if (!gtav_locked_active(pid)) return fail("pid %d is not in the locked lane", pid);
  if (g_region.local) return fail("the game already has a region");
  if (!size || size % GAME_PAGE) return fail("region size 0x%zx is not whole pages", size);
  char name[40];
  uint8_t* const local = create_shared(size, name);
  if (local) {
    // The name is read from this process, which is the one making the call.
    const uint64_t open[6] = {(uint64_t)(uintptr_t)name, O_RDWR};
    int error = remote_call(pid, REMOTE_SHM_OPEN, open, &fd);
    shm_unlink(name);
    if (error) {
      fail("remote shm_open: error %d", error);
    } else {
      const uint64_t map[6] = {0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0};
      const uint64_t shut[6] = {fd};
      error = remote_call(pid, REMOTE_MMAP, map, &base);
      remote_call(pid, REMOTE_CLOSE, shut, NULL);
      if (error)
        fail("remote mmap: error %d", error);
      else
        result = confirm_mapping(pid, (uintptr_t)base, local, size);
    }
  }
  if (result != 0) {
    if (local) munmap(local, size);
    return -1;
  }
  g_region.pid = pid;
  g_region.base = (uintptr_t)base;
  g_region.local = local;
  g_region.size = size;
  *base_out = (uintptr_t)base;
  return 0;
}

void* gtav_locked_region_at(int pid, uintptr_t addr, size_t n) {
  if (!g_region.local || pid != g_region.pid || addr < g_region.base) return NULL;
  const size_t place = addr - g_region.base;
  return n <= g_region.size && place <= g_region.size - n ? g_region.local + place : NULL;
}

int gtav_locked_region_run_only(int pid, uintptr_t addr, size_t n) {
  VmRange range;
  if (!n || addr % GAME_PAGE || n % GAME_PAGE || !gtav_locked_region_at(pid, addr, n))
    return fail("0x%lx+0x%zx is not whole pages of the region", (unsigned long)addr, n);
  // The system runs nothing that was mapped writable, so this edits its record, which covers a
  // whole mapping. Removing the write right first gives these pages a record of their own.
  if (remote_protect(pid, addr, n, PROT_READ) != 0) return -1;
  if (vm_range(pid, addr, &range) != 0 || range.start != addr || range.end != addr + n ||
      range.protection != PROT_READ)
    return fail("the code pages at 0x%lx have no record of their own", (unsigned long)addr);
  if (set_protection(pid, addr, n, PROT_READ | PROT_EXEC) != 0 ||
      vm_range(pid, addr, &range) != 0 || range.start != addr || range.end != addr + n ||
      range.protection != (PROT_READ | PROT_EXEC))
    return fail("the code pages at 0x%lx did not become runnable", (unsigned long)addr);
  return 0;
}
