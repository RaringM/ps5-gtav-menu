// Included by main.c; keeps the loader in one translation unit.

#if GTAV_MENU_PAYLOAD_INJECT
static int load_worker_elf(uint8_t** out, long* len_out) {
  uint8_t* buf = NULL;
  long len = 0;
#if GTAV_MENU_EMBEDDED_WORKER
#if GTAV_LOADER_UNIVERSAL
  if (!g_loader_profile) return -1;
  const uint8_t* embedded_start = g_loader_profile->worker_start;
  size_t embedded_len = (size_t)(g_loader_profile->worker_end - embedded_start);
#else
  const uint8_t* embedded_start = gtav_embedded_worker_start;
  size_t embedded_len = (size_t)(gtav_embedded_worker_end - embedded_start);
#endif
  if (embedded_len == 0 || embedded_len > LONG_MAX) {
    gtav_logf("worker: embedded ELF has invalid size %llu", (unsigned long long)embedded_len);
    return -1;
  }
  len = (long)embedded_len;
  buf = (uint8_t*)malloc(embedded_len);
  if (buf == NULL) {
    gtav_logf("worker: cannot allocate %ld bytes for embedded ELF", len);
    return -1;
  }
  memcpy(buf, embedded_start, embedded_len);
#else
  const char* path = GTAV_MENU_INJECT_ELF_PATH;
  FILE* file = fopen(path, "rb");
  if (file == NULL) {
    gtav_logf("worker: cannot open %s", path);
    return -1;
  }
  if (fseek(file, 0, SEEK_END) != 0 || (len = ftell(file)) <= 0 || fseek(file, 0, SEEK_SET) != 0 ||
      (buf = (uint8_t*)malloc((size_t)len)) == NULL ||
      fread(buf, 1, (size_t)len, file) != (size_t)len) {
    gtav_logf("worker: read failed for %s (len=%ld)", path, len);
    fclose(file);
    free(buf);
    return -1;
  }
  fclose(file);
#endif
  *out = buf;
  *len_out = len;
  return 0;
}

#if GTAV_LOADER_CAVE_BOOTSTRAP
// The bootstrap's region comes back from mmap as RW, so the loader makes it executable before the
// worker image goes in. W^X stops the game doing this to itself, but kernel_set_vmem_protection
// writes the vm_map entry directly and does not go through vm_map_protect.
static int cave_region_make_rwx(int pid, uint64_t base, uint64_t size) {
  // Retried, not fire-and-forget: this exact call failed once with errno=14 (EFAULT) on a freshly
  // mmap'd region in an otherwise healthy inject, aborting the whole injection. Protection changes
  // are transiently unreliable on this firmware, which is why the bootstrap's own protects have
  // always retried; this one was the odd path out.
  if (gtav_cave_protect_retry(pid, (uintptr_t)base, (size_t)size,
                              GTAV_PROC_PROT_READ | GTAV_PROC_PROT_WRITE | GTAV_PROC_PROT_EXEC,
                              "cave region->rwx") != 0) {
    gtav_logf("cave: could not make 0x%llx RWX: %s", (unsigned long long)base,
              gtav_proc_last_error());
    return -1;
  }
  return 0;
}
#endif

#include "render_phase.inc"

// `preallocated`/`reserved` describe memory the caller already owns in the target -- the cave
// bootstrap's mapping on the ptrace-free lane. 0 allocates as before.
#if GTAV_LOADER_CAVE_INJECT
// Obtain the worker's memory from inside the game, once per injection. The mapping belongs to the
// game process, not to the loader, so the persistent daemon has to re-acquire it for every instance
// it serves -- there is nothing to carry across a relaunch.
static int cave_acquire_region(int pid, const GtavBuildPin* pin, uint64_t* base_out,
                               uint64_t* reserved_out) {
  GtavCaveBootstrapResult cave;
  *base_out = 0;
  *reserved_out = 0;
#if GTAV_LOADER_UNIVERSAL
  if (!g_loader_profile || pin != &g_loader_profile->pin ||
      !loader_instance_token_matches(pid, g_loader_profile_token, "cave acquisition"))
    return -1;
#if GTAV_PAYLOAD_PERSISTENT
  if (daemon_should_stop()) return -1;
#endif
  if (g_loader_code_locked) return locked_acquire_region(pid, base_out, reserved_out);
#endif
  if (gtav_cave_bootstrap_probe(pid, pin, (uint64_t)(GTAV_LOADER_CAVE_ADDR),
                                (uint32_t)(GTAV_LOADER_CAVE_ALLOC),
                                (uint32_t)(GTAV_LOADER_CAVE_TIMEOUT_MS), &cave) != 0) {
    gtav_logf("cave: bootstrap FAILED (ran=%d alloc=0x%llx restored=%d); not injecting",
              cave.stub_ran, (unsigned long long)cave.allocation, cave.restored);
    return -1;
  }
  *base_out = cave.allocation;
  *reserved_out = (uint64_t)(GTAV_LOADER_CAVE_ALLOC);
  gtav_logf("cave: 0x%llx (%llu bytes) acquired with no ptrace; mapping the worker into it",
            (unsigned long long)*base_out, (unsigned long long)*reserved_out);
  return 0;
}
#endif

static int run_inject(int pid, uint64_t expected_token, const GtavBuildPin* pin,
                      uint64_t preallocated, uint64_t reserved, uint64_t* quarantine_token_out,
                      LoaderResidentInstall* resident_out) {
  GtavElfInjectResult res;
  LoaderResidentInstall resident;
  uint8_t* buf = NULL;
  long len = 0;
  int rc;
#if GTAV_LOADER_CAVE_INJECT
  uint64_t self_start_rc_off = 0, self_start_authorized_off = 0;
#endif
#if GTAV_LOADER_INSTALL_RENDER_PHASE
  LoaderRenderPhaseInstall render_phase_install;
#endif

  memset(&resident, 0, sizeof(resident));
  if (resident_out != NULL) memset(resident_out, 0, sizeof(*resident_out));
#if GTAV_PAYLOAD_INJECT_GUARD
  uint64_t lock_token = 0;
#endif

  if (quarantine_token_out != NULL) {
    *quarantine_token_out = expected_token;
  }

#if GTAV_PAYLOAD_PERSISTENT
  if (daemon_should_stop()) {
    gtav_logf("inject: stop requested before target transaction; aborting");
    return -1;
  }
#endif

  if (!loader_instance_token_matches(pid, expected_token, "inject start")) {
    return -1;
  }

#if GTAV_LOADER_VERIFY_VERSION
  // The running build was already bound to a build pin by bind_build(). The production cave lane
  // reached this point without changing target credentials or filesystem roots. `pin` is never
  // NULL on the supported-inject path, and the frame-hook contract is enforced against it.
#endif

  if (load_worker_elf(&buf, &len) != 0) {
    return -1;
  }
  gtav_logf("inject: loaded %s worker (%ld bytes); mapping into pid=%d",
            GTAV_MENU_EMBEDDED_WORKER ? "embedded" : "staged", len, pid);

#if GTAV_LOADER_CAVE_INJECT
  // A cave injection has no loader-side thread starter. Validate the exact worker bytes before the
  // claim, remote mapping, render-phase preparation or broker commit, so a profile mismatch cannot
  // leave even a pass-through partial install. The post-broker read below remains the outcome
  // check.
  {
    if (gtav_elf_symbol_value(buf, (size_t)len, "gtav_frame_hook_self_start_rc",
                              &self_start_rc_off) != 0) {
      gtav_logf(
          "inject: cave worker lacks gtav_frame_hook_self_start_rc; refusing before target "
          "transaction");
      free(buf);
      return -1;
    }
    if (gtav_elf_symbol_value(buf, (size_t)len, "gtav_frame_hook_self_start_authorized",
                              &self_start_authorized_off) != 0) {
      gtav_logf(
          "inject: cave worker lacks self-start authorization gate; refusing before target "
          "transaction");
      free(buf);
      return -1;
    }
  }
#endif

#if GTAV_PAYLOAD_INJECT_GUARD
  {
    int claim_rc = claim_inject(pid, expected_token, &lock_token);
    if (claim_rc == GTAV_INJECT_CLAIM_BUSY) {
      gtav_logf("inject: another transaction is still preparing pid=%d; reporting BUSY", pid);
      free(buf);
      return GTAV_INJECT_BUSY;
    }
    if (claim_rc == GTAV_INJECT_CLAIM_ALREADY) {
      gtav_logf(
          "inject: worker lock already held in pid=%d; health was not reconciled, refusing success",
          pid);
      free(buf);
      return GTAV_INJECT_ALREADY_LOADED;
    }
    if (claim_rc != GTAV_INJECT_CLAIMED) {
      gtav_logf("inject: failed to claim worker lock for pid=%d", pid);
      free(buf);
      return -1;
    }
  }
#endif

#if GTAV_PAYLOAD_PERSISTENT
  if (daemon_should_stop()) {
    gtav_logf("inject: stop requested before worker mapping; aborting");
#if GTAV_PAYLOAD_INJECT_GUARD
    release_inject_if_owned(pid, expected_token, lock_token);
    release_claim_guard(pid);
#endif
    free(buf);
    return -1;
  }
#endif

  if (!loader_instance_token_matches(pid, expected_token, "worker map")) {
#if GTAV_PAYLOAD_INJECT_GUARD
    release_inject_if_owned(pid, expected_token, lock_token);
    release_claim_guard(pid);
#endif
    free(buf);
    return -1;
  }

  if (preallocated != 0) {
    // Ptrace-free lane: the memory already exists and its pages are resident (the bootstrap stub
    // faulted every one of them in), which is what the kernel write path needs. Nothing here
    // allocates, so there is no ambiguous allocation to quarantine on failure either.
#if GTAV_LOADER_UNIVERSAL
    // Shared memory is written through the loader's own mapping; its code is opened after
    // relocation.
    rc = g_loader_code_locked ? 0 : cave_region_make_rwx(pid, preallocated, reserved);
#else
    rc = cave_region_make_rwx(pid, preallocated, reserved);
#endif
    if (rc == 0) {
      rc = gtav_elf_map_and_relocate_at(pid, buf, (size_t)len, expected_token,
                                        (uintptr_t)preallocated, reserved, &res);
    } else {
      memset(&res, 0, sizeof(res));
      res.status = -1;
      snprintf(res.error, sizeof(res.error), "cave region 0x%llx could not be made RWX",
               (unsigned long long)preallocated);
    }
  } else {
    rc = gtav_elf_map_and_relocate(pid, buf, (size_t)len, expected_token, &res);
  }
  {
    uint64_t post_token = gtav_proc_app_id(pid);
    if (post_token == 0 || post_token != expected_token) {
      if (quarantine_token_out != NULL) {
        *quarantine_token_out = post_token;
      }
      gtav_logf(
          "inject: instance changed/unknown during ELF map pid=%d token=0x%llx->0x%llx "
          "base=0x%lx allocation_may_exist=%u",
          pid, (unsigned long long)expected_token, (unsigned long long)post_token,
          (unsigned long)res.base, res.allocation_may_exist);
      if (res.allocation_may_exist != 0) {
#if GTAV_PAYLOAD_INJECT_GUARD
        release_claim_guard_if_protected(pid, lock_token);
#endif
        free(buf);
        return GTAV_INJECT_PARTIAL_MAP_FAILED;
      }
#if GTAV_PAYLOAD_INJECT_GUARD
      release_inject_if_owned(pid, expected_token, lock_token);
      release_claim_guard(pid);
#endif
      free(buf);
      return -1;
    }
  }
  if (rc != 0) {
    gtav_logf("inject: map/relocate FAILED (stage %d): %s", res.status, res.error);
    if (res.allocation_may_exist != 0) {
      gtav_logf("inject: remote allocation may remain (base=0x%lx observed=%s); retaining lock",
                (unsigned long)res.base, res.base != 0 ? "yes" : "no");
#if GTAV_PAYLOAD_INJECT_GUARD
      release_claim_guard_if_protected(pid, lock_token);
#endif
      free(buf);
      return GTAV_INJECT_PARTIAL_MAP_FAILED;
    }
#if GTAV_PAYLOAD_INJECT_GUARD
    release_inject_if_owned(pid, expected_token, lock_token);
    release_claim_guard(pid);
#endif
    free(buf);
    return -1;
  }
  gtav_logf("inject: mapped base=0x%lx relocs=%u imports=%u", (unsigned long)res.base,
            res.relocs_applied, res.imports_resolved);

#if GTAV_LOADER_CAVE_INJECT
  // Reject malformed/default-armed workers before any live hook write. Resolving the symbol alone
  // is insufficient: both control words must be bounded by this exact mapped image and untouched.
  {
    uint32_t authorized = 1u, self_rc = 0u;
    if (res.image_size < sizeof(uint32_t) ||
        self_start_authorized_off > (uint64_t)(res.image_size - sizeof(uint32_t)) ||
        self_start_rc_off > (uint64_t)(res.image_size - sizeof(uint32_t)) ||
        gtav_proc_read(pid, res.base + (uintptr_t)self_start_authorized_off, &authorized,
                       sizeof(authorized)) != 0 ||
        gtav_proc_read(pid, res.base + (uintptr_t)self_start_rc_off, &self_rc, sizeof(self_rc)) !=
            0 ||
        authorized != 0u || self_rc != UINT32_MAX) {
      gtav_logf(
          "inject: cave worker self-start gate is not bounded and disarmed; retaining "
          "partial map");
#if GTAV_PAYLOAD_INJECT_GUARD
      release_claim_guard_if_protected(pid, lock_token);
#endif
      free(buf);
      return GTAV_INJECT_PARTIAL_MAP_FAILED;
    }
  }
#endif

#if GTAV_PAYLOAD_PERSISTENT && GTAV_MENU_INSTALL_PATCH_BROKER
  // A persistent production install is accepted only if the daemon can later address every block
  // needed for exact retirement. Resolve them from the exact ELF bytes that were just mapped, not
  // from a mutable host-side artifact.
  {
    uint64_t broker_off = 0, mailbox_off = 0, status_off = 0;
    if (gtav_elf_symbol_value(buf, (size_t)len, "gtav_patch_broker_state", &broker_off) != 0 ||
        gtav_elf_symbol_value(buf, (size_t)len, "gtav_menu_command_mailbox", &mailbox_off) != 0 ||
        gtav_elf_symbol_value(buf, (size_t)len, "gtav_menu_status", &status_off) != 0 ||
        res.image_size < sizeof(GtavPatchBrokerState) ||
        res.image_size < sizeof(GtavMenuCommandMailbox) ||
        res.image_size < sizeof(GtavMenuStatus) ||
        broker_off > (uint64_t)(res.image_size - sizeof(GtavPatchBrokerState)) ||
        mailbox_off > (uint64_t)(res.image_size - sizeof(GtavMenuCommandMailbox)) ||
        status_off > (uint64_t)(res.image_size - sizeof(GtavMenuStatus))) {
      gtav_logf("inject: persistent worker lacks bounded lifecycle symbols; retaining partial map");
#if GTAV_PAYLOAD_INJECT_GUARD
      release_claim_guard_if_protected(pid, lock_token);
#endif
      free(buf);
      return GTAV_INJECT_PARTIAL_MAP_FAILED;
    }
    resident.pid = pid;
    resident.token = expected_token;
    resident.pin = pin;
#if GTAV_LOADER_UNIVERSAL
    resident.profile = g_loader_profile;
#endif
    resident.base = res.base;
    resident.image_size = res.image_size;
    resident.broker = res.base + (uintptr_t)broker_off;
    resident.mailbox = res.base + (uintptr_t)mailbox_off;
    resident.status = res.base + (uintptr_t)status_off;
  }
#endif

  // Publish the worker's control blocks as ABSOLUTE addresses. The host tooling used to recompute
  // these from `base` plus offsets read out of its LOCAL copy of the worker ELF, which is wrong
  // whenever that copy is not byte-identical to the staged one: a rebuild with different flags can
  // produce the same file SIZE with symbols 0x4000 apart, so the size check cannot catch it and the
  // host reads the wrong memory and reports a healthy worker as missing. The loader already knows
  // the answers, so it states them.
  {
    static const char* const kBlocks[] = {"gtav_menu_status", "gtav_menu_command_mailbox",
                                          "gtav_menu_log_ring"};
    static const char* const kNames[] = {"status", "mailbox", "logring"};
    char line[192];
    size_t used = 0;
    unsigned i;
    line[0] = '\0';
    for (i = 0; i < sizeof(kBlocks) / sizeof(kBlocks[0]); ++i) {
      uint64_t off = 0;
      int n;
      if (gtav_elf_symbol_value(buf, (size_t)len, kBlocks[i], &off) != 0) {
        continue;
      }
      n = snprintf(line + used, sizeof(line) - used, "%s%s=0x%llx", used ? " " : "", kNames[i],
                   (unsigned long long)(res.base + off));
      if (n <= 0 || (size_t)n >= sizeof(line) - used) {
        break;
      }
      used += (size_t)n;
    }
    if (used != 0) {
      gtav_logf("inject: blocks %s", line);
    }
  }

#if GTAV_LOADER_INSTALL_RENDER_PHASE
  // Configure only worker-owned data here. The live callback slot remains untouched until the
  // existing frame hook fires in-process and render_phase_service performs its exact CAS.
  if (prepare_render_phase(pid, expected_token, pin, res.base, buf, (size_t)len, res.image_size,
                           &render_phase_install) != 0) {
    gtav_logf("render-phase: refusing broker commit because phase preparation failed");
#if GTAV_PAYLOAD_INJECT_GUARD
    release_claim_guard_if_protected(pid, lock_token);
#endif
    free(buf);
    return GTAV_INJECT_PARTIAL_MAP_FAILED;
  }
#if GTAV_PAYLOAD_PERSISTENT
  resident.render_phase_state = render_phase_install.state;
  resident.render_phase_slot = render_phase_install.slot;
  resident.render_phase_wrapper = render_phase_install.wrapper;
#endif
#endif

#if GTAV_MENU_INSTALL_PATCH_BROKER
  // Broker-first: commit the frame-hook jump before any worker thread exists. A mismatch
  // here refuses with nothing resident, so a stale worker binary can never crash a relaunched
  // process of a different game version.
  int hooked;
#if GTAV_LOADER_UNIVERSAL
  if (g_loader_code_locked)
    hooked = locked_install_hook(pid, expected_token, res.base, buf, (size_t)len, res.image_size,
                                 &resident);
  else
#endif
    hooked = run_install_broker(pid, expected_token, pin, res.base, buf, (size_t)len,
                                res.image_size, 1 /* worker_free */);
  if (hooked != 0) {
    gtav_logf(
        "broker: frame-hook install failed before worker start; no resident worker to retire; "
        "injection is partial and will not report success");
    if (quarantine_token_out != NULL) {
      *quarantine_token_out = gtav_proc_app_id(pid);
    }
#if GTAV_PAYLOAD_INJECT_GUARD
    release_claim_guard_if_protected(pid, lock_token);
#endif
    free(buf);
    return GTAV_INJECT_PARTIAL_BROKER_FAILED;
  }
#endif

#if GTAV_LOADER_CAVE_INJECT
  // The broker is fully verified while self-start remains disarmed. Retain the lifecycle handles
  // before authorizing the first hook fire to start a worker; no failure below may roll back a
  // potentially running worker's hook or discard its owner.
  rc = -1;
  // Read the actual pthread_create outcome rather than inferring it from ticks:
  // 0xffffffff means the hook never reached the self-start at all, which is a different failure
  // from pthread_create refusing.
  if (authorize_worker_self_start(pid, expected_token,
                                  res.base + (uintptr_t)self_start_authorized_off, &resident,
                                  resident_out) == 0) {
    gtav_logf("inject: worker self-start authorized from the frame hook (no ptrace thread start)");
    {
      uint32_t self_rc = 0xFFFFFFFFu;
      uint32_t waited_ms;
      for (waited_ms = 0; waited_ms < 3000u; waited_ms += 100u) {
        usleep(100000);
        if (gtav_proc_read(pid, res.base + (uintptr_t)self_start_rc_off, &self_rc,
                           sizeof(self_rc)) != 0) {
          break;
        }
        if (self_rc != 0xFFFFFFFFu) {
          break;
        }
      }
      if (self_rc == 0) {
        rc = 0;
        gtav_logf("inject: self-start OK after %ums (pthread_create on the game thread)",
                  waited_ms);
      } else if (self_rc == 0xFFFFFFFFu) {
        gtav_logf("inject: self-start NEVER RAN after %ums -- the hook is not reaching the worker",
                  waited_ms);
      } else {
        gtav_logf("inject: self-start FAILED rc=%u after %ums", self_rc, waited_ms);
      }
    }
  }
#endif
  {
    uint64_t post_token = gtav_proc_app_id(pid);
    if (post_token == 0 || post_token != expected_token) {
      if (quarantine_token_out != NULL) {
        *quarantine_token_out = post_token;
      }
      gtav_logf(
          "inject: instance changed/unknown before worker thread start pid=%d token=0x%llx->0x%llx",
          pid, (unsigned long long)expected_token, (unsigned long long)post_token);
      if (res.allocation_may_exist != 0) {
#if GTAV_PAYLOAD_INJECT_GUARD
        release_claim_guard_if_protected(pid, lock_token);
#endif
        free(buf);
        return GTAV_INJECT_PARTIAL_MAP_FAILED;
      }
#if GTAV_PAYLOAD_INJECT_GUARD
      release_inject_if_owned(pid, expected_token, lock_token);
      release_claim_guard(pid);
#endif
      free(buf);
      return -1;
    }
  }
  if (rc != 0) {
    gtav_logf("inject: start worker thread FAILED (stage %d): %s", res.status, res.error);
    // The broker jump is committed and the worker may already have started. Its gateway was
    // pre-loaded and persistent lifecycle ownership was retained before authorization. Quarantine
    // this instance; if no readable worker ever appears, cleanup requires normal game exit.
    if (quarantine_token_out != NULL) {
      *quarantine_token_out = gtav_proc_app_id(pid);
    }
#if GTAV_PAYLOAD_INJECT_GUARD
    release_claim_guard_if_protected(pid, lock_token);
#endif
    free(buf);
    return GTAV_INJECT_PARTIAL_BROKER_FAILED;
  }
#if GTAV_PAYLOAD_PERSISTENT && GTAV_MENU_INSTALL_PATCH_BROKER
  // From this point the worker can service STOP and exact restoration. Publish the handles before
  // later certification/probes so a partial result cannot leave a live frame hook ownerless.
  resident.valid = 1;
  if (resident_out != NULL) *resident_out = resident;
#endif
#if GTAV_LOADER_INSTALL_RENDER_PHASE
  if (verify_render_phase(pid, expected_token, &render_phase_install) != 0) {
    gtav_logf("render-phase: worker is resident but the default renderer was not certified live");
    if (quarantine_token_out != NULL) *quarantine_token_out = gtav_proc_app_id(pid);
#if GTAV_PAYLOAD_INJECT_GUARD
    release_claim_guard_if_protected(pid, lock_token);
#endif
    free(buf);
    return GTAV_INJECT_PARTIAL_BROKER_FAILED;
  }
#endif
#if GTAV_LOADER_CAVE_INJECT
  // No thread was started here, so res.entry/res.tid are 0 and printing them reads like a failure.
  gtav_logf("inject: worker mapped at base=0x%lx; its thread is its own", (unsigned long)res.base);
#endif

  // Diagnostic readback of gtav_menu_status (layout from abi.h):
  //   magic@0 (u64): present => the image mapped.
  //   state@16 (u32): nonzero => the worker thread executed past its early setup.
  //   ticks@24 (u64): climbs every worker loop => the menu loop is alive.
  // Reading twice ~1s apart separates "didn't map" / "crashed early" / "running".
  {
    uint64_t stval = 0;
    if (gtav_elf_symbol_value(buf, (size_t)len, "gtav_menu_status", &stval) == 0) {
      uint8_t a[32];
      uint8_t b[32];
      uintptr_t addr = res.base + stval;
      uint64_t magic = 0, ticks0 = 0, ticks1 = 0;
      uint32_t state = 0;
      memset(a, 0, sizeof(a));
      memset(b, 0, sizeof(b));
      if (!loader_instance_token_matches(pid, expected_token, "worker probe initial")) {
        if (quarantine_token_out != NULL) {
          *quarantine_token_out = gtav_proc_app_id(pid);
        }
#if GTAV_PAYLOAD_INJECT_GUARD
        release_claim_guard_if_protected(pid, lock_token);
#endif
        free(buf);
        return GTAV_INJECT_PARTIAL_MAP_FAILED;
      }
      gtav_proc_read(pid, addr, a, sizeof(a));
#if GTAV_PAYLOAD_PERSISTENT
      // The broker is committed and the worker is running. A daemon-stop arriving here must wait
      // until run_inject publishes the resident retirement handles; treating cancellation as a
      // partial install would abandon a live .text jump with no exact-restoration authority.
      daemon_lock_refresh();
      usleep(1000000);
#else
      usleep(1000000);
#endif
      if (!loader_instance_token_matches(pid, expected_token, "worker probe final")) {
        if (quarantine_token_out != NULL) {
          *quarantine_token_out = gtav_proc_app_id(pid);
        }
#if GTAV_PAYLOAD_INJECT_GUARD
        release_claim_guard_if_protected(pid, lock_token);
#endif
        free(buf);
        return GTAV_INJECT_PARTIAL_MAP_FAILED;
      }
      gtav_proc_read(pid, addr, b, sizeof(b));
      memcpy(&magic, a, sizeof(magic));
      memcpy(&state, a + 16, sizeof(state));
      memcpy(&ticks0, a + 24, sizeof(ticks0));
      memcpy(&ticks1, b + 24, sizeof(ticks1));
      gtav_logf("inject: probe@0x%lx magic=0x%llx state=%u ticks=%llu->%llu", (unsigned long)addr,
                (unsigned long long)magic, state, (unsigned long long)ticks0,
                (unsigned long long)ticks1);
    } else {
      gtav_logf("inject: probe symbol gtav_menu_status not found");
    }
  }

  free(buf);

#if GTAV_PAYLOAD_INJECT_GUARD
  // Publish a reclaimable process-start record only after every mapping/broker/module stage
  // completed and both the app id and process-start token still identify the launch we claimed.
  // Until this exact point the lock remains QUARANTINED, so a partial map can never be retried
  // merely because the pid was recycled.
  {
    uint64_t final_token = gtav_proc_app_id(pid);
    uint64_t final_lock_token = 0;
    if (quarantine_token_out != NULL) {
      *quarantine_token_out = final_token;
    }
    if (final_token == 0 || final_token != expected_token) {
      gtav_logf(
          "inject: instance changed/unknown before lock finalization pid=%d token=0x%llx->0x%llx; "
          "retaining quarantine",
          pid, (unsigned long long)expected_token, (unsigned long long)final_token);
      release_claim_guard_if_protected(pid, lock_token);
      return GTAV_INJECT_PARTIAL_MAP_FAILED;
    }
    if (read_bound_process_start_token(pid, expected_token, "lock finalization",
                                       &final_lock_token) != 0 ||
        final_lock_token != lock_token) {
      gtav_logf(
          "inject: process-start identity changed/unknown before lock finalization "
          "pid=%d start=0x%llx->0x%llx; retaining quarantine",
          pid, (unsigned long long)lock_token, (unsigned long long)final_lock_token);
      release_claim_guard_if_protected(pid, lock_token);
      return GTAV_INJECT_PARTIAL_MAP_FAILED;
    }
    if (gtav_inject_lock_finalize(pid, lock_token) != 0) {
      // The installed worker is healthy; only lifecycle re-arm is degraded. The transaction state
      // remains fail-closed (or finalization landed but readback failed), so never claim that a
      // later loader may safely stack another image.
      gtav_logf(
          "inject: worker installed but lock finalization was not verified; retaining quarantine");
    }
    release_claim_guard_if_protected(pid, lock_token);
  }
#else
  if (!loader_instance_token_matches(pid, expected_token, "inject complete")) {
    if (quarantine_token_out != NULL) {
      *quarantine_token_out = gtav_proc_app_id(pid);
    }
    return GTAV_INJECT_PARTIAL_MAP_FAILED;
  }
#endif

  resident.valid = 1;
  if (resident_out != NULL) *resident_out = resident;
  return 0;
}
#endif
