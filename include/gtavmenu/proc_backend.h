#pragma once

// Process-control / injection backend.
//
// One small C ABI the loader uses to reach the running game process: find it,
// resolve symbols inside it and read/write its memory. Nothing here stops the
// target or changes its credentials. The game-thread bootstrap owns allocation
// and the frame hook starts the worker.
//
// The interface is deliberately enabler-agnostic. The default implementation
// (src/common/proc_backend_sdk.c) is built on the in-repo ps5-payload-sdk
// primitives (ps5/kernel.h and ps5/mdbg.h) -- no etaHEN, no libhijacker.
//
// The pure helper gtav_proc_symbol_name carries no SDK dependency, so it compiles
// and is unit-tested on the host. The remaining
// operations are hardware glue implemented by the SDK backend.
//
// Error convention: 0 on success, -1 on failure. gtav_proc_last_error() returns
// a human-readable string describing the most recent failure.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Logical symbols the loader resolves inside the target process. Kept as an enum
// (not raw names at call sites) so the lib/symbol mapping lives in one table that
// host tests can validate.
typedef enum {
  GTAV_PROC_SYM_SCE_PAD_READ_STATE = 0,
  GTAV_PROC_SYM_LOAD_START_MODULE,
  GTAV_PROC_SYM_DLSYM,
  GTAV_PROC_SYM_MMAP,            // game-thread bootstrap allocation
  GTAV_PROC_SYM_PTHREAD_CREATE,  // game-thread worker start
  GTAV_PROC_SYM__COUNT
} GtavProcSym;

// vm protection bits as understood by kernel_set_vmem_protection().
#define GTAV_PROC_PROT_READ 0x1
#define GTAV_PROC_PROT_WRITE 0x2
#define GTAV_PROC_PROT_EXEC 0x4

// ---- Pure helpers (host-testable, no SDK dependency) --------------------------

// Map a logical symbol to the (library basename, symbol name) the backend feeds
// to kernel_dynlib_handle()/kernel_dynlib_dlsym(). Returns 0 and sets *lib_out
// and *sym_out on success; -1 for an unknown id.
int gtav_proc_symbol_name(GtavProcSym sym, const char** lib_out, const char** sym_out);

// ---- Backend operations (implemented by the SDK backend) ----------------------

// Bind kernel R/W from the payload_args handed to _start(). Must be called once
// before any other backend op. Returns -1 if the payload was not launched with a
// valid kernel R/W context, or on firmware the backend refuses (gtav_proc_firmware_refusal).
int gtav_proc_backend_init(void);

// Find the running big-app whose title id matches title_id (e.g. "PPSA04264").
// Writes its pid to *pid_out. Returns -1 if not running.
int gtav_proc_find_game(const char* title_id, int* pid_out);

// Read one coherent foreground big-app identity. Rechecks title, app id and pid
// after enumeration; a launch/foreground change fails instead of returning a mix.
int gtav_proc_foreground(char* title_id, size_t title_capacity, int* pid_out, uint64_t* token_out);

// The running big app's id (unique per launch), 0 when there is none. One system-service call with
// no pid scan: cheap enough to poll every few milliseconds for a launch or an exit.
uint64_t gtav_proc_foreground_app_id(void);

// Per-instance identity for `pid`: the system app id, which is unique per app launch. Lets a caller
// distinguish a recycled-same-pid NEW game instance from the original (the app id changes across a
// relaunch even if the pid is reused). Returns the app id (>0) or 0 if unknown -- the pid is not a
// running app, or the query failed. Callers treat 0 as "unknown" (never a mismatch).
uint64_t gtav_proc_app_id(int pid);

// Per-launch token derived from the target kernel proc's immutable pstats.p_start timestamp. This
// is the shared on-disk ownership identity for production and guarded ps5debug injection; app id
// remains the production transaction identity. The allproc walk is deliberately uncached so a
// recycled pid cannot inherit a stale proc pointer. Returns 0 when the process/start record cannot
// be verified.
uint64_t gtav_proc_start_token(int pid);

// Resolve a logical symbol to its runtime address inside the target.
int gtav_proc_resolve_sym(int pid, GtavProcSym sym, uintptr_t* addr_out);

// Resolve an arbitrary symbol by name, trying each candidate library basename (e.g.
// the injected ELF's DT_NEEDED list) in order. Writes the runtime address to
// *addr_out. Returns 0 on the first hit, -1 if no library exports it.
// Resolve libkernel's `syscall; ret` gadget inside the target. PS5 rejects a syscall instruction
// that does not originate from libkernel, so code injected into the game must call through this
// rather than emitting its own. Resolution is a kernel dynlib walk -- no ptrace, so it is safe
// against a live game. Returns 0 and writes *addr_out, or -1 when the gadget cannot be resolved.
int gtav_proc_resolve_syscall_gadget(int pid, uintptr_t* addr_out);

int gtav_proc_resolve_named(int pid, const char* const* libs, int nlibs, const char* name,
                            uintptr_t* addr_out);

// Read/write target memory through the kernel. n may exceed one word. A failed
// transfer preserves the kernel-path error and never falls back to stopping the target.
int gtav_proc_read(int pid, uintptr_t addr, void* buf, size_t n);
int gtav_proc_write(int pid, uintptr_t addr, const void* buf, size_t n);

// Read/write target memory WITHOUT stopping it: the debug-memory path (mdbg), which copies through
// the kernel and never PT_ATTACHes. Measured on 01.010.002: a handful of PT_ATTACH/PT_DETACH cycles
// against a live GTA permanently jams its streaming I/O ring (reads stay submitted, completions
// never arrive), while hundreds of mdbg reads from the host disturb nothing.
// These also ignore page protections, so a caller reading
// execute-only .text needs no gtav_proc_protect first. Returns 0 on success, -1 if the debug-memory
// path is unavailable or the transfer failed. There is no target-stop fallback.
// On firmware 14.40 and newer a page whose code the console has locked fails both, untouched.
int gtav_proc_read_nostop(int pid, uintptr_t addr, void* buf, size_t n);
int gtav_proc_write_nostop(int pid, uintptr_t addr, const void* buf, size_t n);

// Read a one-level pointer chain with two kernel transfers and no target stop:
//   base = *(uint64_t*)anchor; then, if base != 0, read `n` bytes (1..8) at base + offset.
// Writes the intermediate base to *base_out (may be NULL). A null base is reachable
// but not ready. Sets *value_read (may be NULL) only when the second read succeeds.
// Returns 0 if the base read reached the target, even if the base is null or the
// value read failed; -1 if the base read failed. The two reads are not atomic.
int gtav_proc_read_chain(int pid, uintptr_t anchor, uintptr_t offset, size_t n, uint64_t* base_out,
                         void* value_out, int* value_read);

// Change protection on a range of the target's address space.
int gtav_proc_protect(int pid, uintptr_t addr, size_t n, int prot);

// Refusal-only compatibility hooks for the generic ELF mapper. The SDK backend
// cannot allocate memory or start a thread remotely; production supplies a cave
// mapping and authorizes the game-thread self-start instead. Valid allocation
// arguments clear both output values before returning -1; no allocation occurs.
int gtav_proc_alloc_exec(int pid, size_t n, uintptr_t* addr_out, int* allocation_may_exist_out);
int gtav_proc_start_thread(int pid, uintptr_t entry, uintptr_t arg, int* tid_out);

// 1 when the console has locked the game's code page at `addr`: it can be run, but neither read nor
// written. 0 when not, when the page is not in memory yet, or when the page tables cannot tell.
int gtav_proc_code_is_locked(int pid, uintptr_t addr);

// What to tell the player when the console's firmware is why the backend refused to start, or why
// the last read failed or returned only zeros (locked code does either); NULL otherwise.
const char* gtav_proc_firmware_refusal(void);

// Human-readable description of the most recent failure ("none" before any).
const char* gtav_proc_last_error(void);

#ifdef __cplusplus
}
#endif
