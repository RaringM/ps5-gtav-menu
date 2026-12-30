// Included by inject.inc; render readiness, installation and verification.

#if GTAV_LOADER_INSTALL_RENDER_PHASE
#define LOADER_RENDER_PHASE_MAGIC 0x3148505249545447ull
#define LOADER_RENDER_PHASE_UNCONFIGURED 0ull
#define LOADER_RENDER_PHASE_INSTALL_PENDING 2ull
#define LOADER_RENDER_PHASE_INSTALLED 3ull
#define LOADER_RENDER_PHASE_RESTORED 5ull
#define LOADER_RENDER_PHASE_FAILED 6ull

#ifndef GTAV_RENDER_PHASE_READY_CONFIRMATIONS
#define GTAV_RENDER_PHASE_READY_CONFIRMATIONS 2u
#endif
#ifndef GTAV_RENDER_PHASE_READY_POLL_USEC
#define GTAV_RENDER_PHASE_READY_POLL_USEC 1000000ul
#endif
#ifndef GTAV_RENDER_PHASE_READY_TIMEOUT_SEC
#define GTAV_RENDER_PHASE_READY_TIMEOUT_SEC 0u
#endif

#if GTAV_RENDER_PHASE_READY_CONFIRMATIONS == 0
#error "GTAV_RENDER_PHASE_READY_CONFIRMATIONS must be positive"
#endif

#define GTAV_PHASE_READY_OK 0
#define GTAV_PHASE_READY_GAVE_UP (-1)
#define GTAV_PHASE_READY_TARGET_GONE (-2)
#define GTAV_PHASE_READY_STOP_REQUESTED (-3)

#if !GTAV_LOADER_UNIVERSAL &&                                                    \
    (!defined(GTAV_CYCLE_EPOCH_ADDR) || !defined(GTAV_CYCLE_RESET_ADDR) ||       \
     !defined(GTAV_CYCLE_PRODUCER_ADDR) || !defined(GTAV_CYCLE_CONSUMER_ADDR) || \
     !defined(GTAV_CYCLE_COUNT0_ADDR) || !defined(GTAV_CYCLE_COUNT1_ADDR) ||     \
     !defined(GTAV_CYCLE_TEXT_ADDR) || !defined(GTAV_CYCLE_COUNTER_ADDR))
#error "render-phase loader requires complete target-manifest cycle addresses"
#endif

enum {
  LOADER_CYCLE_CHANGED_DURING_READ = 1u,
  LOADER_CYCLE_INVALID_SELECTOR = 2u,
  LOADER_CYCLE_INVALID_COUNT = 4u,
  LOADER_CYCLE_TEXT_BUSY = 8u,
  LOADER_CYCLE_RESET_DIFFERS = 16u,
  LOADER_CYCLE_SELECTORS_EQUAL = 32u,
};

typedef struct LoaderRenderCycleSample {
  uint32_t epoch, reset_epoch, producer, consumer, count0, count1, text_mode, game_counter;
} LoaderRenderCycleSample;

typedef struct LoaderRenderPhaseState {
  uint64_t magic, abi, size, phase;
  uint64_t slot, object, original, wrapper;
  uint64_t services, installs, restores, wrapper_calls;
  uint64_t draw_attempts, draw_completed, duplicate_epochs, gate_rejections;
  uint64_t first_epoch, last_epoch, last_flags, last_object, error;
} LoaderRenderPhaseState;

typedef struct LoaderRenderPhaseInstall {
  uintptr_t state;
  uintptr_t object;
  uintptr_t slot;
  uintptr_t wrapper;
} LoaderRenderPhaseInstall;

static int loader_render_phase_read(void* context, uintptr_t address, void* output, size_t size) {
  const int pid = *(const int*)context;
  return gtav_proc_read(pid, address, output, size);
}

// Read exactly the same target-profile words that the in-process callback will use. A bad address
// is permanent for this exact build and must reject the profile before mapping the worker. Values
// may be transiently busy while GTA is loading, so only unreadable or structurally implausible
// words block preflight; the callback still applies the complete per-invocation gate.
static int loader_render_cycle_ready(int pid, LoaderRenderCycleSample* sample,
                                     uint32_t* flags_out) {
#if GTAV_LOADER_UNIVERSAL
  const uintptr_t* addresses = g_loader_profile->cycle_addresses;
#else
  static const uintptr_t addresses[] = {
      (uintptr_t)GTAV_CYCLE_EPOCH_ADDR,    (uintptr_t)GTAV_CYCLE_RESET_ADDR,
      (uintptr_t)GTAV_CYCLE_PRODUCER_ADDR, (uintptr_t)GTAV_CYCLE_CONSUMER_ADDR,
      (uintptr_t)GTAV_CYCLE_COUNT0_ADDR,   (uintptr_t)GTAV_CYCLE_COUNT1_ADDR,
      (uintptr_t)GTAV_CYCLE_TEXT_ADDR,     (uintptr_t)GTAV_CYCLE_COUNTER_ADDR,
  };
#endif
  LoaderRenderCycleSample before;
  uint32_t first[8] = {0};
  uint32_t second[8] = {0};
  uint32_t flags = 0;
  unsigned i;

  for (i = 0; i < 8u; ++i) {
    if (gtav_proc_read(pid, addresses[i], &first[i], sizeof(first[i])) != 0) {
      gtav_logf("render-phase-ready: unreadable cycle word[%u]=0x%lx; target profile rejected", i,
                (unsigned long)addresses[i]);
      return -1;
    }
  }
  memcpy(&before, first, sizeof(before));
  __atomic_signal_fence(__ATOMIC_SEQ_CST);
  for (i = 0; i < 8u; ++i) {
    if (gtav_proc_read(pid, addresses[i], &second[i], sizeof(second[i])) != 0) {
      gtav_logf("render-phase-ready: unreadable cycle word[%u]=0x%lx; target profile rejected", i,
                (unsigned long)addresses[i]);
      return -1;
    }
  }
  memcpy(sample, second, sizeof(*sample));
  if (memcmp(&before, sample, sizeof(before)) != 0) flags |= LOADER_CYCLE_CHANGED_DURING_READ;
  if (before.producer > 1 || before.consumer > 1 || sample->producer > 1 || sample->consumer > 1)
    flags |= LOADER_CYCLE_INVALID_SELECTOR;
  if (before.count0 > 500 || before.count1 > 500 || sample->count0 > 500 || sample->count1 > 500)
    flags |= LOADER_CYCLE_INVALID_COUNT;
  if (sample->text_mode) flags |= LOADER_CYCLE_TEXT_BUSY;
  if (sample->epoch != sample->reset_epoch) flags |= LOADER_CYCLE_RESET_DIFFERS;
  if (sample->producer == sample->consumer) flags |= LOADER_CYCLE_SELECTORS_EQUAL;
  *flags_out = flags;
  return flags & (LOADER_CYCLE_INVALID_SELECTOR | LOADER_CYCLE_INVALID_COUNT) ? 0 : 1;
}

// The player-ped anchor may become nonzero while a loading screen is still active. Do not reserve
// the cave region or map the worker until the target-pinned render task exists and remains stable.
// A missing task is ordinary loading state; a fingerprint mismatch is a permanent profile error.
static int wait_for_render_phase_ready(int pid, uint64_t expected_token) {
  const unsigned long timeout_us = (unsigned long)GTAV_RENDER_PHASE_READY_TIMEOUT_SEC * 1000000ul;
  unsigned long waited_us = 0;
  unsigned long next_log_us = 0;
  unsigned consecutive_ready = 0;
  uint32_t last_error = GTAV_RENDER_PHASE_DISCOVERY_OK;
  uint32_t last_cycle_flags = 0;

  gtav_logf("render-phase-ready: waiting for exact task (%u confirmations)",
            (unsigned)GTAV_RENDER_PHASE_READY_CONFIRMATIONS);
  for (;;) {
    GtavRenderPhaseDiscovery found;
    uint64_t current_token = gtav_proc_app_id(pid);
    int discovered;

    if (
#if GTAV_LOADER_UNIVERSAL
        !loader_instance_token_matches(pid, expected_token, "render readiness") ||
#endif
        (current_token != 0 && current_token != expected_token) ||
        (current_token == 0 && !loader_target_is_live(pid))) {
      gtav_logf("render-phase-ready: target instance changed/gone after %lus token=0x%llx->0x%llx",
                waited_us / 1000000ul, (unsigned long long)expected_token,
                (unsigned long long)current_token);
      return GTAV_PHASE_READY_TARGET_GONE;
    }

    memset(&found, 0, sizeof(found));
    discovered = loader_render_discover(loader_render_phase_read, &pid, &found);
    last_error = found.error;
    if (discovered == 0 && found.matches == 1u && found.object && found.slot) {
      LoaderRenderCycleSample cycle;
      int cycle_ready = loader_render_cycle_ready(pid, &cycle, &last_cycle_flags);
      if (cycle_ready < 0) return GTAV_PHASE_READY_GAVE_UP;
      if (cycle_ready > 0)
        ++consecutive_ready;
      else
        consecutive_ready = 0;
      if (consecutive_ready >= (unsigned)GTAV_RENDER_PHASE_READY_CONFIRMATIONS) {
        gtav_logf(
            "render-phase-ready: satisfied after %lus object=0x%lx slot=0x%lx groups=%u "
            "nodes=%u epoch=%u selectors=%u/%u counts=%u/%u cycle=0x%x",
            waited_us / 1000000ul, (unsigned long)found.object, (unsigned long)found.slot,
            found.groups, found.nodes, cycle.epoch, cycle.producer, cycle.consumer, cycle.count0,
            cycle.count1, last_cycle_flags);
        return GTAV_PHASE_READY_OK;
      }
    } else {
      consecutive_ready = 0;
      if (found.error == GTAV_RENDER_PHASE_DISCOVERY_ERROR_FINGERPRINT) {
        gtav_logf(
            "render-phase-ready: pinned code/vtable fingerprint mismatch; not mapping worker");
        return GTAV_PHASE_READY_GAVE_UP;
      }
    }

    if (waited_us >= next_log_us) {
      gtav_logf(
          "render-phase-ready: not yet (waited %lus err=%u matches=%u groups=%u nodes=%u "
          "cycle=0x%x streak=%u/%u)",
          waited_us / 1000000ul, last_error, found.matches, found.groups, found.nodes,
          last_cycle_flags, consecutive_ready, (unsigned)GTAV_RENDER_PHASE_READY_CONFIRMATIONS);
      next_log_us = waited_us + 30000000ul;
    }
    if (timeout_us != 0 && waited_us >= timeout_us) {
      gtav_logf("render-phase-ready: timed out after %lus (last err=%u); not mapping worker",
                waited_us / 1000000ul, last_error);
      return GTAV_PHASE_READY_GAVE_UP;
    }
#if GTAV_PAYLOAD_PERSISTENT
    if (daemon_wait_interruptible(GTAV_RENDER_PHASE_READY_POLL_USEC) != 0) {
      gtav_logf("render-phase-ready: stop requested while waiting for pid=%d", pid);
      return GTAV_PHASE_READY_STOP_REQUESTED;
    }
#else
    usleep((useconds_t)GTAV_RENDER_PHASE_READY_POLL_USEC);
#endif
    waited_us += GTAV_RENDER_PHASE_READY_POLL_USEC;
  }
}

static int prepare_render_phase(int pid, uint64_t expected_token, const GtavBuildPin* pin,
                                uintptr_t base, const uint8_t* elf, size_t elf_len,
                                size_t image_size, LoaderRenderPhaseInstall* install) {
  GtavRenderPhaseDiscovery first, second;
  LoaderRenderPhaseState state, check;
  uint64_t state_off = 0, wrapper_off = 0;
  uint64_t phase = LOADER_RENDER_PHASE_INSTALL_PENDING;
  uint8_t object[40];
  memset(install, 0, sizeof(*install));
  if (!pin ||
#if GTAV_LOADER_UNIVERSAL
      !g_loader_profile || pin != &g_loader_profile->pin ||
#else
      strcmp(pin->target_id, GTAV_LOADER_EXPECT_TARGET_ID) != 0 ||
#endif
      !loader_instance_token_matches(pid, expected_token, "render phase discovery")) {
    gtav_logf("render-phase: build/instance prerequisite failed");
    return -1;
  }
  if (loader_render_discover(loader_render_phase_read, &pid, &first) != 0 ||
      loader_render_discover(loader_render_phase_read, &pid, &second) != 0 ||
      first.object != second.object || first.slot != second.slot || first.groups != second.groups ||
      first.nodes != second.nodes || first.matches != 1u || second.matches != 1u) {
    gtav_logf(
        "render-phase: exact task discovery failed/changed (first err=%u matches=%u, second "
        "err=%u matches=%u)",
        first.error, first.matches, second.error, second.matches);
    return -1;
  }
  if (gtav_elf_symbol_value(elf, elf_len, "gtav_render_phase_state", &state_off) != 0 ||
      gtav_elf_symbol_value(elf, elf_len, "gtav_render_phase_wrapper", &wrapper_off) != 0 ||
      image_size < sizeof(state) || state_off > image_size - sizeof(state) ||
      wrapper_off >= image_size) {
    gtav_logf("render-phase: worker lacks bounded phase symbols");
    return -1;
  }
  install->state = base + (uintptr_t)state_off;
  install->object = first.object;
  install->slot = first.slot;
  install->wrapper = base + (uintptr_t)wrapper_off;
  if (gtav_proc_read(pid, install->state, &state, sizeof(state)) != 0 ||
      gtav_proc_read(pid, install->object, object, sizeof(object)) != 0) {
    gtav_logf("render-phase: state/object read failed: %s", gtav_proc_last_error());
    return -1;
  }
  uint64_t object_vtable = 0, object_original = 0;
  uint32_t object_task = 0;
  memcpy(&object_vtable, object, sizeof(object_vtable));
  memcpy(&object_task, object + 16, sizeof(object_task));
  memcpy(&object_original, object + 32, sizeof(object_original));
  if (state.magic != LOADER_RENDER_PHASE_MAGIC || state.abi != 1u || state.size != sizeof(state) ||
      state.phase != LOADER_RENDER_PHASE_UNCONFIGURED || state.slot || state.object ||
      state.original != GTAV_RENDER_PHASE_DISCOVERY_ORIGINAL || state.wrapper != install->wrapper ||
      state.error || object_vtable != GTAV_RENDER_PHASE_DISCOVERY_LEAF_VTABLE ||
      object_task != GTAV_RENDER_PHASE_DISCOVERY_TASK_ID ||
      object_original != GTAV_RENDER_PHASE_DISCOVERY_ORIGINAL) {
    gtav_logf("render-phase: pristine worker/live object identity failed");
    return -1;
  }
  if (!loader_instance_token_matches(pid, expected_token, "render phase configuration") ||
      gtav_proc_write(pid, install->state + offsetof(LoaderRenderPhaseState, slot), &install->slot,
                      sizeof(install->slot)) != 0 ||
      gtav_proc_write(pid, install->state + offsetof(LoaderRenderPhaseState, object),
                      &install->object, sizeof(install->object)) != 0 ||
      gtav_proc_write(pid, install->state + offsetof(LoaderRenderPhaseState, phase), &phase,
                      sizeof(phase)) != 0 ||
      gtav_proc_read(pid, install->state, &check, sizeof(check)) != 0 ||
      check.phase != LOADER_RENDER_PHASE_INSTALL_PENDING || check.slot != install->slot ||
      check.object != install->object || check.wrapper != install->wrapper || check.error) {
    gtav_logf("render-phase: worker configuration write/readback failed: %s",
              gtav_proc_last_error());
    return -1;
  }
  gtav_logf("render-phase: armed unique group-2 object=0x%lx slot=0x%lx wrapper=0x%lx",
            (unsigned long)install->object, (unsigned long)install->slot,
            (unsigned long)install->wrapper);
  return 0;
}

static int verify_render_phase(int pid, uint64_t expected_token,
                               const LoaderRenderPhaseInstall* install) {
  LoaderRenderPhaseState state;
  uint64_t slot = 0;
  uint32_t waited_ms;
  for (waited_ms = 0; waited_ms <= 3000u; waited_ms += 100u) {
    memset(&state, 0, sizeof(state));
    if (!loader_instance_token_matches(pid, expected_token, "render phase verification") ||
        gtav_proc_read(pid, install->state, &state, sizeof(state)) != 0 ||
        gtav_proc_read(pid, install->slot, &slot, sizeof(slot)) != 0) {
      gtav_logf("render-phase: installation verification read failed after %ums: %s", waited_ms,
                gtav_proc_last_error());
      return -1;
    }
    if (state.magic != LOADER_RENDER_PHASE_MAGIC || state.abi != 1u ||
        state.size != sizeof(state) || state.slot != install->slot ||
        state.object != install->object || state.original != GTAV_RENDER_PHASE_DISCOVERY_ORIGINAL ||
        state.wrapper != install->wrapper ||
        (slot != GTAV_RENDER_PHASE_DISCOVERY_ORIGINAL && slot != install->wrapper)) {
      gtav_logf(
          "render-phase: installation contract changed (phase=%llu installs=%llu error=%llu "
          "slot=0x%llx expected=0x%lx)",
          (unsigned long long)state.phase, (unsigned long long)state.installs,
          (unsigned long long)state.error, (unsigned long long)slot,
          (unsigned long)install->wrapper);
      return -1;
    }
    if (state.phase == LOADER_RENDER_PHASE_INSTALLED && state.installs == 1u && !state.error &&
        slot == install->wrapper) {
      gtav_logf("render-phase: installed and verified slot=0x%lx services=%llu after %ums",
                (unsigned long)install->slot, (unsigned long long)state.services, waited_ms);
      return 0;
    }
    if (state.phase == LOADER_RENDER_PHASE_FAILED || state.error ||
        state.phase != LOADER_RENDER_PHASE_INSTALL_PENDING || state.installs > 1u) {
      break;
    }
#if GTAV_PAYLOAD_PERSISTENT
    // The broker is already committed. Keep lifecycle ownership alive while allowing the next
    // frame-hook service to perform the worker's in-process CAS; a daemon-stop is handled after
    // run_inject returns and must not strand this installation mid-handshake.
    daemon_lock_refresh();
#endif
    if (waited_ms < 3000u) usleep(100000);
  }
  {
    gtav_logf(
        "render-phase: installation verification failed after %ums (phase=%llu installs=%llu "
        "error=%llu slot=0x%llx expected=0x%lx)",
        waited_ms > 3000u ? 3000u : waited_ms, (unsigned long long)state.phase,
        (unsigned long long)state.installs, (unsigned long long)state.error,
        (unsigned long long)slot, (unsigned long)install->wrapper);
    return -1;
  }
}
#endif
