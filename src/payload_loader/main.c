// Standalone GTAV-Menu payload loader.
//
// Launched as a self-contained payload ELF by a generic PS5 payload loader (the
// ps5-payload-sdk PS5_DEPLOY server on port 9021) -- no etaHEN daemon, no
// .plugin, no libhijacker. The SDK CRT binds kernel R/W before main(); from
// there this uses the enabler-agnostic process-control backend (proc_backend.h)
// to reach the running game. Production waits for the configured player-world
// readiness anchor, maps the menu worker ELF into GTA, and lets the first frame-hook
// fire start its worker thread. The explicit smoke profile performs no injection.

#include "loader_config.inc"
#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
// Defined with the daemon lifecycle helpers below. Forward declarations let long-running inject
// handshakes use the same bounded, stop-aware wait as the outer persistent loop.
static int daemon_should_stop(void);
static void daemon_lock_refresh(void);
static int daemon_wait_interruptible(unsigned long wait_us);
#endif

#if GTAV_LOADER_TARGET_TRANSACTION && (GTAV_MENU_INSTALL_PATCH_BROKER || GTAV_PAYLOAD_SP_READY)
// Cheap, non-ptrace liveness probe: is `pid` still the foreground game instance? 1 = live (the
// title is running and still owns this pid), 0 = the pid is gone or recycled to a different app.
// Uses the foreground big-app query (gtav_proc_find_game), NOT ptrace, so it is safe to call
// against a target that may be dying or already gone -- unlike the kernel R/W it guards. The SP
// gate and the broker .text write both consult it so the loader never ptraces / kernel-writes a
// process that is no longer our game.
static int loader_target_is_live(int pid) {
  int cur = -1;
  if (gtav_proc_find_game(loader_selected_title(), &cur) != 0) {
    return 0;  // the title is not running at all -> the prior pid is gone
  }
  return cur == pid ? 1 : 0;  // same pid still the title -> live; different -> recycled
}
#endif

#if GTAV_LOADER_TARGET_TRANSACTION
// Bind every multi-stage inject transaction to the app-id captured for this exact launch. A raw
// pid can be recycled while readiness polling or mapping is in progress; app-id changes on every
// launch. Unknown identity is fail-closed because privileged writes cannot safely target a pid
// whose instance cannot be proven.
static int loader_instance_token_matches(int pid, uint64_t expected_token, const char* stage) {
  uint64_t current_token = gtav_proc_app_id(pid);
#if GTAV_LOADER_UNIVERSAL
  if (g_loader_profile &&
      (g_loader_profile_pid != pid || g_loader_profile_token != expected_token ||
       !loader_target_is_live(pid))) {
    gtav_logf("inject: selected title/instance changed at %s", stage);
    return 0;
  }
#endif
  if (expected_token == 0 || current_token == 0 || current_token != expected_token) {
    gtav_logf("inject: instance changed/unknown at %s pid=%d token=0x%llx->0x%llx", stage, pid,
              (unsigned long long)expected_token, (unsigned long long)current_token);
    return 0;
  }
  return 1;
}
#endif

#if GTAV_LOADER_TARGET_TRANSACTION && (GTAV_LOADER_VERIFY_VERSION || GTAV_MENU_INSTALL_PATCH_BROKER)
// Refuse a privileged .text protect/write whose [addr, addr+len) is not fully inside the
// target's known executable live range. The bounds come from the build pin selected for the
// running target (pin->text_live_*, from the manifest liveMapping); when no pin is bound this
// falls back to the compile-time GTAV_LOADER_TEXT_LIVE_* defaults (bare/research builds).
// A kernel R/W to a wildly-wrong address -- e.g. a stale pin after a silent game update -- can
// fault in a kernel context and take the whole console down, so bounds-check first and fail
// closed. Returns 1 if the operation is in range (or no range was configured, i.e. a bare build),
// 0 if it must be refused. Read-only probes are NOT gated -- only the kernel-write path.
static int loader_text_write_ok(const GtavBuildPin* pin, uintptr_t addr, size_t len) {
  const uintptr_t lo =
      pin ? (uintptr_t)pin->text_live_start : (uintptr_t)(GTAV_LOADER_TEXT_LIVE_START);
  const uintptr_t hi = pin ? (uintptr_t)pin->text_live_end : (uintptr_t)(GTAV_LOADER_TEXT_LIVE_END);
  if (lo == 0 && hi == 0) {
    return 1;  // no range configured -> guard disabled (backward-compatible bare build)
  }
  if (hi <= lo || len == 0 || len > (size_t)(hi - lo)) {
    return 0;
  }
  return (addr >= lo && addr <= hi - len) ? 1 : 0;  // [addr, addr+len) subset of [lo, hi)
}
#endif

#include "broker.inc"

#include "ownership.inc"

#include "locked.inc"

#include "build_binding.inc"

#include "inject.inc"

#include "lifecycle.inc"

#include "readiness.inc"

// The console's firmware, when it is the reason, explains a refusal better than `message`.
static void notify_refusal(const char* message) {
  const char* firmware = gtav_proc_firmware_refusal();
  gtav_notify(firmware ? firmware : message);
}

#if GTAV_LOADER_CAVE_INJECT
static void notify_no_region(void) {
#if GTAV_LOADER_UNIVERSAL
  if (g_loader_code_locked && g_locked_refusal) {
    gtav_notify(g_locked_refusal);
    return;
  }
#endif
  gtav_notify("GTAVMenu cave bootstrap failed");
}
#endif

int main(void) {
  int pid = -1;

  // FreeBSD's special tid -1 changes the process name shown by the payload host.
  syscall(SYS_thr_set_name, -1, "gtav-menu.elf");
#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
  signal(SIGTERM, daemon_signal_stop);
  signal(SIGINT, daemon_signal_stop);
#endif

  mkdir("/data", 0777);
  mkdir(GTAV_MENU_DEFAULT_DIR, 0777);
  gtav_log_open(GTAV_MENU_DEFAULT_LOG);
  gtav_logf("payload loader starting (sdk-native process backend)");
  gtav_logf("GTAV Menu %s", GTAV_MENU_BUILD_VERSION);
#if GTAV_LOADER_UNIVERSAL
  gtav_logf("%s", gtav_universal_registry_identity);
  gtav_logf("%s", gtav_universal_build_identity);
  gtav_logf("%s", gtav_universal_inventory_identity);
#endif

#if GTAV_MANAGED_RUNTIME
  if (gtav_supervisor_runtime_attach(&g_managed_runtime, GTAV_MENU_DEFAULT_DIR) != 0) {
    gtav_logf("managed runtime: no live Toolbox supervisor lease: %s", strerror(errno));
    gtav_log_close();
    return 1;
  }
  if (atexit(managed_runtime_cleanup) != 0) {
    gtav_logf("managed runtime: could not register lifecycle cleanup");
    gtav_supervisor_runtime_release(&g_managed_runtime);
    gtav_log_close();
    return 1;
  }
  gtav_logf("managed runtime: attached to supervisor session=%016llx",
            (unsigned long long)g_managed_runtime.token);
#endif

  if (gtav_proc_backend_init() != 0) {
    gtav_logf("backend init failed: %s", gtav_proc_last_error());
    notify_refusal("GTAVMenu payload: no kernel R/W");
    gtav_log_close();
    return 1;
  }
  gtav_logf("backend init ok");
#if defined(GTAV_PRETEND_LOCKED) && GTAV_PRETEND_LOCKED
  gtav_logf("DIAGNOSTIC BUILD: every copy of the game is treated as if its code were locked");
  gtav_notify("GTAVMenu test build: pretending the game's code is locked");
#endif

#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
  // Ownership and stale-sentinel clearing are serialised with other deployments.
  gtav_logf("persistent: claiming ownership; requesting any previous daemon to stop");
  if (daemon_claim() != 0) {
    gtav_logf("persistent: replacement failed (%s); previous ownership left intact",
              strerror(errno));
    gtav_notify("GTAVMenu daemon replacement failed");
    gtav_log_close();
    return 1;
  }
  gtav_logf("persistent: ownership acquired pid=%d", getpid());
#if GTAV_MANAGED_RUNTIME
  if (gtav_supervisor_runtime_publish_ack(&g_managed_runtime, getpid()) != 0) {
    gtav_logf("managed runtime: supervisor disappeared before ready acknowledgement");
    daemon_release();
    gtav_log_close();
    return 1;
  }
  gtav_logf("managed runtime: ready acknowledgement published");
#endif
#endif

  if (find_game_wait(loader_selected_title(), &pid) != 0) {
    gtav_logf("game not found: %s", gtav_proc_last_error());
    gtav_notify("GTAVMenu payload: game not running");
#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
    daemon_release();  // stop requested (or wait timed out) before GTA ever appeared
    gtav_logf("persistent: daemon exited");
#endif
    gtav_log_close();
    return 0;
  }
  gtav_logf("found game %s pid=%d", loader_selected_title(), pid);

#if GTAV_LOADER_TARGET_TRANSACTION
#if GTAV_PAYLOAD_PERSISTENT
  {
    // Dormant daemon: wait for SP-ready, inject, then stay resident and re-arm on each relaunch.
    // Re-arm keys on the game INSTANCE (pid + app-id token, gtav_daemon_same_instance), NOT the raw
    // pid: if the console recycles the pid for the relaunched game, a pid-only check would idle
    // forever and never re-inject. `pid` holds the first foreground GTA from find_game_wait above.
    int served_pid = -1;
    uint64_t served_token = 0;
    LoaderResidentInstall resident;
    memset(&resident, 0, sizeof(resident));
    for (;;) {
      uint64_t cur_token = gtav_proc_app_id(pid);
      daemon_lock_refresh();  // heartbeat the single-instance lease each iteration (idle cadence)
      if (daemon_should_stop()) {
#if GTAV_MENU_INSTALL_PATCH_BROKER
        int retire_rc = resident_retire(&resident, 1);
        if (retire_rc == LOADER_RETIRE_OK || retire_rc == LOADER_RETIRE_TARGET_GONE) {
          gtav_logf("persistent: stop requested; resident retirement complete");
          break;
        }
        gtav_logf("persistent: stop requested; exact retirement pending rc=%d", retire_rc);
        resident_retire_wait();
        continue;
#else
        gtav_logf("persistent: stop requested; exiting daemon");
        break;
#endif
      }
#if GTAV_MENU_INSTALL_PATCH_BROKER
      if (resident.valid &&
          !gtav_daemon_same_instance(pid, cur_token, resident.pid, resident.token)) {
        int old_state = resident_instance_state(&resident);
        if (old_state == LOADER_RETIRE_TARGET_GONE) {
          gtav_logf("persistent: prior resident instance is gone; dropping lifecycle handles");
          memset(&resident, 0, sizeof(resident));
        } else {
          gtav_logf("persistent: prior resident still exists; refusing a second mapped instance");
          resident_retire_wait();
          pid = resident.pid;
          continue;
        }
      }
#endif
      if (!gtav_daemon_same_instance(pid, cur_token, served_pid, served_token)) {
        // A fresh instance (new pid, or a recycled pid now running a new game): bind the build
        // pin first (auto-detect which supported GTA V build is live, reject unsupported builds
        // before any worker map/privileged write), then gate on stable player-world readiness
        // using that build's anchor, then inject. This does not prove Story/offline mode.
        int sp;
        const GtavBuildPin* pin = NULL;
        int injectable = 1;
        int unsupported = 0;
        gtav_logf("persistent: serving new game pid=%d token=0x%llx", pid,
                  (unsigned long long)cur_token);
#if GTAV_LOADER_VERIFY_VERSION
        {
          int bind_rc = bind_build(pid, cur_token, &pin);
          if (bind_rc == GTAV_BUILD_BIND_ERROR) {
            gtav_logf("persistent: build detect failed for pid=%d (%s); idling until relaunch", pid,
                      gtav_proc_last_error());
            injectable = 0;
          } else if (bind_rc == GTAV_BUILD_BIND_UNSUPPORTED) {
            gtav_logf("persistent: pid=%d is an unsupported GTA V build; not injecting", pid);
            unsupported = 1;
            injectable = 0;
          }
        }
#endif
        if (!injectable) {
          // Leave the game untouched. Serve this instance so the daemon idles until a NEW
          // instance/relaunch instead of re-probing a known-bad build every loop.
          notify_refusal(unsupported ? "GTAVMenu: unsupported GTA V build"
                                     : "GTAVMenu payload: build detect failed");
          served_pid = pid;
          served_token = cur_token;
          goto persistent_wait_instance;
        }
#if GTAV_PAYLOAD_BOOT_POOLS
        if (loader_boot_pools(pid, pin) == GTAV_BOOT_POOL_UNSAFE) {
          gtav_logf("persistent: boot-pool left pid=%d's code changed; not injecting it", pid);
          gtav_notify("GTAVMenu: boot pools could not restore the game code");
          served_pid = pid;
          served_token = cur_token;
          goto persistent_wait_instance;
        }
#endif
        loader_profile_storage_mount(pid);
        sp = wait_for_sp_ready(pid, pin, cur_token);
        if (sp == GTAV_SP_READY_OK) {
          uint64_t inject_token = gtav_proc_app_id(pid);
          uint64_t quarantine_token = inject_token;
          int ir;
          int retry_inject = 0;
          if (cur_token == 0 || inject_token == 0 || inject_token != cur_token) {
            gtav_logf(
                "persistent: game instance changed/unknown across readiness pid=%d "
                "token=0x%llx->0x%llx; restarting gate",
                pid, (unsigned long long)cur_token, (unsigned long long)inject_token);
            if (daemon_wait_interruptible(GTAV_PAYLOAD_RETRY_BACKOFF_USEC) != 0) {
              gtav_logf("persistent: stop requested during instance-change backoff");
              break;
            }
            continue;
          }
#if GTAV_LOADER_INSTALL_RENDER_PHASE
          {
            int phase_ready = wait_for_render_phase_ready(pid, inject_token);
            if (phase_ready == GTAV_PHASE_READY_STOP_REQUESTED) {
              gtav_logf("persistent: stop requested during render-phase readiness wait");
              break;
            }
            if (phase_ready == GTAV_PHASE_READY_TARGET_GONE) {
              gtav_logf("persistent: target pid=%d vanished before render phase was ready", pid);
              served_pid = pid;
              served_token = cur_token;
              goto persistent_wait_instance;
            }
            if (phase_ready != GTAV_PHASE_READY_OK) {
              gtav_notify("GTAVMenu render phase unavailable");
              gtav_logf(
                  "persistent: render-phase readiness failed for pid=%d; worker was not mapped",
                  pid);
              served_pid = pid;
              served_token = cur_token;
              goto persistent_wait_instance;
            }
          }
#endif
          {
            uint64_t cave_base = 0;
            uint64_t cave_reserved = 0;
#if GTAV_LOADER_CAVE_INJECT
            // Per instance: the previous game's mapping died with its process.
            if (cave_acquire_region(pid, pin, &cave_base, &cave_reserved) != 0) {
              // Serve this instance so the daemon idles until the next relaunch rather than
              // re-installing the stub every loop against a game that cannot take it.
              notify_no_region();
              gtav_logf("persistent: cave bootstrap failed for pid=%d; idling until relaunch", pid);
              served_pid = pid;
              served_token = cur_token;
              goto persistent_wait_instance;
            }
#endif
            ir = run_inject(pid, inject_token, pin, cave_base, cave_reserved, &quarantine_token,
                            &resident);
          }
          if (ir == 0) {
            gtav_notify("GTAVMenu injected");
            gtav_logf("inject: overall OK (pid=%d)", pid);
            served_pid = pid;  // re-arm: idle until a DIFFERENT instance appears
            served_token = quarantine_token;
          } else if (ir == GTAV_INJECT_PARTIAL_BROKER_FAILED) {
            // The worker is already mapped, so retrying cannot safely repair this instance without
            // remote unmap/reconciliation support. Quarantine it until the next game launch while
            // keeping the result an explicit failure (never a false "overall OK").
            gtav_notify("GTAVMenu inject partial; broker failed");
            gtav_logf("inject: overall PARTIAL_BROKER_FAILED (pid=%d)", pid);
            gtav_logf("persistent: partial broker install for pid=%d; awaiting a new game instance",
                      pid);
            served_pid = pid;
            served_token = quarantine_token;
          } else if (ir == GTAV_INJECT_PARTIAL_MAP_FAILED) {
            // The injector reserved remote memory before a later stage failed. Without a verified
            // remote unmap, retrying could stack images or start against corrupted partial state.
            gtav_notify("GTAVMenu inject partial; mapping retained");
            gtav_logf("inject: overall PARTIAL_MAP_FAILED (pid=%d)", pid);
            gtav_logf("persistent: partial map for pid=%d; awaiting a new game instance", pid);
            served_pid = pid;
            served_token = quarantine_token;
          } else if (ir == GTAV_INJECT_ALREADY_LOADED) {
            // A live lock proves only that some worker owns this instance, not that its broker,
            // build, or heartbeat is healthy. Avoid a retry loop, but never promote it to success
            // without a future reconciliation path.
            gtav_notify("GTAVMenu worker present; health unknown");
            gtav_logf("inject: overall ALREADY_UNRECONCILED (pid=%d)", pid);
            gtav_logf(
                "persistent: existing worker for pid=%d was not reconciled; awaiting new instance",
                pid);
            served_pid = pid;
            served_token = quarantine_token;
          } else if (ir == GTAV_INJECT_BUSY) {
            // A competing loader/manual route has not yet published a durable Q/I/M outcome.
            // Retry this same instance after backoff; BUSY is not proof that a worker exists.
            gtav_logf("inject: overall BUSY (pid=%d)", pid);
            retry_inject = 1;
          } else {
            gtav_notify("GTAVMenu inject failed");
            gtav_logf("inject: overall FAIL (pid=%d)", pid);
            retry_inject = 1;
          }

          // run_inject defers cancellation across a committed broker transaction. Always publish
          // and classify its completed result before honouring the pending daemon-stop request, so
          // an installed or rolled-back hook is never left without an overall outcome in the log.
          if (daemon_should_stop()) {
            gtav_logf(
                "persistent: stop requested during inject; result recorded; entering retirement");
            continue;
          }
          if (retry_inject) {
            if (daemon_wait_interruptible(GTAV_PAYLOAD_RETRY_BACKOFF_USEC) != 0) {
              gtav_logf("persistent: stop requested during inject retry backoff");
              break;
            }
          }
        } else if (sp == GTAV_SP_READY_STOP_REQUESTED) {
          gtav_logf("persistent: stop requested during SP-ready wait; exiting daemon");
          break;
        } else if (sp == GTAV_SP_READY_TARGET_GONE) {
          gtav_logf("persistent: target pid=%d vanished before SP-ready; awaiting relaunch", pid);
          served_pid = pid;  // mark served so we wait for a DIFFERENT instance, not this dead pid
          served_token = cur_token;
        } else {
          // Finite SP timeout while the game is still up: do NOT abandon a live game (the old code
          // marked it served and never retried). Back off and re-evaluate the same instance.
          gtav_logf("persistent: sp-ready gave up for pid=%d; will retry", pid);
          if (daemon_wait_interruptible(GTAV_PAYLOAD_RETRY_BACKOFF_USEC) != 0) {
            gtav_logf("persistent: stop requested during SP-ready retry backoff");
            break;
          }
        }
      } else {
#if GTAV_MENU_INSTALL_PATCH_BROKER
        // A host `stop` or in-game Stop Runtime reaches STOPPED independently of daemon-stop.
        // Reconcile it here and remove the loader-owned .text detour while the exact instance is
        // still foreground. A running worker is the ordinary idle case.
        if (resident.valid) {
          int retire_rc = resident_retire(&resident, 0);
          if (retire_rc == LOADER_RETIRE_OK) {
            gtav_logf("persistent: stopped worker exact-retired; awaiting relaunch");
          } else if (retire_rc == LOADER_RETIRE_TARGET_GONE) {
            memset(&resident, 0, sizeof(resident));
          }
        }
#endif
        // Still the instance we served: idle, but let daemon-stop break the poll immediately.
#if GTAV_PAYLOAD_BOOT_POOLS
        {
          // Wake on an app change too, so a quick relaunch is still seen before its parse.
          unsigned long slept_us = 0;
          if (boot_pool_watch_wait(GTAV_PAYLOAD_PERSISTENT_IDLE_POLL_USEC, &slept_us) < 0) {
            gtav_logf("persistent: stop requested while idling; entering exact retirement");
            continue;
          }
        }
#else
        if (daemon_wait_interruptible(GTAV_PAYLOAD_PERSISTENT_IDLE_POLL_USEC) != 0) {
          gtav_logf("persistent: stop requested while idling; entering exact retirement");
          continue;
        }
#endif
      }
    persistent_wait_instance:;
      // Wait for the foreground GTA for the next iteration. In the persistent build find_game_wait
      // also heartbeats the lock and honours a stop request internally, so a quit/relaunch or a
      // daemon-stop both resolve here; it returns non-zero only on stop or the (default-off) wait
      // timeout -> leave the daemon.
      if (find_game_wait(loader_selected_title(), &pid) != 0) {
#if GTAV_MENU_INSTALL_PATCH_BROKER
        if (daemon_should_stop() && resident.valid) {
          int retire_rc = resident_retire(&resident, 1);
          if (retire_rc != LOADER_RETIRE_OK && retire_rc != LOADER_RETIRE_TARGET_GONE) {
            gtav_logf(
                "persistent: target is not foreground; retaining daemon until retirement or exit");
            resident_retire_wait();
            pid = resident.pid;
            continue;
          }
        }
#endif
        gtav_logf("persistent: wait ended (stop/timeout); exiting daemon");
        break;
      }
    }
    daemon_release();
    gtav_logf("persistent: daemon exited");
    gtav_log_close();
    return 0;
  }
#else
  {
    // One-shot: bind the build pin (auto-detect supported build, reject unsupported cleanly),
    // gate on SP-ready with that build's anchor, then inject and exit.
    const GtavBuildPin* pin = NULL;
#if GTAV_LOADER_VERIFY_VERSION
    uint64_t bind_token = gtav_proc_app_id(pid);
#endif
#if GTAV_LOADER_VERIFY_VERSION
    {
      int bind_rc = bind_build(pid, bind_token, &pin);
      if (bind_rc == GTAV_BUILD_BIND_ERROR) {
        gtav_logf("build detect failed for pid=%d (%s); not injecting", pid,
                  gtav_proc_last_error());
        notify_refusal("GTAVMenu payload: injection not possible");
        gtav_log_close();
        return 1;
      }
      if (bind_rc == GTAV_BUILD_BIND_UNSUPPORTED) {
        gtav_logf("pid=%d is an unsupported GTA V build; not injecting", pid);
        notify_refusal("GTAVMenu: unsupported GTA V build");
        gtav_log_close();
        return 0;
      }
    }
#endif

#if GTAV_PAYLOAD_BOOT_POOLS
    if (loader_boot_pools(pid, pin) == GTAV_BOOT_POOL_UNSAFE) {
      gtav_logf("boot-pool left pid=%d's code changed; not injecting", pid);
      gtav_notify("GTAVMenu: boot pools could not restore the game code");
      gtav_log_close();
      return 1;
    }
#endif
#if GTAV_MENU_PAYLOAD_INJECT
    loader_profile_storage_mount(pid);
#if GTAV_LOADER_VERIFY_VERSION
    const uint64_t wait_token = bind_token;  // the instance the build pin was bound to
#else
    const uint64_t wait_token = gtav_proc_app_id(pid);
#endif
    if (wait_for_sp_ready(pid, pin, wait_token) != GTAV_SP_READY_OK) {
      gtav_logf("sp-ready gave up; not injecting");
      gtav_notify("GTAVMenu payload: player world not ready");
      gtav_log_close();
      return 0;
    }
    {
      uint64_t inject_token = gtav_proc_app_id(pid);
      uint64_t quarantine_token = inject_token;
      uint64_t cave_base = 0;
      uint64_t cave_reserved = 0;
      int ir;
#if GTAV_LOADER_INSTALL_RENDER_PHASE
      {
        int phase_ready = wait_for_render_phase_ready(pid, inject_token);
        if (phase_ready != GTAV_PHASE_READY_OK) {
          gtav_logf("render-phase readiness failed; worker was not mapped");
          gtav_notify(phase_ready == GTAV_PHASE_READY_STOP_REQUESTED
                          ? "GTAVMenu payload: stopped before render ready"
                          : "GTAVMenu render phase unavailable");
          gtav_log_close();
          return phase_ready == GTAV_PHASE_READY_TARGET_GONE ? 0 : 1;
        }
      }
#endif
#if GTAV_LOADER_CAVE_INJECT
      // Obtain the worker's memory from inside the game instead of by remote mmap. This runs after
      // sp-ready on purpose: the stub only executes when the game's scripts call the hooked native.
      if (cave_acquire_region(pid, pin, &cave_base, &cave_reserved) != 0) {
        notify_no_region();
        gtav_log_close();
        return 1;
      }
#endif
      ir = run_inject(pid, inject_token, pin, cave_base, cave_reserved, &quarantine_token, NULL);
      if (ir == 0) {
        gtav_notify("GTAVMenu injected");
        gtav_logf("inject: overall OK (pid=%d)", pid);
      } else if (ir == GTAV_INJECT_ALREADY_LOADED) {
        gtav_notify("GTAVMenu worker present; health unknown");
        gtav_logf("inject: overall ALREADY_UNRECONCILED");
      } else if (ir == GTAV_INJECT_BUSY) {
        gtav_notify("GTAVMenu inject busy; retry later");
        gtav_logf("inject: overall BUSY");
      } else if (ir == GTAV_INJECT_PARTIAL_BROKER_FAILED) {
        gtav_notify("GTAVMenu inject partial; broker failed");
        gtav_logf("inject: overall PARTIAL_BROKER_FAILED");
      } else if (ir == GTAV_INJECT_PARTIAL_MAP_FAILED) {
        gtav_notify("GTAVMenu inject partial; mapping retained");
        gtav_logf("inject: overall PARTIAL_MAP_FAILED");
      } else {
        gtav_notify("GTAVMenu inject failed");
        gtav_logf("inject: overall FAIL");
      }
      gtav_log_close();
      return ir == 0 ? 0 : 1;
    }
#endif
  }
#endif
#endif

  gtav_logf("smoke profile: target discovered; injection disabled");
  gtav_notify("GTAVMenu smoke payload: injection disabled");
  gtav_log_close();
  return 0;
}
