// Included by main.c; keeps the loader in one translation unit.

#if GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
// ---- Persistent-daemon lifecycle: stop sentinel + single-instance lock. Side-effecting file ops;
// the pure decisions (same-instance, staleness) live in daemon_lifecycle.h so they are host-tested.
// Declared before find_game_wait / main so both can heartbeat the lock and honour a stop request.
// ----

static GtavDaemonControl g_daemon_control = {.owner_fd = -1};
static volatile sig_atomic_t g_daemon_stop_requested;
#if GTAV_MANAGED_RUNTIME
static GtavSupervisorRuntimeLease g_managed_runtime = {.supervisor_fd = -1};

static void managed_runtime_cleanup(void) {
  gtav_supervisor_runtime_release(&g_managed_runtime);
}
#endif

static void daemon_signal_stop(int signal_number) {
  (void)signal_number;
  g_daemon_stop_requested = 1;
}

// True if the host has dropped the stop sentinel (menu-ctl daemon-stop). Best effort; NOT deleted
// here -- a fresh daemon clears it once at startup so a leftover sentinel can't wedge the next run.
static int daemon_should_stop(void) {
  if (g_daemon_stop_requested || gtav_daemon_control_should_stop(&g_daemon_control)) return 1;
#if GTAV_MANAGED_RUNTIME
  if (!gtav_supervisor_runtime_alive(&g_managed_runtime)) return 1;
#endif
  return 0;
}

// Bump the daemon lock's mtime as a liveness heartbeat (existing lock only; best effort). Called on
// every poll tick -- idle, relaunch-wait, and SP-ready wait -- so a live daemon's lease never
// lapses.
static void daemon_lock_refresh(void) {
  gtav_daemon_control_refresh(&g_daemon_control);
}

// Sleep in short slices so a stop sentinel is honoured promptly even during a multi-second
// readiness interval or retry backoff. Keeping this here centralises both cancellation and daemon
// lock heartbeats; callers treat a non-zero return as "leave persistent mode now".
static int daemon_wait_interruptible(unsigned long wait_us) {
  const unsigned long slice_max_us = 100000UL;
  unsigned long remaining_us = wait_us;

  for (;;) {
    daemon_lock_refresh();
    if (daemon_should_stop()) {
      return -1;
    }
    if (remaining_us == 0) {
      return 0;
    }
    {
      unsigned long slice_us = remaining_us < slice_max_us ? remaining_us : slice_max_us;
      usleep((useconds_t)slice_us);
      remaining_us -= slice_us;
    }
  }
}

#if GTAV_MENU_INSTALL_PATCH_BROKER
#define LOADER_RETIRE_OK 0
#define LOADER_RETIRE_NOT_STOPPED 1
#define LOADER_RETIRE_TARGET_GONE 2
#define LOADER_RETIRE_RETRY (-1)

static int resident_instance_state(const LoaderResidentInstall* resident) {
  uint64_t current;
  if (resident == NULL || !resident->valid || resident->pid <= 0 || resident->token == 0)
    return LOADER_RETIRE_TARGET_GONE;
  current = gtav_proc_app_id(resident->pid);
  if (current == 0 || current != resident->token) return LOADER_RETIRE_TARGET_GONE;
  return loader_target_is_live(resident->pid) ? LOADER_RETIRE_OK : LOADER_RETIRE_RETRY;
}

static int resident_read_status(const LoaderResidentInstall* resident, GtavMenuStatus* status) {
  if (!loader_image_contains(resident->base, resident->image_size, resident->status,
                             sizeof(*status)) ||
      gtav_proc_read_nostop(resident->pid, resident->status, status, sizeof(*status)) != 0 ||
      status->magic != GTAV_MENU_STATUS_MAGIC ||
      status->abi_version != GTAV_MENU_STATUS_ABI_VERSION ||
      status->struct_size != sizeof(*status)) {
    gtav_logf("retire: worker status identity/read failed: %s", gtav_proc_last_error());
    return -1;
  }
  return 0;
}

static void resident_retire_wait(void) {
  daemon_lock_refresh();
  usleep(100000);
}

// Ask the worker to run its normal shutdown path. The command fields are written and read back
// before request_sequence is published, matching the host mailbox protocol. A STOPPED status is
// stronger than a mailbox acknowledgement: it proves phase/input/native cleanup finished.
static int resident_ensure_stopped(LoaderResidentInstall* resident, int request_stop) {
  GtavMenuStatus status;
  GtavMenuCommandMailbox mailbox;
  uint64_t sequence;
  int poll;

  if (resident_read_status(resident, &status) != 0) return LOADER_RETIRE_RETRY;
  if (status.state == GTAV_MENU_STATE_STOPPED) return LOADER_RETIRE_OK;
  if (!request_stop) return LOADER_RETIRE_NOT_STOPPED;
  if (status.state == GTAV_MENU_STATE_ERROR || status.state == GTAV_MENU_STATE_ZERO) {
    gtav_logf("retire: refusing STOP request from invalid worker state=%u error=%u", status.state,
              status.last_error);
    return LOADER_RETIRE_RETRY;
  }

  if (!loader_image_contains(resident->base, resident->image_size, resident->mailbox,
                             sizeof(mailbox))) {
    gtav_logf("retire: mailbox address is outside the mapped worker");
    return LOADER_RETIRE_RETRY;
  }
  for (poll = 0; poll < 20; ++poll) {
    int instance = resident_instance_state(resident);
    if (instance != LOADER_RETIRE_OK) return instance;
    if (gtav_proc_read_nostop(resident->pid, resident->mailbox, &mailbox, sizeof(mailbox)) != 0 ||
        mailbox.magic != GTAV_MENU_COMMAND_MAILBOX_MAGIC ||
        mailbox.abi_version != GTAV_MENU_COMMAND_MAILBOX_ABI_VERSION ||
        mailbox.struct_size != sizeof(mailbox)) {
      gtav_logf("retire: mailbox identity/read failed: %s", gtav_proc_last_error());
      return LOADER_RETIRE_RETRY;
    }
    if (mailbox.request_sequence == mailbox.ack_sequence) break;
    resident_retire_wait();
  }
  if (mailbox.request_sequence != mailbox.ack_sequence) {
    gtav_logf("retire: mailbox remained busy at sequence=%llu",
              (unsigned long long)mailbox.request_sequence);
    return LOADER_RETIRE_RETRY;
  }

  sequence = mailbox.request_sequence > mailbox.ack_sequence ? mailbox.request_sequence
                                                             : mailbox.ack_sequence;
  if (++sequence == 0) sequence = 1;
  {
    struct {
      uint32_t command;
      uint32_t status;
      uint64_t argument;
    } fields = {GTAV_MENU_COMMAND_STOP, GTAV_MENU_COMMAND_STATUS_PENDING, 0};
    if (gtav_proc_write_nostop(resident->pid,
                               resident->mailbox + offsetof(GtavMenuCommandMailbox, command),
                               &fields, sizeof(fields)) != 0 ||
        gtav_proc_read_nostop(resident->pid, resident->mailbox, &mailbox, sizeof(mailbox)) != 0 ||
        mailbox.command != GTAV_MENU_COMMAND_STOP ||
        mailbox.status != GTAV_MENU_COMMAND_STATUS_PENDING || mailbox.argument != 0 ||
        gtav_proc_write_nostop(
            resident->pid, resident->mailbox + offsetof(GtavMenuCommandMailbox, request_sequence),
            &sequence, sizeof(sequence)) != 0 ||
        gtav_proc_read_nostop(resident->pid, resident->mailbox, &mailbox, sizeof(mailbox)) != 0 ||
        mailbox.request_sequence != sequence) {
      gtav_logf("retire: STOP publication/readback failed: %s", gtav_proc_last_error());
      return LOADER_RETIRE_RETRY;
    }
  }
  gtav_logf("retire: STOP published sequence=%llu; waiting for worker STOPPED",
            (unsigned long long)sequence);

  for (poll = 0; poll < 100; ++poll) {
    int instance = resident_instance_state(resident);
    if (instance != LOADER_RETIRE_OK) return instance;
    if (resident_read_status(resident, &status) != 0) return LOADER_RETIRE_RETRY;
    if (status.state == GTAV_MENU_STATE_STOPPED) {
      gtav_logf("retire: worker STOPPED ticks=%llu hook_status=%u",
                (unsigned long long)status.ticks, status.hook_status);
      return LOADER_RETIRE_OK;
    }
    if (status.state == GTAV_MENU_STATE_ERROR) {
      gtav_logf("retire: worker entered ERROR=%u while stopping", status.last_error);
      return LOADER_RETIRE_RETRY;
    }
    resident_retire_wait();
  }
  gtav_logf("retire: timed out waiting for worker STOPPED (state=%u)", status.state);
  return LOADER_RETIRE_RETRY;
}

#if GTAV_LOADER_INSTALL_RENDER_PHASE
static int resident_verify_phase_restored(const LoaderResidentInstall* resident) {
  LoaderRenderPhaseState phase;
  uint64_t slot = 0;
  memset(&phase, 0, sizeof(phase));
  if (!loader_image_contains(resident->base, resident->image_size, resident->render_phase_state,
                             sizeof(phase)) ||
      resident->render_phase_slot == 0 || resident->render_phase_wrapper == 0 ||
      gtav_proc_read_nostop(resident->pid, resident->render_phase_state, &phase, sizeof(phase)) !=
          0 ||
      gtav_proc_read_nostop(resident->pid, resident->render_phase_slot, &slot, sizeof(slot)) != 0 ||
      phase.magic != LOADER_RENDER_PHASE_MAGIC || phase.abi != 1u || phase.size != sizeof(phase) ||
      phase.phase != LOADER_RENDER_PHASE_RESTORED || phase.error ||
      phase.slot != resident->render_phase_slot ||
      phase.wrapper != resident->render_phase_wrapper || slot != phase.original ||
#if GTAV_LOADER_UNIVERSAL
      !resident->profile || phase.original != resident->profile->render.original) {
#else
      phase.original != GTAV_RENDER_PHASE_DISCOVERY_ORIGINAL) {
#endif
    gtav_logf(
        "retire: render phase is not exactly restored (phase=%llu error=%llu slot=0x%llx "
        "original=0x%llx)",
        (unsigned long long)phase.phase, (unsigned long long)phase.error, (unsigned long long)slot,
        (unsigned long long)phase.original);
    return -1;
  }
  gtav_logf("retire: render phase exact-restored slot=0x%lx -> 0x%llx",
            (unsigned long)resident->render_phase_slot, (unsigned long long)slot);
  return 0;
}
#endif

#if GTAV_LOADER_UNIVERSAL
// The same order as below for the locked-code lane, whose hook is one pointer in the game's data.
static int resident_restore_script_run(LoaderResidentInstall* resident) {
  if (resident_verify_phase_restored(resident) != 0) return LOADER_RETIRE_RETRY;
  const int instance = resident_instance_state(resident);
  if (instance != LOADER_RETIRE_OK) return instance;
  if (locked_put_original_back(resident->pid, resident->run_slot, resident->run_thunk,
                               resident->run_original) != 0)
    return LOADER_RETIRE_RETRY;
  gtav_logf("retire: script-run hook exact-restored slot=0x%lx", (unsigned long)resident->run_slot);
  resident->valid = 0;
  return LOADER_RETIRE_OK;
}
#endif

// Restore the loader-owned PLAYER_PED_ID prologue only after the worker is STOPPED and the phase
// callback is exact-original. The no-stop kernel copy path ignores execute-only protection, so
// retirement never mutates the target mapping's protection and cannot fall back to PT_ATTACH.
static int resident_restore_broker(LoaderResidentInstall* resident) {
  GtavPatchBrokerState broker;
  uint8_t live[GTAV_PATCH_BROKER_MAX_BYTES];
  uint8_t installed[GTAV_PATCH_BROKER_MAX_BYTES];
  uint64_t jump_destination = 0;
  uint32_t restored = GTAV_PATCH_BROKER_STATE_RESTORED;
  uint32_t no_error = GTAV_PATCH_BROKER_ERROR_NONE;
  char note[GTAV_PATCH_BROKER_NOTE_LEN];
  int attempt;
  int exact = 0;

#if GTAV_LOADER_UNIVERSAL
  if (resident->code_locked) return resident_restore_script_run(resident);
#endif
  if (resident->pin == NULL ||
      !loader_image_contains(resident->base, resident->image_size, resident->broker,
                             sizeof(broker)) ||
      gtav_proc_read_nostop(resident->pid, resident->broker, &broker, sizeof(broker)) != 0) {
    gtav_logf("retire: broker identity/read failed: %s", gtav_proc_last_error());
    return LOADER_RETIRE_RETRY;
  }
  memcpy(&jump_destination, broker.jump + 6, sizeof(jump_destination));
  if (broker.magic != GTAV_PATCH_BROKER_MAGIC ||
      broker.abi_version != GTAV_PATCH_BROKER_ABI_VERSION || broker.struct_size != sizeof(broker) ||
      (broker.state != GTAV_PATCH_BROKER_STATE_READY &&
       broker.state != GTAV_PATCH_BROKER_STATE_INSTALLED &&
       broker.state != GTAV_PATCH_BROKER_STATE_RESTORED) ||
      broker.request_kind != GTAV_PATCH_BROKER_REQUEST_FRAME_HOOK ||
      broker.target_addr != resident->pin->broker_target ||
      broker.continuation_addr != resident->pin->broker_continuation ||
      broker.patch_len != resident->pin->broker_patch_len ||
      broker.stolen_len != resident->pin->broker_stolen_len ||
      broker.expected_len != broker.stolen_len || broker.restore_len != broker.stolen_len ||
      broker.jump_len != broker.patch_len || broker.restore_len < 14u ||
      broker.restore_len > GTAV_PATCH_BROKER_MAX_BYTES ||
      memcmp(broker.expected, resident->pin->broker_expected, broker.restore_len) != 0 ||
      memcmp(broker.original, resident->pin->broker_expected, broker.restore_len) != 0 ||
      memcmp(broker.jump, "\xff\x25\x00\x00\x00\x00", 6) != 0 ||
      jump_destination != broker.thunk_addr ||
      !loader_image_contains(resident->base, resident->image_size, (uintptr_t)broker.thunk_addr,
                             1u) ||
      !loader_text_write_ok(resident->pin, (uintptr_t)broker.target_addr, broker.restore_len)) {
    gtav_logf(
        "retire: broker differs from the loader-owned install contract; refusing .text write");
    return LOADER_RETIRE_RETRY;
  }
#if GTAV_LOADER_INSTALL_RENDER_PHASE
  if (resident_verify_phase_restored(resident) != 0) return LOADER_RETIRE_RETRY;
#endif
  {
    int instance = resident_instance_state(resident);
    if (instance != LOADER_RETIRE_OK) return instance;
  }

  memset(installed, 0, sizeof(installed));
  memcpy(installed, broker.original, broker.restore_len);
  memcpy(installed, broker.jump, broker.jump_len);
  if (gtav_proc_read_nostop(resident->pid, (uintptr_t)broker.target_addr, live,
                            broker.restore_len) != 0) {
    gtav_logf("retire: live prologue read failed: %s", gtav_proc_last_error());
    return LOADER_RETIRE_RETRY;
  }
  if (memcmp(live, broker.original, broker.restore_len) == 0) {
    exact = 1;
  } else if (memcmp(live, installed, broker.restore_len) != 0) {
    gtav_logf(
        "retire: live prologue is neither exact installed nor exact original; refusing write");
    return LOADER_RETIRE_RETRY;
  }

  // Once an original-byte write is attempted, finish or retry the same restoration regardless of
  // the daemon stop flag. Only a proven process-instance change stops further writes.
  for (attempt = 0; attempt < 6 && !exact; ++attempt) {
    if (attempt) resident_retire_wait();
    if (!loader_instance_token_matches(resident->pid, resident->token, "broker retirement"))
      return LOADER_RETIRE_TARGET_GONE;
    if (gtav_proc_write_nostop(resident->pid, (uintptr_t)broker.target_addr, broker.original,
                               broker.restore_len) == 0 &&
        gtav_proc_read_nostop(resident->pid, (uintptr_t)broker.target_addr, live,
                              broker.restore_len) == 0 &&
        memcmp(live, broker.original, broker.restore_len) == 0)
      exact = 1;
  }
  if (!exact) {
    gtav_logf("retire: FAILED to restore/verify %u original prologue bytes", broker.restore_len);
    return LOADER_RETIRE_RETRY;
  }

  memset(note, 0, sizeof(note));
  strncpy(note, "worker stopped; phase and frame hook exact-restored", sizeof(note) - 1u);
  if (gtav_proc_write_nostop(resident->pid,
                             resident->broker + offsetof(GtavPatchBrokerState, error), &no_error,
                             sizeof(no_error)) != 0 ||
      gtav_proc_write_nostop(resident->pid, resident->broker + offsetof(GtavPatchBrokerState, note),
                             note, sizeof(note)) != 0 ||
      gtav_proc_write_nostop(resident->pid,
                             resident->broker + offsetof(GtavPatchBrokerState, state), &restored,
                             sizeof(restored)) != 0) {
    gtav_logf("retire: prologue restored but broker publication failed: %s",
              gtav_proc_last_error());
    return LOADER_RETIRE_RETRY;
  }
  gtav_logf(
      "retire: frame-hook exact-restored target=0x%llx bytes=%u protections=untouched ptrace=0",
      (unsigned long long)broker.target_addr, broker.restore_len);
  resident->valid = 0;
  return LOADER_RETIRE_OK;
}

static int resident_retire(LoaderResidentInstall* resident, int request_stop) {
  int instance;
  int stopped;
  if (resident == NULL || !resident->valid) return LOADER_RETIRE_OK;
  instance = resident_instance_state(resident);
  if (instance != LOADER_RETIRE_OK) return instance;
  stopped = resident_ensure_stopped(resident, request_stop);
  if (stopped != LOADER_RETIRE_OK) return stopped;
  return resident_restore_broker(resident);
}
#endif  // GTAV_MENU_INSTALL_PATCH_BROKER

// Request the resident daemon's cooperative exit and wait up to 15 seconds for ownership.
// If it is still finishing work, keep its ownership intact and leave the stop request pending.
static int daemon_claim(void) {
  return gtav_daemon_control_claim(&g_daemon_control, GTAV_MENU_DEFAULT_DIR, 15000);
}

// Drop the daemon lock on exit so the next deploy can claim immediately.
static void daemon_release(void) {
  gtav_daemon_control_release(&g_daemon_control);
}
#endif  // GTAV_MENU_PAYLOAD_INJECT && GTAV_PAYLOAD_PERSISTENT
