// Included by main.c; keeps the loader in one translation unit.

#if GTAV_PAYLOAD_BOOT_POOLS && (GTAV_PAYLOAD_WAIT_FOR_GAME || GTAV_PAYLOAD_PERSISTENT)
// Sleep up to wait_us, waking early when the running big-app id changes (a launch or an exit).
// Returns 1 on a change, 0 after the full wait, -1 on a daemon stop request. *slept_us gets the
// time actually slept. The persistent lease and stop flag are checked at their usual 100 ms
// cadence, not every slice.
static int boot_pool_watch_wait(unsigned long wait_us, unsigned long* slept_us) {
  const uint64_t app = gtav_proc_foreground_app_id();
  unsigned long slept = 0;
  int changed = 0;
  while (slept < wait_us) {
    const unsigned long slice =
        wait_us - slept < GTAV_BOOT_POOL_WATCH_USEC ? wait_us - slept : GTAV_BOOT_POOL_WATCH_USEC;
#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
    if (slept % 100000UL < slice && daemon_wait_interruptible(0) != 0) {
      *slept_us = slept;
      return -1;
    }
#endif
    usleep((useconds_t)slice);
    slept += slice;
    if (gtav_proc_foreground_app_id() != app) {
      changed = 1;
      break;
    }
  }
  *slept_us = slept;
  return changed;
}
#endif

#if GTAV_PAYLOAD_BOOT_POOLS
// The boot-pool stub waits ask these once a second: a daemon-stop, and whether `pid` is still the
// game (gtavmenu/boot_pool.h GtavBootPoolHooks).
static int boot_pool_stop_requested(void* context) {
  (void)context;
#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
  return daemon_should_stop();
#else
  return 0;
#endif
}

static int boot_pool_target_live(void* context, int pid) {
  (void)context;
#if GTAV_LOADER_TARGET_TRANSACTION && (GTAV_MENU_INSTALL_PATCH_BROKER || GTAV_PAYLOAD_SP_READY)
  return loader_target_is_live(pid);
#else
  (void)pid;
  return 1;
#endif
}

// Apply the bound build's boot-pool profile to a fresh instance. Returns the GTAV_BOOT_POOL_*
// status; only GTAV_BOOT_POOL_UNSAFE (code or cave not restored) must stop the menu inject.
static int loader_boot_pools(int pid, const GtavBuildPin* pin) {
  GtavBootPoolReport report;
  char line[384];
#if GTAV_LOADER_UNIVERSAL
  // Only the row bound to this exact instance may supply the profile, and it must name that
  // row's build and cave.
  if (!pin || !g_loader_profile || pin != &g_loader_profile->pin ||
      !loader_instance_token_matches(pid, g_loader_profile_token, "boot pools")) {
    gtav_logf("boot-pool: no bound universal row for pid=%d; stock pools", pid);
    return GTAV_BOOT_POOL_REFUSED;
  }
  if (g_loader_code_locked) {
    gtav_logf("boot-pool: the game's code is locked; stock pools");
    return GTAV_BOOT_POOL_REFUSED;
  }
  const GtavBootPoolProfile* profile = g_loader_profile->boot_pools;
  if (profile && (!profile->target_id || strcmp(profile->target_id, pin->target_id) != 0 ||
                  profile->cave_address != (uint64_t)g_loader_profile->cave_address)) {
    gtav_logf("boot-pool: refused for %s: profile names another build or cave; stock pools",
              pin->target_id);
    return GTAV_BOOT_POOL_REFUSED;
  }
#else
  const GtavBootPoolProfile* profile =
      pin ? gtav_boot_pool_find(gtav_boot_pool_profiles, GTAV_BOOT_POOL_PROFILE_COUNT,
                                pin->target_id)
          : NULL;
#endif
  if (!profile) {
    gtav_logf("boot-pool: no profile for %s; stock pools", pin ? pin->target_id : "unbound");
    return GTAV_BOOT_POOL_REFUSED;
  }
  if (!profile->enabled && !GTAV_PAYLOAD_BOOT_POOLS_FORCE) {
    gtav_logf("boot-pool: not enabled for %s yet; stock pools", profile->target_id);
    return GTAV_BOOT_POOL_REFUSED;
  }
  const GtavBootPoolHooks hooks = {boot_pool_stop_requested, boot_pool_target_live, NULL};
  gtav_boot_pool_apply(pid, profile, &report, &hooks);
  gtav_boot_pool_format(profile, &report, line, sizeof(line));
  gtav_logf("boot-pool: target=%s pid=%d %s", profile->target_id, pid, line);
  return report.status;
}
#endif

#if GTAV_MENU_PAYLOAD_INJECT
static void loader_profile_storage_mount(int pid) {
#if GTAV_LOADER_UNIVERSAL
  if (!g_loader_profile ||
      !loader_instance_token_matches(pid, g_loader_profile_token, "profile storage mount"))
    return;
#endif
  if (gtav_profile_storage_mount(loader_selected_title()) != 0) {
    gtav_logf("profile mount: unavailable for pid=%d; profile save/load will be unavailable", pid);
  }
}
#endif

static void notify_startup(int game_running) {
  static int notified = 0;
  if (notified) return;
  gtav_notify(game_running ? "GTAV Menu " GTAV_MENU_BUILD_VERSION
                           : "GTAV Menu " GTAV_MENU_BUILD_VERSION " - Load GTA");
  notified = 1;
}

// Find the game, optionally waiting for it to appear (Phase 1 wait-for-game).
// Returns 0 with *pid_out set once found. With waiting off this is a single probe
// (classic one-shot behaviour); with waiting on it polls every
// GTAV_PAYLOAD_WAIT_POLL_USEC until the game is foreground or the timeout elapses,
// returning -1 only after giving up. Polling uses the foreground big-app query, so
// it never ptraces the target while waiting. In the persistent daemon build it also
// heartbeats the single-instance lock and honours a stop request during the wait, so
// a daemon-stop lands even while GTA is closed (the relaunch-wait window).
static int find_game_wait(const char* title_id, int* pid_out) {
#if GTAV_PAYLOAD_WAIT_FOR_GAME || GTAV_PAYLOAD_PERSISTENT
  const unsigned long timeout_us = (unsigned long)GTAV_PAYLOAD_WAIT_TIMEOUT_SEC * 1000000UL;
  unsigned long waited_us = 0;
  unsigned long next_log_us = 0;  // log a heartbeat on the first miss, then every 30s
#if GTAV_PAYLOAD_BOOT_POOLS
  unsigned long settle_us = 0;  // after an app change, retry discovery at the settle cadence
#endif

  for (;;) {
    if (loader_find_game(title_id, pid_out) == 0) {
      notify_startup(1);
      if (waited_us > 0) {
        gtav_logf("game appeared after %lus of waiting", waited_us / 1000000UL);
      }
      return 0;
    }
    if (waited_us >= next_log_us) {
      gtav_logf("waiting for %s (foreground); waited %lus: %s", title_id, waited_us / 1000000UL,
                gtav_proc_last_error());
      if (next_log_us == 0) {
        notify_startup(0);
      }
      next_log_us = waited_us + 30000000UL;
    }
    if (timeout_us != 0 && waited_us >= timeout_us) {
      gtav_logf("gave up waiting for %s after %lus", title_id, waited_us / 1000000UL);
      return -1;
    }
#if GTAV_PAYLOAD_BOOT_POOLS
    {
      unsigned long slept_us = 0;
      const int woke = boot_pool_watch_wait(
          settle_us ? GTAV_BOOT_POOL_SETTLE_POLL_USEC : GTAV_PAYLOAD_WAIT_POLL_USEC, &slept_us);
      if (woke < 0) {
        gtav_logf("persistent: stop requested while waiting for %s; leaving daemon", title_id);
        return -1;
      }
      settle_us = woke ? 1000000UL : (settle_us > slept_us ? settle_us - slept_us : 0);
      waited_us += slept_us;
    }
#else
#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
    // Persistent daemon: keep the single-instance lease fresh while GTA is closed, and let a
    // daemon-stop interrupt this relaunch-wait sleep instead of waiting for the next whole poll.
    if (daemon_wait_interruptible(GTAV_PAYLOAD_WAIT_POLL_USEC) != 0) {
      gtav_logf("persistent: stop requested while waiting for %s; leaving daemon", title_id);
      return -1;
    }
#else
    usleep(GTAV_PAYLOAD_WAIT_POLL_USEC);
#endif
    waited_us += GTAV_PAYLOAD_WAIT_POLL_USEC;
#endif
  }
#else
  int result = loader_find_game(title_id, pid_out);
  notify_startup(result == 0);
  return result;
#endif
}

#if GTAV_LOADER_TARGET_TRANSACTION
// wait_for_sp_ready() outcomes (negative = do not inject). Defined unconditionally (not under the
// SP_READY gate) so the persistent re-arm in main() can name GTAV_SP_READY_TARGET_GONE even in a
// build without the gate compiled in, where wait_for_sp_ready() simply returns OK.
#define GTAV_SP_READY_OK 0
#define GTAV_SP_READY_GAVE_UP (-1)
#define GTAV_SP_READY_TARGET_GONE (-2)
#define GTAV_SP_READY_STOP_REQUESTED (-3)

#ifndef GTAV_PAYLOAD_SP_DEAD_FAILS
#define GTAV_PAYLOAD_SP_DEAD_FAILS 3u  // consecutive anchor-read failures before a liveness probe
#endif

// Block until the configured player-world/load readiness predicate is stable (see
// GTAV_PAYLOAD_SP_READY), then return GTAV_SP_READY_OK so the caller may inject. Returns OK
// immediately when the gate is off. Returns GTAV_SP_READY_GAVE_UP when a finite timeout (or the
// one-shot watchdog) elapses without the anchor satisfying, or GTAV_SP_READY_TARGET_GONE if the
// target pid dies or is recycled while we wait. `bound_token` is the app id of the instance the
// caller bound to (0 = take the current one). Every GTAV_SP_WAIT_RECHECK_USEC of waiting, whatever
// the reads did, the cheap non-ptrace liveness probe and the app id prove the pid is still that
// instance: a recycled pid can keep answering reads, so read failures alone never decide.
static int wait_for_sp_ready(int pid, const GtavBuildPin* pin, uint64_t bound_token) {
#if GTAV_PAYLOAD_SP_READY
  // The ready anchor comes from the bound build pin when one is selected (per-version
  // player-ped anchor), falling back to the compile-time default for bare/research builds.
  const uintptr_t ready_addr = (pin && pin->sp_ready_addr)
                                   ? (uintptr_t)pin->sp_ready_addr
                                   : (uintptr_t)(GTAV_PAYLOAD_SP_READY_ADDR);
  const size_t ready_deref_off = (pin && pin->sp_ready_addr)
                                     ? (size_t)pin->sp_ready_deref_offset
                                     : (size_t)(GTAV_PAYLOAD_SP_READY_DEREF_OFFSET);
  const uint64_t mask = (uint64_t)(GTAV_PAYLOAD_SP_READY_MASK);
  const uint64_t want = (uint64_t)(GTAV_PAYLOAD_SP_READY_VALUE)&mask;
  const size_t ready_size = (size_t)GTAV_PAYLOAD_SP_READY_SIZE;  // compile-time limited to <= 8
  const unsigned long timeout_us = (unsigned long)GTAV_PAYLOAD_SP_READY_TIMEOUT_SEC * 1000000UL;
  unsigned long waited_us = 0;
  unsigned long next_log_us = 0;
  unsigned long last_recheck_us = 0;
  unsigned consecutive_fail = 0u;
  unsigned consecutive_ready = 0u;
  const uint64_t instance = bound_token ? bound_token : gtav_proc_app_id(pid);
#if GTAV_PAYLOAD_PERSISTENT
  const unsigned long watchdog_us = 0;  // the daemon re-arms on its own
#else
  const unsigned long watchdog_us =
      timeout_us ? 0 : (unsigned long)GTAV_PAYLOAD_ONESHOT_SP_WATCHDOG_SEC * 1000000UL;
#endif
#if GTAV_PAYLOAD_SP_READY_GENTLE
  unsigned long poll_us = (unsigned long)GTAV_PAYLOAD_SP_READY_POLL_USEC;  // adaptive; backs off
#else
  const unsigned long poll_us = (unsigned long)GTAV_PAYLOAD_WAIT_POLL_USEC;  // fixed proven cadence
#endif

#if GTAV_PAYLOAD_SP_READY_DEREF
  gtav_logf("sp-ready: gating inject on [*0x%llx + 0x%llx]&0x%llx %s 0x%llx (read %d bytes)",
            (unsigned long long)ready_addr, (unsigned long long)ready_deref_off,
            (unsigned long long)mask,
            GTAV_PAYLOAD_SP_READY_MODE ? "!=" : "==", (unsigned long long)want, (int)ready_size);
#else
  gtav_logf("sp-ready: gating inject on [0x%llx]&0x%llx %s 0x%llx (read %d bytes)",
            (unsigned long long)ready_addr, (unsigned long long)mask,
            GTAV_PAYLOAD_SP_READY_MODE ? "!=" : "==", (unsigned long long)want, (int)ready_size);
#endif
#if GTAV_PAYLOAD_SP_READY_GENTLE
  gtav_logf("sp-ready: gentle poll on (base %luus, backoff cap %luus; %luus once ready)",
            (unsigned long)GTAV_PAYLOAD_SP_READY_POLL_USEC,
            (unsigned long)GTAV_PAYLOAD_SP_READY_POLL_MAX_USEC,
            (unsigned long)GTAV_PAYLOAD_WAIT_POLL_USEC);
#endif

  for (;;) {
#if GTAV_LOADER_UNIVERSAL
    if (!g_loader_profile || pin != &g_loader_profile->pin ||
        !loader_instance_token_matches(pid, g_loader_profile_token, "player-world readiness"))
      return GTAV_SP_READY_TARGET_GONE;
#endif
    if (gtav_sp_wait_recheck_due(waited_us, last_recheck_us, GTAV_SP_WAIT_RECHECK_USEC)) {
      last_recheck_us = waited_us;
      if (!gtav_sp_wait_same_instance(loader_target_is_live(pid), instance,
                                      gtav_proc_app_id(pid))) {
        gtav_logf(
            "sp-ready: pid=%d is no longer the instance this wait bound to (after %lus); "
            "abandoning the wait",
            pid, waited_us / 1000000UL);
        return GTAV_SP_READY_TARGET_GONE;
      }
    }
    uint64_t raw = 0;
    uintptr_t value_addr = ready_addr;
    int reachable;       // the anchor/base read reached the target (vs. a ptrace failure)
    int have_value = 0;  // we obtained a value to compare this poll
#if GTAV_PAYLOAD_PERSISTENT
    // Refresh the lease and notice daemon-stop before every ptrace read. The subsequent sleep is
    // interruptible too, so even the gentle 5s cadence never delays cancellation by a full poll.
    if (daemon_wait_interruptible(0) != 0) {
      gtav_logf("sp-ready: stop requested; abandoning readiness wait for pid=%d", pid);
      return GTAV_SP_READY_STOP_REQUESTED;
    }
#endif
#if GTAV_PAYLOAD_SP_READY_DEREF
    // One pointer hop: base = *(anchor); compare *(base + offset). A null base means the
    // player-manager singleton is not up yet -- the target is ALIVE, just not in-world yet, so
    // it counts as a successful (reachable) read, NOT a failure. Conflating "null base" with
    // "ptrace read failed" made the entire early-boot window trip the dead-target liveness probe
    // (a full pid scan) every few seconds and mislabel a booting game as "unreadable".
    uint64_t base = 0;
#if GTAV_PAYLOAD_SP_READY_GENTLE
    // Single-attach chained read: fold base=*(anchor) and value=*(base+off) into ONE whole-game
    // stop instead of two, halving the per-poll freeze on top of the backoff cadence. Semantics
    // (reachable / null-base / value-read) match the two-read path below.
    {
      int value_read = 0;
      reachable = (gtav_proc_read_chain(pid, value_addr, ready_deref_off, ready_size, &base, &raw,
                                        &value_read) == 0);
      have_value = value_read ? 1 : 0;
    }
#else
    reachable = (gtav_proc_read(pid, value_addr, &base, sizeof(base)) == 0);
    if (reachable && base != 0) {
      value_addr = (uintptr_t)base + ready_deref_off;
      have_value = (gtav_proc_read(pid, value_addr, &raw, ready_size) == 0);
    }
#endif
#else
    reachable = (gtav_proc_read(pid, value_addr, &raw, ready_size) == 0);
    have_value = reachable;
#endif

    // Liveness keys on whether the TARGET was reachable, never on readiness: a reachable-but-not-
    // ready poll (null base / value below threshold) resets the dead-target counter. Only genuine
    // consecutive ptrace failures -- what a dead/recycled pid looks like (ESRCH) -- escalate to the
    // cheap non-ptrace liveness probe, so a vanished target is abandoned instead of polled forever
    // (the watch timeout defaults to 0 = indefinite) while a booting game is left in peace.
    if (reachable) {
      consecutive_fail = 0u;
    } else if (++consecutive_fail >= GTAV_PAYLOAD_SP_DEAD_FAILS) {
      if (!loader_target_is_live(pid)) {
        gtav_logf("sp-ready: target pid=%d vanished after %lus (%s); abandoning the wait", pid,
                  waited_us / 1000000UL, gtav_proc_last_error());
        return GTAV_SP_READY_TARGET_GONE;
      }
      consecutive_fail = 0u;  // alive but transiently unreadable -> keep waiting
    }

    // Readiness with debounce: require GTAV_PAYLOAD_SP_READY_CONFIRMATIONS consecutive ready polls
    // before injecting so a one-shot transient can't trigger a load-crashing early inject.
    if (have_value) {
      uint64_t v = raw & mask;
      int ready = GTAV_PAYLOAD_SP_READY_MODE ? (v != want) : (v == want);
      if (ready) {
        if (++consecutive_ready >= (unsigned)GTAV_PAYLOAD_SP_READY_CONFIRMATIONS) {
          gtav_logf(
              "sp-ready: satisfied after %lus (read=0x%llx, %u confirmations); settling %luus",
              waited_us / 1000000UL, (unsigned long long)v,
              (unsigned)GTAV_PAYLOAD_SP_READY_CONFIRMATIONS,
              (unsigned long)GTAV_PAYLOAD_SP_READY_SETTLE_USEC);
          if (GTAV_PAYLOAD_SP_READY_SETTLE_USEC) {
#if GTAV_PAYLOAD_PERSISTENT
            if (daemon_wait_interruptible(GTAV_PAYLOAD_SP_READY_SETTLE_USEC) != 0) {
              gtav_logf("sp-ready: stop requested during settle delay for pid=%d", pid);
              return GTAV_SP_READY_STOP_REQUESTED;
            }
#else
            usleep(GTAV_PAYLOAD_SP_READY_SETTLE_USEC);
#endif
          }
#if GTAV_LOADER_UNIVERSAL
          if (!loader_instance_token_matches(pid, g_loader_profile_token, "readiness settle"))
            return GTAV_SP_READY_TARGET_GONE;
#endif
          return GTAV_SP_READY_OK;
        }
      } else {
        consecutive_ready = 0u;  // fell back below the threshold -> restart the streak
      }
    } else {
      consecutive_ready = 0u;  // could not compare this poll -> restart the streak
    }

    if (waited_us >= next_log_us) {
      if (have_value) {
        gtav_logf("sp-ready: not yet (waited %lus; anchor=0x%llx, ready streak %u/%u)",
                  waited_us / 1000000UL, (unsigned long long)(raw & mask), consecutive_ready,
                  (unsigned)GTAV_PAYLOAD_SP_READY_CONFIRMATIONS);
      } else if (reachable) {
        gtav_logf("sp-ready: not yet (waited %lus; player-manager singleton not up)",
                  waited_us / 1000000UL);
      } else {
        gtav_logf("sp-ready: not yet (waited %lus; anchor unreadable: %s)", waited_us / 1000000UL,
                  gtav_proc_last_error());
      }
      next_log_us = waited_us + 30000000UL;
    }
    if (timeout_us != 0 && waited_us >= timeout_us) {
      gtav_logf("sp-ready: timed out after %lus; not injecting", waited_us / 1000000UL);
      return GTAV_SP_READY_GAVE_UP;
    }
    if (gtav_sp_wait_expired(waited_us, watchdog_us)) {
      gtav_logf("sp-ready: no player world after %lus; not injecting (run watch again)",
                waited_us / 1000000UL);
      return GTAV_SP_READY_GAVE_UP;
    }
#if GTAV_PAYLOAD_PERSISTENT
    if (daemon_wait_interruptible(poll_us) != 0) {
      gtav_logf("sp-ready: stop requested during readiness backoff for pid=%d", pid);
      return GTAV_SP_READY_STOP_REQUESTED;
    }
#else
    usleep((useconds_t)poll_us);
#endif
    waited_us += poll_us;
#if GTAV_PAYLOAD_SP_READY_GENTLE
    // Adapt the NEXT interval: once the ped has appeared (a ready streak is building) poll fast so
    // the remaining confirmations resolve in ~1s each; otherwise keep backing off toward the cap.
    if (consecutive_ready > 0u) {
      poll_us = (unsigned long)GTAV_PAYLOAD_WAIT_POLL_USEC;
    } else if (poll_us < (unsigned long)GTAV_PAYLOAD_SP_READY_POLL_MAX_USEC) {
      poll_us += (unsigned long)GTAV_PAYLOAD_SP_READY_POLL_USEC;
      if (poll_us > (unsigned long)GTAV_PAYLOAD_SP_READY_POLL_MAX_USEC) {
        poll_us = (unsigned long)GTAV_PAYLOAD_SP_READY_POLL_MAX_USEC;
      }
    }
#endif
  }
#else
  (void)pid;
  (void)pin;
  (void)bound_token;
  return GTAV_SP_READY_OK;  // no load-readiness gate compiled in: caller injects directly
#endif
}
#endif  // GTAV_LOADER_TARGET_TRANSACTION
