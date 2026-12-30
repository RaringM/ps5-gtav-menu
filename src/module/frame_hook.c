#include "gtavmenu/frame_hook.h"

#include "gtavmenu/detour.h"
#include "gtavmenu/native_job_queue.h"
#include "gtavmenu/render_phase_intercept.h"
#include "gtavmenu/tls_layout.h"

#include <string.h>

#ifndef GTAV_FRAME_HOOK_DEFAULT_MAX_JOBS
#define GTAV_FRAME_HOOK_DEFAULT_MAX_JOBS 4u
#endif

// External-install mode (the .text patch is delivered by an external kernel-write
// agent, e.g. ps5debug, instead of in-process). Off by default.
#ifndef GTAV_FRAME_HOOK_EXTERNAL_INSTALL
#define GTAV_FRAME_HOOK_EXTERNAL_INSTALL 0
#endif

#ifndef GTAV_FRAME_HOOK_CAPTURE_CONTEXT
#define GTAV_FRAME_HOOK_CAPTURE_CONTEXT 0
#endif

#ifndef GTAV_FRAME_HOOK_REQUIRE_CONTEXT_FOR_JOBS
#define GTAV_FRAME_HOOK_REQUIRE_CONTEXT_FOR_JOBS 0
#endif

#ifndef GTAV_FRAME_HOOK_PATCH_LEN
#define GTAV_FRAME_HOOK_PATCH_LEN 14u
#endif

#ifndef GTAV_FRAME_HOOK_STOLEN_LEN
#define GTAV_FRAME_HOOK_STOLEN_LEN 15u
#endif

// The exact prologue bytes the gateway replicates before resuming the original
// handler at GTAV_FRAME_HOOK_CONTINUATION. Default is GET_VEHICLE_PED_IS_IN's
// 15-byte prologue; override (with STOLEN_LEN/PATCH_LEN/CONTINUATION/TARGET) to
// retarget the hook to a different clean-prologue native (e.g. the per-frame
// camera handler at 0x179d210, which fires while idle from a stable context).
#ifndef GTAV_FRAME_HOOK_STOLEN_BYTES
#define GTAV_FRAME_HOOK_STOLEN_BYTES \
  0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x53, 0x48, 0x8b, 0x47, 0x10
#endif

// Bytes the gateway actually emits to reproduce the stolen prologue. Defaults to
// STOLEN_BYTES (verbatim copy), but for a target whose prologue contains a
// RIP-relative instruction the gateway must emit a RELOCATED equivalent (a copy
// at a new address would compute the wrong absolute target). In that case
// GATEWAY_BYTES differs from STOLEN_BYTES (which stays the literal on-target bytes
// used for validation/restore), and CONTINUATION = target + original prologue len.
#ifndef GTAV_FRAME_HOOK_GATEWAY_BYTES
#define GTAV_FRAME_HOOK_GATEWAY_BYTES GTAV_FRAME_HOOK_STOLEN_BYTES
#endif

static GtavNativeJobQueue g_queue;
static GtavDetour g_detour;
// Exported chain pointer so the loader can pre-load it in broker-first/worker-last mode
// before the external .text patch lands. The thunk uses this to resume the gateway even
// before the worker thread has reached gtav_frame_hook_install_external().
void* g_gateway __attribute__((used, retain, visibility("default")));
static GtavFrameHookJobFn g_job_fn;
// Optional per-frame effect tick (continuous game-thread effects like explosive ammo).
// Managed solely by gtav_frame_hook_set_tick_fn(), independent of install mode, so its
// registration order relative to install does not matter.
static GtavFrameHookTickFn g_tick_fn;
static void* g_job_context;
static uint32_t g_max_jobs;
static volatile int g_active;
static volatile uint32_t g_call_count;
static volatile uint32_t g_jobs_run;
volatile uint32_t gtav_frame_hook_inflight_count
    __attribute__((used, retain, visibility("default")));
// Re-entrancy/concurrency guard for the drain: set while a drain is in progress so a
// re-entrant or cross-thread hook fire cannot drain the queue underneath an in-flight
// job (see gtav_frame_hook_run_pending_jobs).
static volatile uint32_t g_draining;
static volatile uint64_t g_probe_calls;
static volatile uint64_t g_probe_calls_with_context;
static volatile uintptr_t g_probe_last_fsbase;
static volatile uintptr_t g_probe_last_real_fsbase;
static volatile uintptr_t g_probe_last_script_context;

#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
extern uintptr_t gtav_frame_hook_gateway_continuation_value;
void gtav_frame_hook_gateway(void);
#endif

// Is this value plausibly a PS5 user-space HEAP/TLS pointer we may dereference?
//
// Deliberately narrow, because every caller is about to deref it ON THE GAME THREAD at
// the hook's full fire rate: the game's own TLS blocks, script contexts and thread
// objects all sit high (0x6fd060000 App4 TLS, 0x2.../0x3... heap), while the eboot image
// itself maps low at 0x400000. Rejecting the low range costs nothing here -- the probe
// never dereferences a module pointer.
//
// The alignment test is the cheap half of the guard: every pointer in this chain is an
// aligned 8-byte slot, so an odd value is garbage from a thread whose TLS is not laid out
// the way this build expects, and must not be followed.
//
// Gated to match its only callers (the probe body), so a build without context capture
// does not carry an unused static.
#if GTAV_FRAME_HOOK_CAPTURE_CONTEXT && (defined(__x86_64__) || defined(__amd64__))
static int tls_ptr_is_deref_safe(uintptr_t p) {
  if (p < 0x100000000ull || p >= 0x8000000000000ull) return 0;
  return (p & 0x7u) == 0;
}
#endif

// Adapter so the queue's generic drain callback forwards to the installed job fn.
static void run_one_job(uint32_t action, uint32_t param, void* context) {
  (void)context;
  if (g_job_fn) {
    g_job_fn(action, param, g_job_context);
  }
}

static void prepare_queue_state(GtavFrameHookJobFn job_fn, void* job_context,
                                uint32_t max_jobs_per_frame, void* gateway) {
  gtav_job_queue_init(&g_queue);
  g_job_fn = job_fn;
  g_job_context = job_context;
  g_max_jobs = max_jobs_per_frame ? max_jobs_per_frame : GTAV_FRAME_HOOK_DEFAULT_MAX_JOBS;
  g_call_count = 0;
  g_jobs_run = 0;
  __atomic_store_n(&gtav_frame_hook_inflight_count, 0u, __ATOMIC_RELEASE);
  g_draining = 0;
  g_probe_calls = 0;
  g_probe_calls_with_context = 0;
  g_probe_last_fsbase = 0;
  g_probe_last_real_fsbase = 0;
  g_probe_last_script_context = 0;
  g_gateway = gateway;
}

static int capture_probe_context(void) {
  uintptr_t fsbase = 0;
  uintptr_t script_context = 0;

  g_probe_calls++;

#if GTAV_FRAME_HOOK_CAPTURE_CONTEXT && (defined(__x86_64__) || defined(__amd64__))
  // Legacy base first, so proven builds (01.005.000) behave exactly as before.
  __asm__ volatile("movq %%fs:0, %0" : "=r"(fsbase));

  // The hook CHAINS a native every caller reaches, so this runs on whatever thread called
  // it -- not necessarily a script thread with the TLS layout this build pins. Validate
  // before following each link: the probe is diagnostics only, and a probe that can fault
  // is strictly worse than one that reports nothing (a fault here kills GTA outright,
  // which is unrecoverable, whereas a missed sample costs one line of telemetry).
  if (tls_ptr_is_deref_safe(fsbase) && fsbase >= GTAV_TLS_GAME_CTX_OFFSET) {
    script_context = *(uintptr_t*)(fsbase - GTAV_TLS_GAME_CTX_OFFSET);
  }
  // A slot that is non-zero but not a plausible pointer means this thread's TLS does not
  // match the pinned layout; keep the raw value for telemetry but do NOT walk it.
  if (!tls_ptr_is_deref_safe(script_context)) {
    script_context = 0;
  }
  g_probe_last_fsbase = fsbase;
  g_probe_last_real_fsbase = 0;
#else
  (void)fsbase;
#endif

  g_probe_last_script_context = script_context;
  if (script_context) {
    g_probe_calls_with_context++;
  }
  return script_context != 0;
}

// Start the worker thread from inside the game, on the first hook fire, instead of having the
// loader inject a thread by ptrace. PT_ATTACH permanently breaks GTA's streaming I/O on
// ppsa04264-01.010.002, and gtav_elf_start_thread was the last
// ptrace site in an inject; with the ptrace-free lane supplying the worker's memory from the cave
// bootstrap, this removes the other one. The worker keeps its own thread afterwards, so rendering
// and scePad input are unchanged -- only who calls pthread_create moves.
//
// Off by default for builds that do not inject; every injecting build turns it on, because the
// loader never starts the worker thread itself.
#ifndef GTAV_FRAME_HOOK_SELF_START_WORKER
#define GTAV_FRAME_HOOK_SELF_START_WORKER 0
#endif

#if GTAV_FRAME_HOOK_SELF_START_WORKER
int gtav_menu_start_thread(void);

static volatile uint32_t g_self_start_claimed;

// The loader opens this gate only after the complete broker transaction succeeds and it has
// retained lifecycle ownership. A detour may fire during jump verification or rollback; those
// calls must remain passthroughs without creating a worker. Keep this separate from broker.state:
// even a failed INSTALLED publication may have changed the remote bytes before returning failure.
volatile uint32_t gtav_frame_hook_self_start_authorized
    __attribute__((used, retain, visibility("default"))) = 0u;

// Exported so the loader can read the outcome over kernel R/W after the hook goes live: this is the
// only evidence that pthread_create from inside a chained native worked, and calling it mid-frame
// on the game thread is the one genuinely untested step of the ptrace-free lane. 0xFFFFFFFF = never
// attempted, 0 = the thread was created, anything else = the failure code.
volatile uint32_t gtav_frame_hook_self_start_rc
    __attribute__((used, retain, visibility("default"))) = 0xFFFFFFFFu;

// Exactly one fire may call it: the hook fires ~270x per frame, on a thread that can also re-enter
// itself, so the claim is taken with an atomic exchange BEFORE the call rather than after it. A
// failed start is not retried -- pthread_create failing here means the process is in no state for a
// second attempt, and retrying every fire would be ~8000 attempts a second.
static void self_start_worker_once(void) {
  if (__atomic_load_n(&gtav_frame_hook_self_start_authorized, __ATOMIC_ACQUIRE) != 1u) {
    return;
  }
  if (__atomic_load_n(&g_self_start_claimed, __ATOMIC_ACQUIRE)) {
    return;
  }
  if (__atomic_exchange_n(&g_self_start_claimed, 1u, __ATOMIC_ACQ_REL)) {
    return;
  }
  gtav_frame_hook_self_start_rc = (uint32_t)gtav_menu_start_thread();
}
#endif

uint32_t gtav_frame_hook_run_pending_jobs(void) {
#if GTAV_FRAME_HOOK_SELF_START_WORKER
  // Ahead of the g_active gate: g_active is set by the worker's own
  // gtav_frame_hook_install_external(), so a self-start behind that gate could never fire.
  self_start_worker_once();
#endif
  if (!g_active) {
    return 0;
  }
  g_call_count++;
  const int has_context = capture_probe_context();
#if GTAV_FRAME_HOOK_REQUIRE_CONTEXT_FOR_JOBS
  if (!has_context) {
    return 0;
  }
#else
  (void)has_context;
#endif
  // Re-entrancy/concurrency guard, taken up front so the per-frame effect tick AND the
  // job drain are mutually exclusive with any re-entrant/cross-thread fire. A native run
  // from either (ADD_OWNED_EXPLOSION from the tick, CREATE_VEHICLE / GIVE_WEAPON_TO_PED
  // from a job) can re-enter the hooked native on this thread, or it can fire on another
  // thread; a nested run must not run the tick a second time nor drain the queue
  // underneath an in-flight job (head only advances after the job fn returns). Exactly
  // one tick-or-drain runs at a time; a contended fire returns immediately and recovers
  // on the next frame.
  if (__atomic_exchange_n(&g_draining, 1u, __ATOMIC_ACQUIRE)) {
    return 0;
  }
#if GTAV_RENDER_PHASE_INTERCEPT
  gtav_render_phase_service();
#endif
  // Per-frame effect tick: runs on EVERY fire (even with an empty queue) in valid script
  // context. Kept minimal/deterministic -- one indirect call when registered.
  if (g_tick_fn) {
    g_tick_fn();
  }
  uint32_t drained = 0;
  if (g_queue.head != g_queue.tail) {  // cheap idle-skip of the drain loop only
    drained = gtav_job_queue_drain(&g_queue, g_max_jobs, run_one_job, NULL);
    g_jobs_run += drained;
  }
  __atomic_store_n(&g_draining, 0u, __ATOMIC_RELEASE);
  return drained;
}

// Trampoline destination. Runs on the script/main thread because it replaces a
// native handler the game's scripts call. Signature matches a rage native
// handler: a single pointer argument (the scrNativeCallContext, in rdi). We must
// preserve that pointer and chain to the original handler via the gateway so the
// native still returns its real value.
void frame_hook_thunk(void* call_context) {
  __atomic_add_fetch(&gtav_frame_hook_inflight_count, 1u, __ATOMIC_ACQ_REL);
  // Keep the common per-fire path small: only queued jobs pay for the drain loop.
  gtav_frame_hook_run_pending_jobs();
  // Chain to the original handler (gateway = stolen prologue + jump back). If the
  // gateway is somehow unset, returning without chaining is safer than calling
  // through a null pointer; publish() guarantees it is set before the patch goes
  // live, so this guard should never trigger.
  void* gateway = g_gateway;
  if (gateway) {
    ((void (*)(void*))gateway)(call_context);
  }
  __atomic_sub_fetch(&gtav_frame_hook_inflight_count, 1u, __ATOMIC_ACQ_REL);
}

#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL && GTAV_FRAME_HOOK_SELF_START_WORKER
// The hook for a copy whose code the console has locked: no jump can be written there, so the
// loader points the vtable entry of scrThread::Run here instead (src/payload_loader/locked.inc).
//
// The loader fills this in before the entry changes. Same layout as its LoaderScriptRunHook.
typedef struct GtavScriptRunHook {
  uint64_t original;  // the game's scrThread::Run
  uint32_t thread_state_offset;
  uint32_t thread_handler_offset;
  uint32_t code_locked;
  uint32_t reserved;
} GtavScriptRunHook;
volatile GtavScriptRunHook gtav_script_run_hook
    __attribute__((used, retain, visibility("default")));

typedef uint64_t (*ScriptRunFn)(void* thread, uint64_t operations);

#ifndef GTAV_FRAME_HOOK_TLS_BASE
static uintptr_t frame_hook_tls_base(void) {
  uintptr_t base = 0;
#if defined(__x86_64__) || defined(__amd64__)
  __asm__ volatile("movq %%fs:0, %0" : "=r"(base));
#endif
  return base;
}
#define GTAV_FRAME_HOOK_TLS_BASE() frame_hook_tls_base()
#endif

// Run is called for every script, every frame, on the game's script thread. Natives need the
// running script in the thread's TLS, which Run itself sets; so do the same around the menu's work,
// and only for a script that Run would run (2 and 3 are its finished states) and that has a
// handler.
static uint64_t script_run_thunk(void* thread, uint64_t operations) {
  const uint8_t* const bytes = thread;
  uint32_t state;
  uintptr_t handler;
  __atomic_add_fetch(&gtav_frame_hook_inflight_count, 1u, __ATOMIC_ACQ_REL);
  memcpy(&state, bytes + gtav_script_run_hook.thread_state_offset, sizeof(state));
  memcpy(&handler, bytes + gtav_script_run_hook.thread_handler_offset, sizeof(handler));
  const uintptr_t tls = GTAV_FRAME_HOOK_TLS_BASE();
  if ((state & ~1u) != 2u && handler && tls) {
    volatile uintptr_t* const active = (volatile uintptr_t*)(tls - GTAV_TLS_GAME_CTX_OFFSET);
    volatile uint8_t* const valid = (volatile uint8_t*)(active + 1);
    const uintptr_t before = *active;
    const uint8_t valid_before = *valid;
    *active = (uintptr_t)thread;
    *valid = 1u;
    gtav_frame_hook_run_pending_jobs();
    *active = before;
    *valid = valid_before;
  }
  const uint64_t result =
      ((ScriptRunFn)(uintptr_t)gtav_script_run_hook.original)(thread, operations);
  __atomic_sub_fetch(&gtav_frame_hook_inflight_count, 1u, __ATOMIC_ACQ_REL);
  return result;
}

// Relocated when the loader maps the worker; the loader reads the address from here.
uintptr_t gtav_script_run_thunk_value __attribute__((used, retain, visibility("default"))) =
    (uintptr_t)&script_run_thunk;

int gtav_frame_hook_code_locked(void) {
  return gtav_script_run_hook.code_locked != 0;
}
#endif

// Called by the detour layer with the gateway pointer BEFORE the patch is
// committed, so the thunk never observes a null gateway once it can fire.
static void publish_gateway(void* original, void* context) {
  (void)context;
  g_gateway = original;
  __atomic_thread_fence(__ATOMIC_RELEASE);
}

int gtav_frame_hook_install(uintptr_t target_handler, GtavFrameHookJobFn job_fn, void* job_context,
                            uint32_t max_jobs_per_frame) {
  if (g_active) return GTAV_FRAME_HOOK_INSTALL_ERR_ALREADY_ACTIVE;
  if (!target_handler) return GTAV_FRAME_HOOK_INSTALL_ERR_NULL_TARGET;

  uint8_t prologue[GTAV_MENU_DETOUR_MAX_LEN];
  memcpy(prologue, (const void*)target_handler, sizeof(prologue));

  const int patch_len = gtav_detour_safe_patch_len(prologue, sizeof(prologue));
  if (patch_len < (int)GTAV_MENU_DETOUR_JUMP_LEN) {
    return GTAV_FRAME_HOOK_INSTALL_ERR_UNSAFE_PROLOGUE;
  }

  gtav_job_queue_init(&g_queue);
  g_job_fn = job_fn;
  g_job_context = job_context;
  g_max_jobs = max_jobs_per_frame ? max_jobs_per_frame : GTAV_FRAME_HOOK_DEFAULT_MAX_JOBS;
  g_call_count = 0;
  g_jobs_run = 0;
  g_gateway = NULL;

  void* original = NULL;
  const int rc = gtav_detour_install_trampoline_prevalidated_publish(
      &g_detour, target_handler, (void*)frame_hook_thunk, (size_t)patch_len, prologue,
      (size_t)patch_len, publish_gateway, NULL, &original);
  if (rc != 0) {
    return GTAV_FRAME_HOOK_INSTALL_ERR_DETOUR_FAILED;
  }
  g_gateway = original;
  __atomic_thread_fence(__ATOMIC_RELEASE);
  g_active = 1;
  return GTAV_FRAME_HOOK_INSTALL_OK;
}

int gtav_frame_hook_restore(void) {
  if (!g_active) return 0;
  g_active = 0;
  __atomic_thread_fence(__ATOMIC_RELEASE);
  const int rc = g_detour.installed ? gtav_detour_restore(&g_detour) : 0;
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
  // External-install lane (the live menu): the .text jump on the target native was
  // written out-of-process by the loader via kernel R/W, and g_detour was never
  // installed in-process -- so the restore above is a no-op and the jump stays live
  // for the rest of the session (the worker has no privilege to un-patch .text, and
  // the loader has long since exited). The still-live jump keeps routing the target
  // native through frame_hook_thunk, which is a transparent passthrough once g_active
  // is 0 (the drain early-returns) PROVIDED it can still chain to the gateway. Nulling
  // g_gateway here would turn that passthrough into a dead end: the thunk would stop
  // chaining to the original handler, so e.g. PLAYER_PED_ID would return garbage and
  // never set ctx->returnValue -- bricking the player ped and hanging the game on a
  // loading screen after Stop Runtime. Keep the compile-time gateway stub (which lives
  // in this ELF's .text and stays mapped after the worker thread exits) so the target
  // native keeps returning correctly.
#else
  g_gateway = NULL;
#endif
  return rc;
}

uintptr_t gtav_frame_hook_thunk_address(void) __attribute__((used, retain, visibility("default")));
uintptr_t gtav_frame_hook_thunk_address(void) {
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
  return (uintptr_t)&frame_hook_thunk;
#else
  return 0;
#endif
}

uintptr_t gtav_frame_hook_gateway_address(void)
    __attribute__((used, retain, visibility("default")));
uintptr_t gtav_frame_hook_gateway_address(void) {
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
  return (uintptr_t)gtav_frame_hook_gateway;
#else
  return 0;
#endif
}

uintptr_t gtav_frame_hook_gateway_continuation(void)
    __attribute__((used, retain, visibility("default")));
uintptr_t gtav_frame_hook_gateway_continuation(void) {
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
  return gtav_frame_hook_gateway_continuation_value;
#else
  return 0;
#endif
}

uintptr_t gtav_frame_hook_gateway_continuation_slot(void)
    __attribute__((used, retain, visibility("default")));
uintptr_t gtav_frame_hook_gateway_continuation_slot(void) {
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
  return (uintptr_t)&gtav_frame_hook_gateway_continuation_value;
#else
  return 0;
#endif
}

uint32_t gtav_frame_hook_patch_len(void) {
  return GTAV_FRAME_HOOK_PATCH_LEN;
}

uint32_t gtav_frame_hook_stolen_len(void) {
  return GTAV_FRAME_HOOK_STOLEN_LEN;
}

const uint8_t* gtav_frame_hook_expected_bytes(uint32_t* len_out) {
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
  // Native ABI v2 PRXs can map read-only segments as no-read xotext. Keep this
  // table in writable data so the module can pass it to the detour installer.
  static uint8_t expected[GTAV_FRAME_HOOK_STOLEN_LEN] = {
      GTAV_FRAME_HOOK_STOLEN_BYTES,
  };
  if (len_out) {
    *len_out = (uint32_t)sizeof(expected);
  }
  return expected;
#else
  if (len_out) {
    *len_out = 0;
  }
  return NULL;
#endif
}

#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
// Compile-time trampoline gateway, living in the payload's own .text (already
// executable, so we never need runtime executable memory). It replicates the
// known 15-byte stolen prologue of the hook target (GET_VEHICLE_PED_IS_IN) then
// jumps through a writable continuation pointer (= target + stolen length) to
// run the rest of the original handler. The byte sequence is target-specific; if
// the target changes, these bytes and the continuation must change with it.
// Variadic so a comma-separated byte list (GTAV_FRAME_HOOK_STOLEN_BYTES) stringifies
// to a single "0x..,0x.." argument for the asm .byte directive.
#define GTAV_FH_STR_(...) #__VA_ARGS__
#define GTAV_FH_STR(...) GTAV_FH_STR_(__VA_ARGS__)
uintptr_t gtav_frame_hook_gateway_continuation_value
    __attribute__((used, retain, visibility("default"))) = (uintptr_t)GTAV_FRAME_HOOK_CONTINUATION;
// ELF-resolvable thunk address: the worker-free broker split (broker-first, worker-last) needs the
// loader to land the frame-hook prologue jump from its own ELF image, so the jump destination must
// be derivable without asking the worker to publish it. Mirror the continuation `_value` pattern
// (frame_hook.c:503) AND its lane fork (frame_hook.c:427-439): the initializer must return the SAME
// thunk the worker publishes as st.thunk_addr, or the loader-derived jump destination will diverge
// from the byte the broker validated. Fork arm-for-arm with getter.
// Byte-mirror of the AUTHORITATIVE getter gtav_frame_hook_thunk_address() lane fork
// (frame_hook.c:427-439), so loader-derived thunk_addr is byte-equal by construction, in every
// lane, never "resolved against a different lane's symbol". This is the ELF-locator mirror the
// getter already provides for continuation; the thunk fork must fork arm-for-arm with it so the
// loader ELF-resolution and the worker-published st.thunk_addr are the SAME lane's bytes.
#if defined(__APPLE__)
#define GTAV_FRAME_HOOK_THUNK_DATA __attribute__((used, retain, visibility("default")))
#else
#define GTAV_FRAME_HOOK_THUNK_DATA \
  __attribute__((used, retain, visibility("default"), section(".data.rel.ro")))
#endif
uintptr_t gtav_frame_hook_thunk_value GTAV_FRAME_HOOK_THUNK_DATA =
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
    (uintptr_t)&frame_hook_thunk;
#else
    0;
#endif
__attribute__((used, retain, visibility("default"), naked)) void gtav_frame_hook_gateway(void) {
  __asm__ volatile(
      ".p2align 4\n"
      ".byte " GTAV_FH_STR(GTAV_FRAME_HOOK_GATEWAY_BYTES) "\n"
      "jmp *gtav_frame_hook_gateway_continuation_value(%rip)\n");
}
#endif

#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
__attribute__((used, retain, visibility("default"))) int gtav_frame_hook_install_external(
    GtavFrameHookJobFn job_fn, void* job_context, uint32_t max_jobs_per_frame) {
  if (g_active) return -1;
  // The gateway is the compile-time stub; no runtime detour / .text write here.
  prepare_queue_state(job_fn, job_context, max_jobs_per_frame, (void*)gtav_frame_hook_gateway);
  __atomic_thread_fence(__ATOMIC_RELEASE);
  g_active = 1;
  return 0;
}
#else
int gtav_frame_hook_install_external(GtavFrameHookJobFn job_fn, void* job_context,
                                     uint32_t max_jobs_per_frame) {
  (void)job_fn;
  (void)job_context;
  (void)max_jobs_per_frame;
  return -1;
}
#endif

int gtav_frame_hook_prepare_jobs(GtavFrameHookJobFn job_fn, void* job_context,
                                 uint32_t max_jobs_per_frame) {
  if (g_active) return -1;
  prepare_queue_state(job_fn, job_context, max_jobs_per_frame, NULL);
  __atomic_thread_fence(__ATOMIC_RELEASE);
  g_active = 1;
  return 0;
}

int gtav_frame_hook_is_active(void) {
  return g_active;
}

void gtav_frame_hook_set_tick_fn(GtavFrameHookTickFn tick_fn) {
  g_tick_fn = tick_fn;
  __atomic_thread_fence(__ATOMIC_RELEASE);
}

int gtav_frame_hook_enqueue(uint32_t action, uint32_t param) {
  if (!g_active) return 0;
  return gtav_job_queue_push(&g_queue, action, param);
}

void gtav_frame_hook_clear_jobs(void) {
  gtav_frame_hook_set_tick_fn(NULL);
  gtav_job_queue_init(&g_queue);
  __atomic_thread_fence(__ATOMIC_RELEASE);
}

uint32_t gtav_frame_hook_call_count(void) {
  return g_call_count;
}

uint32_t gtav_frame_hook_jobs_run(void) {
  return g_jobs_run;
}

uint32_t gtav_frame_hook_jobs_dropped(void) {
  return g_queue.dropped;
}

void gtav_frame_hook_probe_snapshot(GtavFrameHookProbeSnapshot* out) {
  if (!out) return;
  out->calls = g_probe_calls;
  out->calls_with_context = g_probe_calls_with_context;
  out->last_fsbase = g_probe_last_fsbase;
  out->last_real_fsbase = g_probe_last_real_fsbase;
  out->last_script_context = g_probe_last_script_context;
  out->tls_ctx_off = 0;
}
