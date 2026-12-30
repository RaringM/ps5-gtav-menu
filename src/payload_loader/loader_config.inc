// Included by main.c; keeps the loader in one translation unit.

#ifndef GTAV_LOADER_UNIVERSAL
#define GTAV_LOADER_UNIVERSAL 0
#endif

#include "gtavmenu/abi.h"
#include "gtavmenu/build_pin.h"
#include "gtavmenu/cave_bootstrap.h"
#include "gtavmenu/command_mailbox.h"
#include "gtavmenu/daemon_control.h"
#include "gtavmenu/daemon_lifecycle.h"
#include "gtavmenu/elf_inject.h"
#include "gtavmenu/inject_lock.h"
#include "gtavmenu/locked_game.h"
#include "gtavmenu/sp_wait_lifecycle.h"
// Build pins are consumed only by injection-time version verification.
#if GTAV_MENU_PAYLOAD_INJECT && GTAV_LOADER_VERIFY_VERSION && !GTAV_LOADER_UNIVERSAL
#if GTAV_LOADER_TARGET_PIN_OVERRIDE
#if !defined(GTAV_LOADER_TARGET_PIN_ID) || !defined(GTAV_LOADER_TARGET_SP_READY_ADDR) ||      \
    !defined(GTAV_LOADER_TARGET_SP_READY_OFFSET) || !defined(GTAV_LOADER_VERSION_ADDR) ||     \
    !defined(GTAV_LOADER_VERSION_BYTES) || !defined(GTAV_LOADER_BROKER_TARGET) ||             \
    !defined(GTAV_LOADER_BROKER_CONTINUATION) || !defined(GTAV_LOADER_BROKER_PATCH_LEN) ||    \
    !defined(GTAV_LOADER_BROKER_STOLEN_LEN) || !defined(GTAV_LOADER_BROKER_EXPECTED_BYTES) || \
    !defined(GTAV_LOADER_TEXT_LIVE_START) || !defined(GTAV_LOADER_TEXT_LIVE_END)
#error "target pin override is incomplete"
#endif
#define GTAV_BUILD_PIN_COUNT 1u
static const GtavBuildPin gtav_build_pins[] = {{
    GTAV_LOADER_TARGET_PIN_ID,
    (uintptr_t)GTAV_LOADER_VERSION_ADDR,
    {GTAV_LOADER_VERSION_BYTES},
    (uintptr_t)GTAV_LOADER_BROKER_TARGET,
    (uintptr_t)GTAV_LOADER_BROKER_CONTINUATION,
    GTAV_LOADER_BROKER_PATCH_LEN,
    GTAV_LOADER_BROKER_STOLEN_LEN,
    {GTAV_LOADER_BROKER_EXPECTED_BYTES},
    (uintptr_t)GTAV_LOADER_TEXT_LIVE_START,
    (uintptr_t)GTAV_LOADER_TEXT_LIVE_END,
    (uintptr_t)GTAV_LOADER_TARGET_SP_READY_ADDR,
    (uintptr_t)GTAV_LOADER_TARGET_SP_READY_OFFSET,
}};
#else
#include "gtavmenu/loader_pins_generated.h"
#endif
#endif  // GTAV_MENU_PAYLOAD_INJECT && GTAV_LOADER_VERIFY_VERSION
#include "gtavmenu/log.h"
#include "gtavmenu/notify.h"
#include "gtavmenu/patch_broker.h"
#include "gtavmenu/proc_backend.h"
#include "gtavmenu/profile_storage.h"
#include "gtavmenu/render_phase_discovery.h"
#include "gtavmenu/runtime_config.h"
#include "gtavmenu/supervisor_lifecycle.h"
#if GTAV_LOADER_UNIVERSAL
#include "gtavmenu/loader_target_profile.h"
#include "gtavmenu/sha256.h"
#include "loader_profiles.h"
#include "universal_identity.h"
#endif
#if GTAV_PAYLOAD_BOOT_POOLS
#include "gtavmenu/boot_pool.h"
#if GTAV_LOADER_UNIVERSAL
// Each universal registry row carries its own reviewed profile (loader_profiles.h); a row without
// one keeps stock pools.
#ifdef GTAV_BOOT_POOL_PROFILE_HEADER
#error "the universal loader takes boot-pool profiles from its registry, not a per-target header"
#endif
#else
// The target's generated profile (make passes build.bootPools.header). A loader without one keeps
// stock pools and says so.
#ifdef GTAV_BOOT_POOL_PROFILE_HEADER
#include GTAV_BOOT_POOL_PROFILE_HEADER
static const GtavBootPoolProfile gtav_boot_pool_profiles[] = {GTAV_BOOT_POOL_PROFILE};
#define GTAV_BOOT_POOL_PROFILE_COUNT 1u
#else
static const GtavBootPoolProfile gtav_boot_pool_profiles[1];
#define GTAV_BOOT_POOL_PROFILE_COUNT 0u
#endif
#endif
#endif

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef GTAV_PAYLOAD_TARGET_TITLE_ID
#define GTAV_PAYLOAD_TARGET_TITLE_ID "PPSA04264"
#endif

#ifndef GTAV_MENU_BUILD_VERSION
#define GTAV_MENU_BUILD_VERSION "dev"
#endif

// Production 01.010 renderer bootstrap. The loader performs read-only exact task discovery, then
// preconfigures the mapped worker's in-process CAS installer before committing the existing frame
// hook. Default off for inert/legacy builds; menu-live/watch/OnionHEN enable it with the matching
// phase-render worker gates.
#ifndef GTAV_LOADER_INSTALL_RENDER_PHASE
#define GTAV_LOADER_INSTALL_RENDER_PHASE 0
#endif

// Phase 1 wait-for-game (build-gated): instead of giving up on the first miss,
// poll until GTA becomes the foreground big app, then inject. This lets the loader
// be deployed BEFORE GTA launches -- it parks on the console and injects itself
// once the separately configured load-readiness gate passes. 0 = off (classic one-shot loader:
// find once, bail if absent).
#ifndef GTAV_PAYLOAD_WAIT_FOR_GAME
#define GTAV_PAYLOAD_WAIT_FOR_GAME 0
#endif

// Seconds to wait before giving up (0 = wait indefinitely). Discovery is the cheap
// foreground big-app query (sceSystemService, no ptrace), so a long wait costs
// almost nothing; the cap only exists so a loader deployed when GTA never launches
// eventually exits instead of lingering forever with kernel R/W bound.
#ifndef GTAV_PAYLOAD_WAIT_TIMEOUT_SEC
#define GTAV_PAYLOAD_WAIT_TIMEOUT_SEC 0
#endif

// Poll cadence for the wait loop, in microseconds.
#ifndef GTAV_PAYLOAD_WAIT_POLL_USEC
#define GTAV_PAYLOAD_WAIT_POLL_USEC 1000000
#endif

// Once a resident loader owns sandbox mounts, match BOx's proven half-second game-liveness
// cadence so an exited title's nullfs mount is released promptly. This is used only while idling
// on an already-served instance; boot/readiness polling keeps its existing cadence.
#ifndef GTAV_PAYLOAD_PERSISTENT_IDLE_POLL_USEC
#define GTAV_PAYLOAD_PERSISTENT_IDLE_POLL_USEC 500000
#endif

// Boot-time pool growth (gtavmenu/boot_pool.h): once per fresh instance, after the build is bound
// and before SP-ready, the LoadGameConfig call is detoured through the boot-pool stub. That call
// comes about 400 ms after GTA becomes the foreground app, so while this is on the waits for a
// game poll the running big-app id every GTAV_BOOT_POOL_WATCH_USEC (one system-service call) and
// run the full title + pid discovery when it changes. FORCE applies a profile whose manifest has
// not enabled it yet (hardware gating).
#ifndef GTAV_PAYLOAD_BOOT_POOLS
#define GTAV_PAYLOAD_BOOT_POOLS 0
#endif
#ifndef GTAV_PAYLOAD_BOOT_POOLS_FORCE
#define GTAV_PAYLOAD_BOOT_POOLS_FORCE 0
#endif
#if GTAV_LOADER_UNIVERSAL && GTAV_PAYLOAD_BOOT_POOLS_FORCE
#error "the universal loader applies only boot-pool profiles its manifests have enabled"
#endif
#ifndef GTAV_BOOT_POOL_WATCH_USEC
#define GTAV_BOOT_POOL_WATCH_USEC 10000UL
#endif
// After an app change, keep retrying discovery this often for a second: the title and pid can
// lag the app id by a few milliseconds.
#ifndef GTAV_BOOT_POOL_SETTLE_POLL_USEC
#define GTAV_BOOT_POOL_SETTLE_POLL_USEC 50000UL
#endif

// Persistent (dormant daemon) injection: instead of injecting once and exiting,
// stay resident and re-inject every time GTA relaunches, so one deploy covers every
// future GTA instance the operator launches. Re-arming keys on the game INSTANCE (pid + app-id
// token, gtav_daemon_same_instance): after a successful inject the loader idles until
// a DIFFERENT instance appears -- a new pid, OR a recycled pid now running a fresh game
// (a pid-only check would miss the latter and never re-inject) -- then injects into it.
// Implies wait-for-game (a daemon that gives up the moment GTA isn't foreground would
// be pointless). The daemon holds a single-instance lock and honours a stop sentinel
// (daemon_lifecycle.h) so `menu-ctl daemon-stop` can retire it. 0 = off (one-shot:
// inject the first time GTA is found, then exit -- the default).
#ifndef GTAV_PAYLOAD_PERSISTENT
#define GTAV_PAYLOAD_PERSISTENT 0
#endif

// Managed delivery adapters run this loader as a separately launched helper and require a live
// supervisor lease; losing it feeds the same cooperative retirement path as daemon.stop or SIGTERM.
#ifndef GTAV_MANAGED_RUNTIME
#define GTAV_MANAGED_RUNTIME 0
#endif
#if GTAV_MANAGED_RUNTIME && (!GTAV_MENU_PAYLOAD_INJECT || !GTAV_PAYLOAD_PERSISTENT)
#error "GTAV_MANAGED_RUNTIME requires the persistent injection runtime"
#endif

// Backoff before retrying an inject that failed (e.g. injected too early), in usec.
#ifndef GTAV_PAYLOAD_RETRY_BACKOFF_USEC
#define GTAV_PAYLOAD_RETRY_BACKOFF_USEC 5000000
#endif

// Player-world/load readiness gate (build-gated; legacy macro name SP_READY). The foreground
// big-app query cannot tell GTA's boot/update/story-select screens from a live world, and a full
// inject at the boot screen is destructive (hardware-confirmed: it crashes the game). When this
// gate is on, the loader polls a known game-memory anchor before injecting. The canonical non-null
// player-ped predicate means that a playable world exists. Game-mode selection is deliberately
// outside this read-only probe. Supply its target-specific values via the PAYLOAD_LOADER_SP_READY_*
// make vars (menu-ctl 'watch' threads them through). 0 = off (no gate).
#ifndef GTAV_PAYLOAD_SP_READY
#define GTAV_PAYLOAD_SP_READY 0
#endif
// Absolute address of the readiness anchor in the game process.
#ifndef GTAV_PAYLOAD_SP_READY_ADDR
#define GTAV_PAYLOAD_SP_READY_ADDR 0
#endif
// Bytes to read at the anchor (1/2/4/8).
#ifndef GTAV_PAYLOAD_SP_READY_SIZE
#define GTAV_PAYLOAD_SP_READY_SIZE 8
#endif
#if GTAV_PAYLOAD_SP_READY_SIZE != 1 && GTAV_PAYLOAD_SP_READY_SIZE != 2 && \
    GTAV_PAYLOAD_SP_READY_SIZE != 4 && GTAV_PAYLOAD_SP_READY_SIZE != 8
#error "GTAV_PAYLOAD_SP_READY_SIZE must be 1, 2, 4, or 8"
#endif
// Mask applied to the read value before comparing.
#ifndef GTAV_PAYLOAD_SP_READY_MASK
#define GTAV_PAYLOAD_SP_READY_MASK 0xFFFFFFFFFFFFFFFFULL
#endif
// Expected value: ready when (read & MASK) compares equal (MODE 0) / not-equal
// (MODE 1) to (VALUE & MASK). MODE 1 with VALUE 0 means "ready when the anchor is
// non-zero" (e.g. a pointer that is null until the player world is live).
#ifndef GTAV_PAYLOAD_SP_READY_VALUE
#define GTAV_PAYLOAD_SP_READY_VALUE 0
#endif
#ifndef GTAV_PAYLOAD_SP_READY_MODE
#define GTAV_PAYLOAD_SP_READY_MODE 0
#endif
// Give up after this many seconds of polling (0 = wait indefinitely).
#ifndef GTAV_PAYLOAD_SP_READY_TIMEOUT_SEC
#define GTAV_PAYLOAD_SP_READY_TIMEOUT_SEC 0
#endif
// Extra settle delay after the anchor first reports ready, before injecting (usec).
// Lets the scene finish coming up so the inject lands on a fully-settled process.
#ifndef GTAV_PAYLOAD_SP_READY_SETTLE_USEC
#define GTAV_PAYLOAD_SP_READY_SETTLE_USEC 0
#endif
// One-level pointer dereference. When 1, the compared value is read from
// *(uint64_t*)SP_READY_ADDR + SP_READY_DEREF_OFFSET instead of directly at the anchor
// -- so the gate can follow a pointer chain. The canonical use is the local player ped:
// PLAYER_PED_ID reads ped = *(*(0x51cf258) + 8), and ped != 0 means the player exists
// in the world (player control). A null base pointer reads as "not ready" (the manager singleton
// is not up yet).
#ifndef GTAV_PAYLOAD_SP_READY_DEREF
#define GTAV_PAYLOAD_SP_READY_DEREF 0
#endif
#ifndef GTAV_PAYLOAD_SP_READY_DEREF_OFFSET
#define GTAV_PAYLOAD_SP_READY_DEREF_OFFSET 0
#endif
// Debounce: number of CONSECUTIVE ready anchor reads required before injecting. A single-shot
// transient (a half-initialised / stale pointer flickering non-null during a load transition)
// must not fire an inject -- injecting mid-load crashes GTA, which is the exact failure this gate
// exists to prevent. At genuine player control the anchor is stably ready, so a few extra
// confirmations cost only a couple of seconds. 1 = legacy single-read behaviour.
#ifndef GTAV_PAYLOAD_SP_READY_CONFIRMATIONS
#define GTAV_PAYLOAD_SP_READY_CONFIRMATIONS 1
#endif

// Gentle SP-ready polling (build-gated, default off). Each poll PT_ATTACH-stops the WHOLE game
// for the read; the proven 1s cadence freezes GTA ~once/second for the entire boot+load window.
// When on, the sp-ready poll uses a slower base interval that backs off toward a cap while the
// game is not yet ready (far fewer freezes during a long load), then snaps back to the fast
// WAIT_POLL cadence the instant the player ped appears, so the confirmation debounce still resolves
// in a couple of seconds. This changes ONLY the not-ready polling cadence, never the readiness
// predicate. Opt in with `menu-ctl watch --gentle-poll` to A/B it on hardware. 0 = off (1s
// cadence).
#ifndef GTAV_PAYLOAD_SP_READY_GENTLE
#define GTAV_PAYLOAD_SP_READY_GENTLE 0
#endif
// Base sp-ready poll interval when gentle is on (usec). Falls back to the plain WAIT cadence off.
#ifndef GTAV_PAYLOAD_SP_READY_POLL_USEC
#define GTAV_PAYLOAD_SP_READY_POLL_USEC 2000000
#endif
// Backoff cap for the gentle sp-ready poll (usec): the interval grows by the base each not-ready
// poll until it reaches this ceiling.
#ifndef GTAV_PAYLOAD_SP_READY_POLL_MAX_USEC
#define GTAV_PAYLOAD_SP_READY_POLL_MAX_USEC 5000000
#endif

// Double-inject guard. Before mapping the worker, claim a per-pid lock file so two
// loaders (e.g. a stray parked instance racing the same launch, or a re-run while the
// menu is already live in that pid) cannot stack two workers + two hooks in one GTA
// process. Keyed by pid, so a relaunched GTA (new pid) always injects fresh. 1 = on
// (default); set 0 (menu-ctl --force) to deliberately re-inject the same running pid.
#ifndef GTAV_PAYLOAD_INJECT_GUARD
#define GTAV_PAYLOAD_INJECT_GUARD 1
#endif

// Executable (.text) live-address window of the target, from the target manifest's
// liveMapping. Every privileged .text protect/write (version check, frame-hook broker
// install, drain-slot pre-protect) is bounds-checked against this range: a kernel R/W to a
// wildly-wrong address (e.g. a stale pin after a game update) can fault in a kernel context
// and take the whole console down, so an out-of-range target fails closed instead. 0/0 = no
// range configured -> the guard is skipped (backward-compatible with a bare build).
#ifndef GTAV_LOADER_TEXT_LIVE_START
#define GTAV_LOADER_TEXT_LIVE_START 0
#endif
#ifndef GTAV_LOADER_TEXT_LIVE_END
#define GTAV_LOADER_TEXT_LIVE_END 0
#endif

// Build-gated real menu injection: map the feature-menu ELF into GTA and start its
// worker thread via the SDK-native injector. 0 = off (inert loader / dry-run hook).
#ifndef GTAV_MENU_PAYLOAD_INJECT
#define GTAV_MENU_PAYLOAD_INJECT 0
#endif

// Ptrace-free bootstrap used by the production inject route.
#ifndef GTAV_LOADER_CAVE_BOOTSTRAP
#define GTAV_LOADER_CAVE_BOOTSTRAP 0
#endif
#ifndef GTAV_LOADER_CAVE_ADDR
#define GTAV_LOADER_CAVE_ADDR 0
#endif
#ifndef GTAV_LOADER_CAVE_ALLOC
#define GTAV_LOADER_CAVE_ALLOC 0x200000
#endif
#ifndef GTAV_LOADER_CAVE_TIMEOUT_MS
#define GTAV_LOADER_CAVE_TIMEOUT_MS 5000
#endif
#if GTAV_LOADER_CAVE_BOOTSTRAP && !GTAV_LOADER_CAVE_ADDR && !GTAV_LOADER_UNIVERSAL
#error "PAYLOAD_LOADER_CAVE_BOOTSTRAP needs PAYLOAD_LOADER_CAVE_ADDR (the code cave address)"
#endif

#define GTAV_LOADER_TARGET_TRANSACTION GTAV_MENU_PAYLOAD_INJECT

// The one injection lane, ptrace-free: the cave bootstrap supplies the memory the worker is mapped
// into, and the worker starts its own thread from the first frame-hook fire. The loader never
// allocates remotely or starts a thread itself, so the whole lane never stops the game.
//
// Both safety gates are mandatory here rather than advisory. NOSTOP_STRICT records the backend's
// contract that a transfer the kernel path cannot serve fails instead of stopping the game. Without
// VERIFY_WRITES an image write to memory with no backing reports success while doing nothing, and
// the hook would then jump into a region of zeros.
#ifndef GTAV_LOADER_CAVE_INJECT
#define GTAV_LOADER_CAVE_INJECT 0
#endif
#if GTAV_PAYLOAD_BOOT_POOLS && !(GTAV_LOADER_CAVE_INJECT && GTAV_MENU_PAYLOAD_INJECT)
#error "BOOT_POOLS needs the ptrace-free cave lane (it shares the cave and the strict write path)"
#endif
#if GTAV_LOADER_CAVE_INJECT
#if !GTAV_LOADER_CAVE_BOOTSTRAP
#error "PAYLOAD_LOADER_CAVE_INJECT needs PAYLOAD_LOADER_CAVE_BOOTSTRAP=1 (it supplies the memory)"
#endif
#if !GTAV_PROC_NOSTOP_STRICT
#error "PAYLOAD_LOADER_CAVE_INJECT needs PAYLOAD_LOADER_NOSTOP_STRICT=1 (no target-stop fallback)"
#endif
#if !GTAV_ELF_INJECT_VERIFY_WRITES
#error "PAYLOAD_LOADER_CAVE_INJECT needs PAYLOAD_LOADER_VERIFY_WRITES=1 (a write must be read back)"
#endif
#endif

// Read the build-pin signature over the debug-memory path, which never stops the game and ignores
// page protections, so the probe needs no .text protect either. A handful of PT_ATTACH cycles was
// enough to jam the streaming I/O ring for good. The 0 arm (read, re-protect, read) is never
// built: every injecting build must set this, see below.
#ifndef GTAV_LOADER_PROBE_NOSTOP
#define GTAV_LOADER_PROBE_NOSTOP 0
#endif

// Every target transaction takes the cave lane and preserves the common exact build,
// no-elevation, strict I/O, and readback gates.
#if GTAV_LOADER_TARGET_TRANSACTION &&                                                           \
    (!GTAV_LOADER_CAVE_INJECT || !GTAV_LOADER_PROBE_NOSTOP || !GTAV_PROC_NOSTOP_IO ||           \
     !GTAV_PROC_NOSTOP_STRICT || !GTAV_ELF_INJECT_VERIFY_WRITES || !GTAV_MENU_PAYLOAD_INJECT || \
     !GTAV_LOADER_VERIFY_VERSION)
#error "injection requires an explicit strict, verified lane and exact build binding"
#endif

// Where menu-ctl uploads the feature-menu ELF the loader injects.
#ifndef GTAV_MENU_INJECT_ELF_PATH
#define GTAV_MENU_INJECT_ELF_PATH "/data/GTAVMenu/gtav-menu-feature-menu.elf"
#endif

#ifndef GTAV_MENU_EMBEDDED_WORKER
#define GTAV_MENU_EMBEDDED_WORKER 1
#endif

#if GTAV_MENU_EMBEDDED_WORKER && !GTAV_LOADER_UNIVERSAL
extern const uint8_t gtav_embedded_worker_start[];
extern const uint8_t gtav_embedded_worker_end[];
#endif

// Install the frame-hook patch broker the injected menu publishes (EXTERNAL_INSTALL
// build). The loader reads the broker from the injected image, makes the target
// native's .text page writable via kernel R/W, and writes the prologue jump -- so the
// drain fires on every RUNTIME call of that native. This catches the cached-pointer
// native call path that the registration-table slot swap cannot (scripts resolve a
// native handler once at load and call the cached pointer, bypassing the table). The
// in-process write would fault on PS5 execute-only .text; doing it from the loader via
// kernel R/W is what makes it safe. 0 = off.
#ifndef GTAV_MENU_INSTALL_PATCH_BROKER
#define GTAV_MENU_INSTALL_PATCH_BROKER 0
#endif

#if GTAV_LOADER_INSTALL_RENDER_PHASE && \
    (!GTAV_MENU_PAYLOAD_INJECT || !GTAV_MENU_INSTALL_PATCH_BROKER || !GTAV_LOADER_VERIFY_VERSION)
#error "render-phase auto-install requires injected worker, broker, and exact build verification"
#endif

#if GTAV_MENU_PAYLOAD_INJECT && GTAV_MENU_INSTALL_PATCH_BROKER && !GTAV_PAYLOAD_INJECT_GUARD
#error "production broker injection requires GTAV_PAYLOAD_INJECT_GUARD=1"
#endif

// Loader-owned broker contract. A staged worker may publish the request, but it cannot choose what
// privileged eboot address/bytes the loader will patch. Production make targets override every
// value below with the pinned PLAYER_PED_ID tuple; zero/default values fail validation.
#ifndef GTAV_LOADER_BROKER_TARGET
#define GTAV_LOADER_BROKER_TARGET 0ull
#endif
#ifndef GTAV_LOADER_BROKER_CONTINUATION
#define GTAV_LOADER_BROKER_CONTINUATION 0ull
#endif
#ifndef GTAV_LOADER_BROKER_PATCH_LEN
#define GTAV_LOADER_BROKER_PATCH_LEN 0u
#endif
#ifndef GTAV_LOADER_BROKER_STOLEN_LEN
#define GTAV_LOADER_BROKER_STOLEN_LEN 0u
#endif
#ifndef GTAV_LOADER_BROKER_EXPECTED_BYTES
#define GTAV_LOADER_BROKER_EXPECTED_BYTES 0x00
#endif

#if GTAV_LOADER_UNIVERSAL
#if !GTAV_MENU_PAYLOAD_INJECT || !GTAV_LOADER_VERIFY_VERSION || !GTAV_MENU_EMBEDDED_WORKER ||  \
    !GTAV_LOADER_CAVE_INJECT || !GTAV_LOADER_INSTALL_RENDER_PHASE || !GTAV_PAYLOAD_SP_READY || \
    !GTAV_PAYLOAD_SP_READY_DEREF || !GTAV_PAYLOAD_SP_READY_MODE
#error "universal delivery requires the reviewed embedded, cave, render and player-world gates"
#endif
static const GtavLoaderTargetProfile* g_loader_profile;
static int g_loader_profile_pid = -1;
static uint64_t g_loader_profile_token;
// The bound instance's code can be neither read nor written (locked.inc).
static int g_loader_code_locked;

static const char* loader_selected_title(void) {
  return g_loader_profile ? g_loader_profile->title_id : "supported GTA V";
}

static int loader_find_game(const char* ignored, int* pid_out) {
  char title[128];
  uint64_t token;
  (void)ignored;
  if (gtav_proc_foreground(title, sizeof(title), pid_out, &token) != 0) return -1;
  for (size_t i = 0; i < GTAV_LOADER_PROFILE_COUNT; ++i)
    if (strcmp(title, gtav_loader_profiles[i].title_id) == 0) return 0;
  *pid_out = -1;
  return -1;
}

// Runtime expressions are loader-only. Workers retain their manifest compiler values.
#undef GTAV_LOADER_CAVE_ADDR
#define GTAV_LOADER_CAVE_ADDR (g_loader_profile->cave_address)
#undef GTAV_LOADER_CAVE_ALLOC
#define GTAV_LOADER_CAVE_ALLOC (g_loader_profile->cave_allocation)
#undef GTAV_RENDER_PHASE_DISCOVERY_ORIGINAL
#define GTAV_RENDER_PHASE_DISCOVERY_ORIGINAL (g_loader_profile->render.original)
#undef GTAV_RENDER_PHASE_DISCOVERY_LEAF_VTABLE
#define GTAV_RENDER_PHASE_DISCOVERY_LEAF_VTABLE (g_loader_profile->render.leaf_vtable)
#undef GTAV_RENDER_PHASE_DISCOVERY_TASK_ID
#define GTAV_RENDER_PHASE_DISCOVERY_TASK_ID (g_loader_profile->render.task_id)
static inline const GtavRenderPhaseProfile* loader_render_profile(void) {
  static GtavRenderPhaseProfile locked;
  if (!g_loader_code_locked) return &g_loader_profile->render;
  locked = g_loader_profile->render;
  locked.code_locked = 1;
  return &locked;
}
#define loader_render_discover(read, context, result) \
  gtav_render_phase_discover_profile(loader_render_profile(), read, context, result)
#else
#define loader_selected_title() GTAV_PAYLOAD_TARGET_TITLE_ID
#define loader_find_game(title, pid) gtav_proc_find_game(title, pid)
#define loader_render_discover(read, context, result) \
  gtav_render_phase_discover(read, context, result)
#endif
