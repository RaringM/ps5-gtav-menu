// ps5-payload-sdk implementation of the process-control backend.
//
// Built only in the on-console payload build (it includes <ps5/kernel.h>).
// Foreground discovery uses system-service queries; symbol resolution and memory
// transfers use SDK kernel helpers. No operation can stop or elevate the target.

#include "gtavmenu/proc_backend.h"

#include "gtavmenu/inject_lock.h"
#include "gtavmenu/locked_game.h"
#include "gtavmenu/log.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/param.h>
#include <sys/proc.h>
#include <sys/resourcevar.h>
#include <sys/types.h>
#include <unistd.h>

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

// Foreground big-app discovery (libSceSystemService + libSceSysCore). This is the
// method the proven etaHEN loader uses on this console; the earlier sysctl +
// sceKernelGetAppInfo enumeration did not match the running game.
int sceSystemServiceGetAppIdOfRunningBigApp(void);
int sceSystemServiceGetAppTitleId(int app_id, char* title_id);
int _sceApplicationGetAppId(int pid, int* app_id);

static char g_last_error[192] = "none";

static int fail(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vsnprintf(g_last_error, sizeof(g_last_error), fmt, args);
  va_end(args);
  g_last_error[sizeof(g_last_error) - 1] = '\0';
  return -1;
}

const char* gtav_proc_last_error(void) {
  return g_last_error;
}

// From firmware 14.00 on the hypervisor can keep a game's code execute-only. A read or write of
// such a page through the kernel's direct map, which the SDK's kernel_proc_copy* fall back to,
// resets the console at once. The debug service refuses the page instead, or reports success and
// copies nothing or only zeros. So on such firmware a read uses the debug service only, and a write
// or protection change needs a page that service could read. That answer is known from 14.40 on;
// init refuses 14.00 to 14.23. Zeros can also be real data, so they pass here: build detection
// stops on them, because it compares code bytes that are never zero before anything writes to the
// game.
#define GTAV_FW_CAN_LOCK_CODE 0x1400u
#define GTAV_FW_LOCK_ANSWER_KNOWN 0x1440u
#define GTAV_LOCK_CHUNK 0x1000u

static const char* g_firmware_refusal;
static const char kLockedCode[] =
    "GTAVMenu cannot read the game's code. Firmware 14.40 and newer locks it on official copies. "
    "The menu was not started.";

const char* gtav_proc_firmware_refusal(void) {
  return g_firmware_refusal;
}

// A test build never shipped: it acts on any firmware as if the game's code were locked, so that
// the locked-code lane can run on a console that does not lock it.
#ifndef GTAV_PRETEND_LOCKED
#define GTAV_PRETEND_LOCKED 0
#endif

static int firmware_can_lock_code(void) {
  static uint32_t firmware;
  if (GTAV_PRETEND_LOCKED) return 1;
  if (firmware == 0) firmware = kernel_get_fw_version() >> 16;
  return firmware >= GTAV_FW_CAN_LOCK_CODE;
}

// Read with the debug service alone. Each chunk is filled with a marker first; when two different
// markers both survive, nothing was copied, whatever the service reported.
static int read_unlocked(int pid, uintptr_t addr, void* buf, size_t n) {
#if GTAV_PRETEND_LOCKED
  for (uintptr_t at = addr; at < addr + n; at = (at | (GTAV_LOCK_CHUNK - 1u)) + 1u) {
    const int code = gtav_locked_is_code(pid, at);
    if (code < 0) return fail("no memory map record: addr=0x%lx", (unsigned long)at);
    if (code) {
      g_firmware_refusal = kLockedCode;
      return fail("pretending that code is locked: addr=0x%lx", (unsigned long)at);
    }
  }
#endif
  static const uint8_t markers[] = {0xa5, 0x5a};
  uint8_t chunk[GTAV_LOCK_CHUNK];
  size_t done = 0;
  int any = 0;
  while (done < n) {
    const uintptr_t at = addr + done;
    size_t size = GTAV_LOCK_CHUNK - (at & (GTAV_LOCK_CHUNK - 1u));
    int copied = 0;
    if (size > n - done) size = n - done;
    for (size_t pass = 0; pass < sizeof(markers) && !copied; ++pass) {
      memset(chunk, markers[pass], size);
      if (mdbg_copyout(pid, (intptr_t)at, chunk, size) != 0) break;
      for (size_t i = 0; i < size && !copied; ++i) copied = chunk[i] != markers[pass];
    }
    if (!copied) {
      g_firmware_refusal = kLockedCode;
      return fail("page not readable, possibly locked code: pid=%d addr=0x%lx", pid,
                  (unsigned long)at);
    }
    for (size_t i = 0; i < size && !any; ++i) any = chunk[i] != 0;
    memcpy((uint8_t*)buf + done, chunk, size);
    done += size;
  }
  g_firmware_refusal = any ? NULL : kLockedCode;
  return 0;
}

// Every page of the range must be readable before anything else touches it.
static int require_unlocked(int pid, uintptr_t addr, size_t n) {
  const uintptr_t end = addr + n;
  uint8_t byte;
  if (end < addr) return fail("address range wraps: addr=0x%lx", (unsigned long)addr);
  for (uintptr_t at = addr; at < end; at = (at | (GTAV_LOCK_CHUNK - 1u)) + 1u) {
    if (read_unlocked(pid, at, &byte, 1) != 0) return -1;
  }
  return 0;
}

int gtav_proc_code_is_locked(int pid, uintptr_t addr) {
  if (GTAV_PRETEND_LOCKED) return gtav_locked_is_code(pid, addr) == 1;
  return firmware_can_lock_code() && gtav_locked_page_is_run_only(pid, addr) == 1;
}

// A direct-map write must also miss pages whose table entry says run-only, however they read.
static int require_writable(int pid, uintptr_t addr, size_t n) {
  if (gtav_locked_active(pid))
    return fail("write outside the shared region refused: addr=0x%lx", (unsigned long)addr);
  if (require_unlocked(pid, addr, n) != 0) return -1;
  for (uintptr_t at = addr; at < addr + n; at = (at | (GTAV_LOCK_CHUNK - 1u)) + 1u) {
    const int locked = gtav_locked_page_is_run_only(pid, at);
    if (locked < 0) return fail("%s", gtav_locked_error());
    if (locked) {
      g_firmware_refusal = kLockedCode;
      return fail("page is locked code: pid=%d addr=0x%lx", pid, (unsigned long)at);
    }
  }
  return 0;
}

int gtav_proc_backend_init(void) {
  // The SDK CRT (__kernel_init) binds kernel R/W before main(); a zero firmware
  // version means that binding did not happen (payload not launched with a valid
  // kernel R/W context).
  if (kernel_get_fw_version() == 0) {
    return fail("kernel R/W unavailable (payload_args missing)");
  }
  const uint32_t firmware = kernel_get_fw_version() >> 16;
  if (firmware >= GTAV_FW_CAN_LOCK_CODE && firmware < GTAV_FW_LOCK_ANSWER_KNOWN) {
    g_firmware_refusal =
        "GTAVMenu does not support firmware 14.00 to 14.23. The game was not touched.";
    return fail("firmware 0x%x can lock the game's code", kernel_get_fw_version());
  }
  return 0;
}

int gtav_proc_foreground(char* title_id, size_t title_capacity, int* pid_out, uint64_t* token_out) {
  char tid[128], check[128];
  int appid;
  int pid;
  if (!title_id || title_capacity < 10u || !pid_out || !token_out)
    return fail("foreground: invalid argument");
  title_id[0] = 0;
  *pid_out = -1;
  *token_out = 0;
  appid = sceSystemServiceGetAppIdOfRunningBigApp();
  if (appid <= 0) return fail("foreground: no running big app (appid=%d)", appid);
  memset(tid, 0, sizeof(tid));
  if (sceSystemServiceGetAppTitleId(appid, tid) != 0)
    return fail("foreground: title query failed appid=0x%x", appid);
  const size_t title_length = strnlen(tid, sizeof(tid));
  if (!title_length || title_length >= sizeof(tid) || title_length >= title_capacity)
    return fail("foreground: invalid title appid=0x%x", appid);
  for (pid = 1; pid <= 9999; ++pid) {
    int current = 0;
    if (_sceApplicationGetAppId(pid, &current) < 0 || current != appid) continue;
    memset(check, 0, sizeof(check));
    if (sceSystemServiceGetAppIdOfRunningBigApp() != appid ||
        sceSystemServiceGetAppTitleId(appid, check) != 0 || memcmp(tid, check, sizeof(tid)) != 0 ||
        _sceApplicationGetAppId(pid, &current) < 0 || current != appid)
      return fail("foreground: instance changed during discovery");
    memcpy(title_id, tid, title_length + 1u);
    *pid_out = pid;
    *token_out = (uint64_t)appid;
    return 0;
  }
  return fail("foreground: no pid for appid 0x%x (%s)", appid, tid);
}

uint64_t gtav_proc_foreground_app_id(void) {
  const int appid = sceSystemServiceGetAppIdOfRunningBigApp();
  return appid > 0 ? (uint64_t)appid : 0;
}

int gtav_proc_find_game(const char* title_id, int* pid_out) {
  char foreground[128];
  uint64_t token;
  if (!title_id || !pid_out) return fail("find_game: null argument");
  if (gtav_proc_foreground(foreground, sizeof(foreground), pid_out, &token) != 0) return -1;
  if (strcmp(foreground, title_id) != 0) {
    *pid_out = -1;
    return fail("find_game: foreground app is %s, not %s", foreground, title_id);
  }
  return 0;
}

uint64_t gtav_proc_app_id(int pid) {
  int appid = 0;
  if (pid <= 0) {
    return 0;
  }
  // _sceApplicationGetAppId maps a pid to its (per-launch unique) app id. No ptrace involved, so
  // it is safe against a dying/recycled target. <0 / non-positive => unknown.
  if (_sceApplicationGetAppId(pid, &appid) < 0 || appid <= 0) {
    return 0;
  }
  return (uint64_t)appid;
}

// p_start is immutable for the process lifetime. Do not use kernel_get_proc() here: the SDK
// intentionally caches pid->proc results and therefore cannot distinguish a fast pid reuse, which
// is exactly the transition this token must detect. Freeze the target SDK ABI used by the host-side
// ps5debug reader as well; an SDK layout change must fail the build instead of silently changing
// the cross-route token.
_Static_assert(offsetof(struct proc, p_stats) == 0x58u, "unexpected target struct proc.p_stats");
_Static_assert(offsetof(struct pstats, p_start) == 0x110u, "unexpected target pstats.p_start");
#define GTAV_KERNEL_PROC_P_STATS_OFFSET ((uintptr_t)offsetof(struct proc, p_stats))
#define GTAV_KERNEL_PSTATS_P_START_OFFSET ((uintptr_t)offsetof(struct pstats, p_start))

static intptr_t gtav_proc_find_uncached(int pid) {
  intptr_t proc = 0;
  unsigned int guard;
  if (pid <= 0 || kernel_copyout(KERNEL_ADDRESS_ALLPROC, &proc, sizeof(proc)) != 0) {
    return 0;
  }
  for (guard = 0; proc != 0 && guard < 4096u; ++guard) {
    int current_pid = 0;
    intptr_t next = 0;
    if (kernel_copyout(proc + KERNEL_OFFSET_PROC_P_PID, &current_pid, sizeof(current_pid)) != 0) {
      return 0;
    }
    if (current_pid == pid) {
      return proc;
    }
    if (kernel_copyout(proc, &next, sizeof(next)) != 0 || next == proc) {
      return 0;
    }
    proc = next;
  }
  return 0;
}

uint64_t gtav_proc_start_token(int pid) {
  intptr_t proc = gtav_proc_find_uncached(pid);
  intptr_t pstats = 0;
  int64_t started[2] = {0, 0};
  if (proc == 0 ||
      kernel_copyout(proc + GTAV_KERNEL_PROC_P_STATS_OFFSET, &pstats, sizeof(pstats)) != 0 ||
      pstats == 0 ||
      kernel_copyout(pstats + GTAV_KERNEL_PSTATS_P_START_OFFSET, started, sizeof(started)) != 0) {
    return 0;
  }
  return gtav_inject_process_start_token(started[0], started[1]);
}

// Best-effort: log every loaded module's handle + path for the target, so a failed
// resolve shows the real on-console basenames to match against. Mirrors the SDK's
// dynlib walk (list head at kproc+0x3e8; per node: next@0, path@8, handle@40). Logs
// at most once per process. Read-only (kernel copyout); never fatal.
static void log_module_list_once(int pid) {
  static int logged = 0;
  unsigned long kproc;
  unsigned long node;
  unsigned long kpath;
  unsigned long handle;
  char path[256];
  int i;

  if (logged) {
    return;
  }
  logged = 1;

  kproc = (unsigned long)kernel_get_proc(pid);
  if (kproc == 0) {
    gtav_logf("modlist: kernel_get_proc failed");
    return;
  }
  if (kernel_copyout((intptr_t)(kproc + 0x3e8), &node, sizeof(node)) < 0 || node == 0) {
    gtav_logf("modlist: dynlib list head unreadable");
    return;
  }
  gtav_logf("modlist: loaded modules for pid=%d:", pid);
  for (i = 0; i < 256; ++i) {
    if (kernel_copyout((intptr_t)node, &node, sizeof(node)) < 0 || node == 0) {
      break;
    }
    if (kernel_copyout((intptr_t)(node + 8), &kpath, sizeof(kpath)) < 0) {
      break;
    }
    memset(path, 0, sizeof(path));
    if (kpath == 0 || kernel_copyout((intptr_t)kpath, path, sizeof(path) - 1) < 0) {
      path[0] = '?';
    }
    if (kernel_copyout((intptr_t)(node + 40), &handle, sizeof(handle)) < 0) {
      break;
    }
    gtav_logf("modlist:   handle=0x%lx %s", handle, path);
  }
}

int gtav_proc_resolve_sym(int pid, GtavProcSym sym, uintptr_t* addr_out) {
  const char* lib;
  const char* name;
  const char* candidates[3];
  int ncand = 0;
  int i;

  if (addr_out == NULL) {
    return fail("resolve_sym: null out");
  }
  if (gtav_proc_symbol_name(sym, &lib, &name) != 0) {
    return fail("resolve_sym: unknown symbol id %d", (int)sym);
  }

  // Primary basename from the table, plus the libkernel split-module variants:
  // a symbol may live in (or only be exported from) libkernel_web / libkernel_sys.
  candidates[ncand++] = lib;
  if (strcmp(lib, "libkernel.sprx") == 0) {
    candidates[ncand++] = "libkernel_web.sprx";
    candidates[ncand++] = "libkernel_sys.sprx";
  }

  for (i = 0; i < ncand; ++i) {
    uint32_t handle = 0;
    intptr_t addr;
    if (kernel_dynlib_handle(pid, candidates[i], &handle) != 0) {
      continue;
    }
    addr = kernel_dynlib_dlsym(pid, handle, name);
    if (addr != 0) {
      *addr_out = (uintptr_t)addr;
      return 0;
    }
  }

  log_module_list_once(pid);
  return fail("resolve_sym: %s not found (tried %s + libkernel variants)", name, lib);
}

int gtav_proc_resolve_named(int pid, const char* const* libs, int nlibs, const char* name,
                            uintptr_t* addr_out) {
  // libkernel split-module fallbacks, appended after the caller's candidate list so
  // a libkernel symbol resolves even if DT_NEEDED only names one variant.
  static const char* const kFallback[] = {"libkernel.sprx", "libkernel_web.sprx",
                                          "libkernel_sys.sprx"};
  int i;

  if (libs == NULL || name == NULL || addr_out == NULL) {
    return fail("resolve_named: null argument");
  }

  for (i = 0; i < nlibs + (int)(sizeof(kFallback) / sizeof(kFallback[0])); ++i) {
    const char* lib = (i < nlibs) ? libs[i] : kFallback[i - nlibs];
    uint32_t handle = 0;
    intptr_t addr;
    if (lib == NULL || kernel_dynlib_handle(pid, lib, &handle) != 0) {
      continue;
    }
    addr = kernel_dynlib_dlsym(pid, handle, name);
    if (addr != 0) {
      *addr_out = (uintptr_t)addr;
      return 0;
    }
  }
  return fail("resolve_named: %s not found in any candidate library", name);
}

// Keep the strict lane's diagnostic for legacy allocation/thread entry points. They
// remain refusal-only ABI hooks for the generic ELF mapper; the cave and game thread
// own all production allocation and worker starts.
static int refuse_target_stop(int pid) {
  return fail("attach: refused, this build may not stop the target (NOSTOP_STRICT) pid=%d", pid);
}

// Resolve the libkernel `syscall` instruction gadget (NID "HoLVWNanBBc" + 0xa),
// trying the usual module handles. Lets us invoke a raw syscall in the target
// instead of single-stepping a whole libc wrapper.
static intptr_t resolve_syscall_gadget(int pid) {
  static const char* nid = "HoLVWNanBBc";
  intptr_t addr = kernel_dynlib_resolve(pid, 0x1, nid);
  if (addr == 0) {
    addr = kernel_dynlib_resolve(pid, 0x2001, nid);
  }
  return addr ? addr + 0xa : 0;
}

// Public wrapper: injected code needs this address baked into it, and the resolve is a kernel
// dynlib walk, so it costs the game nothing.
int gtav_proc_resolve_syscall_gadget(int pid, uintptr_t* addr_out) {
  intptr_t gadget;
  if (addr_out == NULL) {
    return fail("resolve_syscall_gadget: invalid argument");
  }
  *addr_out = 0;
  gadget = resolve_syscall_gadget(pid);
  if (gadget == 0) {
    return fail("resolve_syscall_gadget: not found in pid=%d", pid);
  }
  *addr_out = (uintptr_t)gadget;
  return 0;
}

// Preserve the plain-transfer argument contract without a target-side fallback.
static int proc_io_refused(int pid, void* buf, size_t n, const char* what) {
  if (pid <= 0 || buf == NULL) {
    return fail("%s: invalid argument pid=%d", what, pid);
  }
  if (n == 0) {
    return 0;
  }
  return refuse_target_stop(pid);
}

// Refuse the transfer rather than stopping the target. The last error is left exactly as the kernel
// path set it, so the caller reports why the transfer failed (e.g. a non-resident page) rather than
// a generic refusal; only the first refusal is logged, for the same reason as above.
static int nostop_strict_refuse(const char* what, uintptr_t addr) {
  static int refused = 0;
  if (!refused) {
    refused = 1;
    gtav_logf("nostop: STRICT refuses ptrace for %s @0x%lx (%s); failing the transfer instead",
              what, (unsigned long)addr, gtav_proc_last_error());
  }
  return -1;
}

int gtav_proc_read(int pid, uintptr_t addr, void* buf, size_t n) {
  if (pid > 0 && buf != NULL && n != 0) {
    if (gtav_proc_read_nostop(pid, addr, buf, n) == 0) {
      return 0;
    }
    return nostop_strict_refuse("read", addr);
  }
  return proc_io_refused(pid, buf, n, "read");
}

// Copy through the kernel rather than ptrace: the target never stops, and page protections are
// ignored, so execute-only .text is readable and writable without a protect call.
//
// kernel_proc_copyin/copyout try the debug-memory service first and fall back to walking the
// target's page tables and copying through the kernel direct map. That fallback is not optional on
// firmware >= 8.40, where the debug-memory WRITE service returns EPERM outright -- the reason the
// bootstrap probe failed with `mdbg_copyin failed ... errno=1`.
// Older SDKs expose only the mdbg half; GTAV_SDK_HAS_PROC_COPYIO says which is available, so the
// loader still builds against either. Note the DMAP fallback reaches RESIDENT pages only.
#ifndef GTAV_SDK_HAS_PROC_COPYIO
#define GTAV_SDK_HAS_PROC_COPYIO 0
#endif

// The region is live in the game: a word the worker waits for must arrive whole and after the rest.
static void copy_shared(void* to, const void* from, size_t n) {
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  if (n == sizeof(uint64_t) && !((uintptr_t)to % n) && !((uintptr_t)from % n))
    __atomic_store_n((uint64_t*)to, __atomic_load_n((const uint64_t*)from, __ATOMIC_ACQUIRE),
                     __ATOMIC_RELEASE);
  else if (n == sizeof(uint32_t) && !((uintptr_t)to % n) && !((uintptr_t)from % n))
    __atomic_store_n((uint32_t*)to, __atomic_load_n((const uint32_t*)from, __ATOMIC_ACQUIRE),
                     __ATOMIC_RELEASE);
  else
    memcpy(to, from, n);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

int gtav_proc_read_nostop(int pid, uintptr_t addr, void* buf, size_t n) {
  if (pid <= 0 || buf == NULL) {
    return fail("read_nostop: invalid argument pid=%d", pid);
  }
  if (n == 0) {
    return 0;
  }
  const void* shared = gtav_locked_region_at(pid, addr, n);
  if (shared) {
    copy_shared(buf, shared, n);
    return 0;
  }
  if (firmware_can_lock_code()) return read_unlocked(pid, addr, buf, n);
#if GTAV_SDK_HAS_PROC_COPYIO
  if (kernel_proc_copyout(pid, (intptr_t)addr, buf, n) != 0) {
    return fail("read_nostop: kernel_proc_copyout failed pid=%d addr=0x%lx errno=%d", pid,
                (unsigned long)addr, errno);
  }
#else
  if (mdbg_copyout(pid, (intptr_t)addr, buf, n) != 0) {
    return fail("read_nostop: mdbg_copyout failed pid=%d addr=0x%lx errno=%d", pid,
                (unsigned long)addr, errno);
  }
#endif
  return 0;
}

int gtav_proc_write_nostop(int pid, uintptr_t addr, const void* buf, size_t n) {
  if (pid <= 0 || buf == NULL) {
    return fail("write_nostop: invalid argument pid=%d", pid);
  }
  if (n == 0) {
    return 0;
  }
  void* shared = gtav_locked_region_at(pid, addr, n);
  if (shared) {
    copy_shared(shared, buf, n);
    return 0;
  }
  if (firmware_can_lock_code() && require_writable(pid, addr, n) != 0) return -1;
#if GTAV_SDK_HAS_PROC_COPYIO
  if (kernel_proc_copyin(pid, buf, (intptr_t)addr, n) != 0) {
    return fail("write_nostop: kernel_proc_copyin failed pid=%d addr=0x%lx errno=%d", pid,
                (unsigned long)addr, errno);
  }
#else
  if (mdbg_copyin(pid, buf, (intptr_t)addr, n) != 0) {
    return fail(
        "write_nostop: mdbg_copyin failed pid=%d addr=0x%lx errno=%d (this SDK has no "
        "page-table fallback; firmware >= 8.40 refuses debug-memory writes)",
        pid, (unsigned long)addr, errno);
  }
#endif
  return 0;
}

int gtav_proc_write(int pid, uintptr_t addr, const void* buf, size_t n) {
  if (pid > 0 && buf != NULL && n != 0) {
    if (gtav_proc_write_nostop(pid, addr, buf, n) == 0) {
      return 0;
    }
    return nostop_strict_refuse("write", addr);
  }
  return proc_io_refused(pid, (void*)(uintptr_t)buf, n, "write");
}

// One-level pointer-chain read through the kernel without stopping the target.
// Reachable, null-base and value-read outcomes are documented in proc_backend.h.
int gtav_proc_read_chain(int pid, uintptr_t anchor, uintptr_t offset, size_t n, uint64_t* base_out,
                         void* value_out, int* value_read) {
  uint64_t base = 0;

  if (base_out != NULL) {
    *base_out = 0;
  }
  if (value_read != NULL) {
    *value_read = 0;
  }
  if (pid <= 0 || value_out == NULL || n == 0 || n > sizeof(uint64_t)) {
    return fail("read_chain: invalid argument pid=%d n=%zu", pid, n);
  }
  // Two mdbg reads and no stop at all, so the watch lane's readiness poll costs the game nothing.
  if (gtav_proc_read_nostop(pid, anchor, &base, sizeof(base)) == 0) {
    if (base_out != NULL) {
      *base_out = base;
    }
    if (base != 0 && gtav_proc_read_nostop(pid, (uintptr_t)base + offset, value_out, n) == 0 &&
        value_read != NULL) {
      *value_read = 1;
    }
    return 0;
  }
  return nostop_strict_refuse("read_chain base", anchor);
}

int gtav_proc_protect(int pid, uintptr_t addr, size_t n, int prot) {
  if (gtav_locked_active(pid))
    return fail("protection change refused: addr=0x%lx", (unsigned long)addr);
  // One page answers for the range: a range is part of one mapping, and code is locked per segment.
  if (firmware_can_lock_code() && require_unlocked(pid, addr, 1) != 0) return -1;
  if (kernel_set_vmem_protection(pid, (intptr_t)addr, n, prot) != 0) {
    return fail("protect: failed pid=%d addr=0x%lx errno=%d", pid, (unsigned long)addr, errno);
  }
  return 0;
}

int gtav_proc_alloc_exec(int pid, size_t n, uintptr_t* addr_out, int* allocation_may_exist_out) {
  if (addr_out == NULL || n == 0) {
    return fail("alloc_exec: invalid argument");
  }
  *addr_out = 0;
  if (allocation_may_exist_out != NULL) {
    *allocation_may_exist_out = 0;
  }
  return refuse_target_stop(pid);
}

int gtav_proc_start_thread(int pid, uintptr_t entry, uintptr_t arg, int* tid_out) {
  uintptr_t create_addr;
  (void)arg;
  (void)tid_out;
  if (entry == 0) {
    return fail("start_thread: null entry");
  }
  if (gtav_proc_resolve_sym(pid, GTAV_PROC_SYM_PTHREAD_CREATE, &create_addr) != 0) {
    return -1;
  }
  return refuse_target_stop(pid);
}
