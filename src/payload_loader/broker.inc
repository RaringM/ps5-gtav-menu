// Included by main.c; keeps the loader in one translation unit.

#if GTAV_MENU_PAYLOAD_INJECT && GTAV_MENU_INSTALL_PATCH_BROKER
static int loader_image_contains(uintptr_t base, size_t image_size, uintptr_t addr, size_t len) {
  if (image_size == 0 || len == 0 || base > UINTPTR_MAX - image_size) return 0;
  if (addr < base || addr > base + image_size) return 0;
  return len <= (size_t)((base + image_size) - addr);
}

// Publish the detail fields first and ERROR state last, so a reader that observes ERROR also sees
// its matching code/note. These writes are best-effort when the target itself is disappearing.
static int broker_publish_error(int pid, uint64_t expected_token, uintptr_t broker_addr,
                                uint32_t error, const char* note) {
  uint32_t state = GTAV_PATCH_BROKER_STATE_ERROR;
  char note_buf[GTAV_PATCH_BROKER_NOTE_LEN];
  int rc = 0;

  if (!loader_instance_token_matches(pid, expected_token, "broker error publish")) {
    return -1;
  }
  memset(note_buf, 0, sizeof(note_buf));
  if (note) {
    strncpy(note_buf, note, sizeof(note_buf) - 1u);
  }
  if (gtav_proc_write(pid, broker_addr + offsetof(GtavPatchBrokerState, error), &error,
                      sizeof(error)) != 0) {
    rc = -1;
  }
  if (gtav_proc_write(pid, broker_addr + offsetof(GtavPatchBrokerState, note), note_buf,
                      sizeof(note_buf)) != 0) {
    rc = -1;
  }
  if (gtav_proc_write(pid, broker_addr + offsetof(GtavPatchBrokerState, state), &state,
                      sizeof(state)) != 0) {
    rc = -1;
  }
  if (rc != 0) {
    gtav_logf("broker: could not publish coherent error state: %s", gtav_proc_last_error());
  }
  return rc;
}

// A jump write is the transaction's commit boundary. Any later verification/publication failure
// must restore and verify the broker-provided original prologue before returning. Cancellation is
// deliberately ignored here: once target .text may have changed, commit/rollback must finish.
static int broker_fail_after_commit(int pid, uint64_t expected_token, uintptr_t broker_addr,
                                    uintptr_t target, uintptr_t page, size_t span,
                                    const GtavPatchBrokerState* st, const char* reason) {
  uint8_t check[GTAV_PATCH_BROKER_MAX_BYTES];
  char note[GTAV_PATCH_BROKER_NOTE_LEN];
  int attempt;
  int restored = 0;

  for (attempt = 0; attempt < 6 && !restored; ++attempt) {
    if (attempt) {
      usleep(150000);
    }
#if GTAV_PAYLOAD_PERSISTENT
    daemon_lock_refresh();  // heartbeat only; do not observe cancellation mid-rollback
#endif
    if (!loader_instance_token_matches(pid, expected_token, "broker rollback")) {
      gtav_logf("broker: %s; instance changed/unknown, refusing rollback into recycled pid",
                reason);
      return -1;
    }
    gtav_proc_protect(pid, page, span,
                      GTAV_PROC_PROT_READ | GTAV_PROC_PROT_WRITE | GTAV_PROC_PROT_EXEC);
    if (gtav_proc_write(pid, target, st->original, st->restore_len) == 0 &&
        gtav_proc_protect(pid, page, span, GTAV_PROC_PROT_READ | GTAV_PROC_PROT_EXEC) == 0 &&
        gtav_proc_read(pid, target, check, st->restore_len) == 0 &&
        memcmp(check, st->original, st->restore_len) == 0) {
      restored = 1;
    }
  }

  if (restored) {
    snprintf(note, sizeof(note), "%s; rollback verified", reason);
    gtav_logf("broker: %s; restored %u original bytes", reason, st->restore_len);
    broker_publish_error(pid, expected_token, broker_addr, GTAV_PATCH_BROKER_ERROR_INSTALL_FAILED,
                         note);
  } else {
    snprintf(note, sizeof(note), "%s; ROLLBACK FAILED", reason);
    gtav_logf("broker: %s; FAILED to restore/verify %u original bytes", reason, st->restore_len);
    broker_publish_error(pid, expected_token, broker_addr, GTAV_PATCH_BROKER_ERROR_RESTORE_FAILED,
                         note);
  }
  return -1;
}

// Consume the frame-hook patch broker the injected menu published and land the
// prologue jump on the target native's .text. The injected ELF has already built the
// thunk + gateway in its own RWX image and filled the broker with the target address
// and the ready-to-write jump bytes; all that's left is the privileged write the menu
// cannot do to its own host's execute-only .text. Returns 0 on success.
// `pin` is the build pin bound for the running target: the broker request must match
// it exactly (the loader owns the frame-hook contract; the worker may not choose the
// privileged eboot address/bytes it installs).
static int run_install_broker(int pid, uint64_t expected_token, const GtavBuildPin* pin,
                              uintptr_t base, const uint8_t* elf, size_t elf_len, size_t image_size,
                              int worker_free) {
  static const uint8_t jump_prefix[] = {0xff, 0x25, 0x00, 0x00, 0x00, 0x00};
  const uint8_t* pinned_expected = pin ? pin->broker_expected : NULL;
  const uint32_t pinned_stolen = pin ? pin->broker_stolen_len : 0u;
  const uint32_t pinned_patch = pin ? pin->broker_patch_len : 0u;
  uint64_t off = 0;
  uint64_t jump_destination = 0;
  GtavPatchBrokerState st;
  uintptr_t broker_addr, target, page, end;
  size_t span, access_len;
  uint32_t installed = GTAV_PATCH_BROKER_STATE_INSTALLED;
  uint8_t check[GTAV_PATCH_BROKER_MAX_BYTES];
  int attempt;

  if (gtav_elf_symbol_value(elf, elf_len, "gtav_patch_broker_state", &off) != 0) {
    gtav_logf("broker: gtav_patch_broker_state not found (ELF built without EXTERNAL_INSTALL?)");
    return -1;
  }
  if (pin == NULL || pinned_expected == NULL || pinned_stolen < 14u ||
      pinned_stolen > GTAV_PATCH_BROKER_MAX_BYTES || pinned_patch < 14u ||
      pinned_patch > pinned_stolen || pin->broker_target == 0ull ||
      pin->broker_continuation == 0ull || image_size < sizeof(st) ||
      off > (uint64_t)(image_size - sizeof(st)) || off > (uint64_t)(UINTPTR_MAX - base)) {
    gtav_logf("broker: loader-owned patch contract/image bounds are invalid");
    return -1;
  }
  broker_addr = base + (uintptr_t)off;

  if (worker_free) {
    // The injected image is mapped and relocated but no worker thread exists yet. Derive the
    // broker contract entirely from the loader's own ELF symbol table and the build pin, so a
    // mismatch refuses before anything resident is created.
    uint64_t thunk_sym = 0;
    uint64_t gateway_sym = 0;
    memset(&st, 0, sizeof(st));
    if (gtav_elf_symbol_value(elf, elf_len, "gtav_frame_hook_thunk_value", &thunk_sym) != 0 ||
        gtav_elf_symbol_value(elf, elf_len, "gtav_frame_hook_gateway", &gateway_sym) != 0) {
      gtav_logf("broker: worker-free path missing thunk/gateway ELF symbols");
      return -1;
    }
    if (gtav_proc_read(pid, base + (uintptr_t)thunk_sym, &st.thunk_addr, sizeof(st.thunk_addr)) !=
        0) {
      gtav_logf("broker: worker-free path cannot read relocated thunk value: %s",
                gtav_proc_last_error());
      return -1;
    }
    st.magic = GTAV_PATCH_BROKER_MAGIC;
    st.abi_version = GTAV_PATCH_BROKER_ABI_VERSION;
    st.struct_size = (uint32_t)sizeof(GtavPatchBrokerState);
    st.state = GTAV_PATCH_BROKER_STATE_READY;
    st.request_kind = GTAV_PATCH_BROKER_REQUEST_FRAME_HOOK;
    st.flags = GTAV_PATCH_BROKER_FLAG_RESTORE_REQUIRED | GTAV_PATCH_BROKER_FLAG_EXTERNAL_WRITE_ONLY;
    st.error = GTAV_PATCH_BROKER_ERROR_NONE;
    st.target_addr = (uint64_t)pin->broker_target;
    st.continuation_addr = (uint64_t)pin->broker_continuation;
    st.gateway_addr = (uint64_t)(base + (uintptr_t)gateway_sym);
    st.patch_len = pinned_patch;
    st.stolen_len = pinned_stolen;
    st.expected_len = pinned_stolen;
    st.jump_len = pinned_patch;
    st.restore_len = pinned_stolen;
    memcpy(st.expected, pinned_expected, pinned_stolen);
    memcpy(st.original, pinned_expected, pinned_stolen);
    memcpy(st.jump, jump_prefix, sizeof(jump_prefix));
    memcpy(st.jump + sizeof(jump_prefix), &st.thunk_addr, sizeof(st.thunk_addr));

    // Pre-load the gateway continuation slot (worker data symbol) so that if the worker
    // thread never starts (or starts late), the first native call still chains through
    // the original handler.  This must write to the payload's own data slot, not to the
    // game continuation address stored in st.continuation_addr.
    {
      uint64_t cont_sym = 0;
      uint64_t chain = (uint64_t)(pin->broker_target + (uint64_t)pinned_stolen);
      if (gtav_elf_symbol_value(elf, elf_len, "gtav_frame_hook_gateway_continuation_value",
                                &cont_sym) != 0) {
        gtav_logf(
            "broker: worker-free path missing gtav_frame_hook_gateway_continuation_value "
            "ELF symbol");
        return -1;
      }
      if (gtav_proc_write(pid, base + (uintptr_t)cont_sym, &chain, sizeof(chain)) != 0) {
        gtav_logf("broker: worker-free path cannot pre-load continuation slot: %s",
                  gtav_proc_last_error());
        return -1;
      }
    }

    // Pre-load the thunk's chain pointer too. The .text patch lands on frame_hook_thunk,
    // which runs BEFORE the worker thread has reached install_external(); without g_gateway
    // set it would return without chaining and the native call would never complete.
    {
      uint64_t gateway_chain_sym = 0;
      if (gtav_elf_symbol_value(elf, elf_len, "g_gateway", &gateway_chain_sym) != 0) {
        gtav_logf("broker: worker-free path missing g_gateway ELF symbol");
        return -1;
      }
      if (gtav_proc_write(pid, base + (uintptr_t)gateway_chain_sym, &st.gateway_addr,
                          sizeof(st.gateway_addr)) != 0) {
        gtav_logf("broker: worker-free path cannot pre-load g_gateway: %s", gtav_proc_last_error());
        return -1;
      }
    }
  } else {
    // The menu publishes the broker during features-init on the worker thread; poll a
    // few times in case init hasn't reached READY yet (the inject probe already waited).
    for (attempt = 0; attempt < 20; ++attempt) {
      if (!loader_instance_token_matches(pid, expected_token, "broker handshake")) {
        return -1;
      }
      memset(&st, 0, sizeof(st));
      if (gtav_proc_read(pid, broker_addr, &st, sizeof(st)) != 0) {
        gtav_logf("broker: read @0x%lx failed: %s", (unsigned long)broker_addr,
                  gtav_proc_last_error());
        return -1;
      }
      if (st.magic == GTAV_PATCH_BROKER_MAGIC && st.state == GTAV_PATCH_BROKER_STATE_READY) break;
#if GTAV_PAYLOAD_PERSISTENT
      if (daemon_wait_interruptible(100000UL) != 0) {
        gtav_logf("broker: stop requested while waiting for worker handshake");
        return -1;
      }
#else
      usleep(100000);
#endif
    }
  }
  if (st.magic != GTAV_PATCH_BROKER_MAGIC || st.abi_version != GTAV_PATCH_BROKER_ABI_VERSION) {
    gtav_logf("broker: bad magic=0x%llx abi=%u", (unsigned long long)st.magic, st.abi_version);
    return -1;
  }
  if (st.struct_size != sizeof(GtavPatchBrokerState)) {
    gtav_logf("broker: bad struct_size=%u expected=%lu", st.struct_size,
              (unsigned long)sizeof(GtavPatchBrokerState));
    return -1;  // layout is not trustworthy enough to publish fields through local offsets
  }
  if (st.state != GTAV_PATCH_BROKER_STATE_READY ||
      st.request_kind != GTAV_PATCH_BROKER_REQUEST_FRAME_HOOK) {
    gtav_logf("broker: not ready (state=%u request=%u error=%u)", st.state, st.request_kind,
              st.error);
    return -1;
  }
  memcpy(&jump_destination, st.jump + sizeof(jump_prefix), sizeof(jump_destination));
  if (st.target_addr != (uint64_t)pin->broker_target ||
      st.continuation_addr != (uint64_t)pin->broker_continuation || st.patch_len != pinned_patch ||
      st.jump_len != pinned_patch || st.stolen_len != pinned_stolen ||
      st.expected_len != pinned_stolen || st.restore_len != pinned_stolen ||
      memcmp(st.expected, pinned_expected, (size_t)pinned_stolen) != 0 ||
      memcmp(st.original, pinned_expected, (size_t)pinned_stolen) != 0 ||
      memcmp(st.jump, jump_prefix, sizeof(jump_prefix)) != 0 || jump_destination != st.thunk_addr ||
      (st.flags & GTAV_PATCH_BROKER_FLAG_EXTERNAL_WRITE_ONLY) == 0u ||
      !loader_image_contains(base, image_size, (uintptr_t)st.thunk_addr, 1u) ||
      !loader_image_contains(base, image_size, (uintptr_t)st.gateway_addr, 1u)) {
    gtav_logf("broker: request does not match loader-owned PLAYER_PED_ID patch contract");
    broker_publish_error(pid, expected_token, broker_addr,
                         GTAV_PATCH_BROKER_ERROR_VALIDATION_FAILED,
                         "broker request differs from loader-owned patch contract");
    return -1;
  }
  // The current production gateway overwrites a 14-byte absolute jump while stealing/restoring a
  // 16-byte instruction-aligned prologue (the frame-hook source default uses another longer-than-
  // patch window). patch_len need only cover the jump; stolen_len is the exact expected/rollback
  // extent and may legitimately be larger.
  if (st.target_addr == 0u || st.thunk_addr == 0u || st.jump_len == 0u ||
      st.jump_len > GTAV_PATCH_BROKER_MAX_BYTES || st.patch_len == 0u ||
      st.patch_len > GTAV_PATCH_BROKER_MAX_BYTES || st.patch_len < st.jump_len ||
      st.stolen_len < st.patch_len || st.stolen_len > GTAV_PATCH_BROKER_MAX_BYTES ||
      st.expected_len != st.stolen_len || st.restore_len != st.stolen_len ||
      (st.flags & GTAV_PATCH_BROKER_FLAG_RESTORE_REQUIRED) == 0u ||
      memcmp(st.original, st.expected, st.restore_len) != 0) {
    gtav_logf(
        "broker: invalid lengths/restore data patch=%u stolen=%u expected=%u jump=%u restore=%u",
        st.patch_len, st.stolen_len, st.expected_len, st.jump_len, st.restore_len);
    broker_publish_error(pid, expected_token, broker_addr,
                         GTAV_PATCH_BROKER_ERROR_VALIDATION_FAILED,
                         "loader rejected broker lengths/restore data");
    return -1;
  }

  target = (uintptr_t)st.target_addr;
  access_len = st.expected_len;

  // Liveness gate immediately before the privileged .text write. If the target died, or its pid
  // was recycled to a different app, between the broker handshake above and now, a kernel write
  // here would plant a jump into the wrong / teardown-state process -- the highest-blast-radius
  // mistake the loader can make (a kernel R/W against an unstable target can fault in a kernel
  // context and take the whole console down). Bail instead; a re-run / persistent re-arm injects
  // cleanly into the next instance.
  if (!loader_target_is_live(pid) ||
      !loader_instance_token_matches(pid, expected_token, "broker preflight")) {
    gtav_logf("broker: target pid=%d is no longer the live game before .text write; aborting", pid);
    return -1;
  }

  // Bounds gate: never kernel-write a target outside the known .text live range. A stale pin
  // (game updated) could otherwise point the frame-hook jump at an arbitrary mapping.
  if (!loader_text_write_ok(pin, target, access_len)) {
    gtav_logf(
        "broker: target 0x%llx (+%lu) outside .text live range [0x%llx,0x%llx); refusing write",
        (unsigned long long)target, (unsigned long)access_len,
        (unsigned long long)(pin ? (uintptr_t)pin->text_live_start
                                 : (uintptr_t)(GTAV_LOADER_TEXT_LIVE_START)),
        (unsigned long long)(pin ? (uintptr_t)pin->text_live_end
                                 : (uintptr_t)(GTAV_LOADER_TEXT_LIVE_END)));
    broker_publish_error(pid, expected_token, broker_addr,
                         GTAV_PATCH_BROKER_ERROR_VALIDATION_FAILED,
                         "broker target outside pinned text range");
    return -1;
  }
  page = target & ~(uintptr_t)0x3fffu;
  end = (target + access_len + 0x3fffu) & ~(uintptr_t)0x3fffu;
  span = (size_t)(end - page);

  // Make the execute-only page readable and verify the exact untouched prologue before the first
  // write. This both rejects stale/already-patched targets and proves st.original is valid rollback
  // material. All cancellation checks happen before the first target write.
  {
    int read_ok = 0;
    for (attempt = 0; attempt < 6 && !read_ok; ++attempt) {
      if (attempt) {
#if GTAV_PAYLOAD_PERSISTENT
        if (daemon_wait_interruptible(150000UL) != 0) {
          broker_publish_error(pid, expected_token, broker_addr,
                               GTAV_PATCH_BROKER_ERROR_INSTALL_FAILED,
                               "broker install cancelled before commit");
          return -1;
        }
#else
        usleep(150000);
#endif
      }
      if (!loader_instance_token_matches(pid, expected_token, "broker prologue read")) {
        return -1;
      }
      gtav_proc_read(pid, target, check, st.expected_len); /* fault the page in */
      read_ok =
          (gtav_proc_protect(pid, page, span, GTAV_PROC_PROT_READ | GTAV_PROC_PROT_EXEC) == 0 &&
           gtav_proc_read(pid, target, check, st.expected_len) == 0);
    }
    if (!read_ok) {
      gtav_logf("broker: cannot read live prologue before commit: %s", gtav_proc_last_error());
      broker_publish_error(pid, expected_token, broker_addr,
                           GTAV_PATCH_BROKER_ERROR_VALIDATION_FAILED,
                           "live prologue unreadable before commit");
      return -1;
    }
    if (memcmp(check, st.expected, st.expected_len) != 0) {
      gtav_logf("broker: live prologue mismatch before commit; refusing target write");
      broker_publish_error(pid, expected_token, broker_addr,
                           GTAV_PATCH_BROKER_ERROR_VALIDATION_FAILED,
                           "live prologue mismatch before commit");
      return -1;
    }
#if GTAV_PAYLOAD_PERSISTENT
    if (daemon_wait_interruptible(0) != 0) {
      broker_publish_error(pid, expected_token, broker_addr, GTAV_PATCH_BROKER_ERROR_INSTALL_FAILED,
                           "broker install cancelled before commit");
      return -1;
    }
#endif
    if (!loader_instance_token_matches(pid, expected_token, "broker commit")) {
      broker_publish_error(pid, expected_token, broker_addr,
                           GTAV_PATCH_BROKER_ERROR_VALIDATION_FAILED,
                           "game instance changed before broker commit");
      return -1;
    }
  }

  // Commit the already-validated jump. From the first write attempt onward this transaction is
  // non-interruptible: a failed PT_IO may still have changed part of the prologue, so every failure
  // completes through the verified rollback path below.
  {
    int wrote_ok = 0, attempt2;
    for (attempt2 = 0; attempt2 < 6 && !wrote_ok; ++attempt2) {
      uint8_t fault[GTAV_PATCH_BROKER_MAX_BYTES];
      if (attempt2) {
        usleep(150000);
      }
#if GTAV_PAYLOAD_PERSISTENT
      daemon_lock_refresh();  // heartbeat only; cancellation is deferred until commit/rollback ends
#endif
      if (!loader_instance_token_matches(pid, expected_token, "broker jump write")) {
        return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                        "game instance changed after commit");
      }
      gtav_proc_read(pid, target, fault, st.jump_len); /* fault the page in */
      gtav_proc_protect(pid, page, span,
                        GTAV_PROC_PROT_READ | GTAV_PROC_PROT_WRITE | GTAV_PROC_PROT_EXEC);
      if (gtav_proc_write(pid, target, st.jump, st.jump_len) == 0) wrote_ok = 1;
    }
    if (!wrote_ok) {
      gtav_logf("broker: write jump @0x%lx failed after retries: %s", (unsigned long)target,
                gtav_proc_last_error());
      return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                      "jump write failed");
    }
  }
  if (!loader_instance_token_matches(pid, expected_token, "broker jump readback")) {
    return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                    "game instance changed after commit");
  }
  if (gtav_proc_read(pid, target, check, st.jump_len) != 0) {
    gtav_logf("broker: jump readback @0x%lx failed: %s", (unsigned long)target,
              gtav_proc_last_error());
    return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                    "jump readback failed");
  }
  if (memcmp(check, st.jump, st.jump_len) != 0) {
    gtav_logf("broker: jump readback mismatch @0x%lx; refusing to report install success",
              (unsigned long)target);
    return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                    "jump readback mismatch");
  }
  if (!loader_instance_token_matches(pid, expected_token, "broker RX restore")) {
    return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                    "game instance changed after commit");
  }
  if (gtav_proc_protect(pid, page, span, GTAV_PROC_PROT_READ | GTAV_PROC_PROT_EXEC) != 0) {
    gtav_logf("broker: could not restore target page RX after jump commit: %s",
              gtav_proc_last_error());
    return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                    "post-commit RX protection failed");
  }
  if (!worker_free) {
    // Confirm the detour actually fires. The worker copies gtav_frame_hook_call_count()
    // into the broker each tick, so a climbing thunk_call_count means the target native is
    // being called and our thunk runs on the game thread -- which the registration-slot
    // swap never achieved.
    {
      uint64_t c0 = 0, c1 = 0;
      uintptr_t cnt = broker_addr + offsetof(GtavPatchBrokerState, thunk_call_count);
      int poll;
      if (!loader_instance_token_matches(pid, expected_token, "broker heartbeat")) {
        return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                        "game instance changed after commit");
      }
      if (gtav_proc_read(pid, cnt, &c0, sizeof(c0)) != 0) {
        gtav_logf("broker: cannot read initial thunk activity: %s", gtav_proc_last_error());
        return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                        "initial thunk heartbeat read failed");
      }
      // Poll up to ~12s for the count to climb instead of two fixed samples -- a target
      // native may be quiet for a second or two right after inject (loading/idle) yet
      // fire heavily once gameplay is active.
      for (poll = 0; poll < 24; ++poll) {
#if GTAV_PAYLOAD_PERSISTENT
        daemon_lock_refresh();  // keep lease alive, but finish commit/rollback before observing
                                // stop
#endif
        usleep(500000);
        if (!loader_instance_token_matches(pid, expected_token, "broker heartbeat")) {
          return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                          "game instance changed after commit");
        }
        if (gtav_proc_read(pid, cnt, &c1, sizeof(c1)) != 0) {
          gtav_logf("broker: cannot read thunk activity: %s", gtav_proc_last_error());
          return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                          "thunk heartbeat read failed");
        }
        if (c1 > c0) break;
      }
      if (c1 <= c0) {
        gtav_logf("broker: thunk activity stayed flat at %llu for ~%dms; refusing healthy install",
                  (unsigned long long)c0, (poll + 1) * 500);
        return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                        "thunk heartbeat stayed flat");
      }
      gtav_logf("broker: thunk fires=%llu->%llu after ~%dms (DETOUR LIVE on game thread)",
                (unsigned long long)c0, (unsigned long long)c1, (poll + 1) * 500);
    }
  }

  // Publish INSTALLED after jump readback verifies; in worker-free mode the heartbeat is skipped
  // because the worker thread has not started yet.
  // A mapped worker without a live game-thread executor is a partial install, never healthy.
  if (!loader_instance_token_matches(pid, expected_token, "broker installed publish")) {
    return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                    "game instance changed after commit");
  }
  if (gtav_proc_write(pid, broker_addr + offsetof(GtavPatchBrokerState, state), &installed,
                      sizeof(installed)) != 0) {
    gtav_logf("broker: installed-state publish failed: %s", gtav_proc_last_error());
    return broker_fail_after_commit(pid, expected_token, broker_addr, target, page, span, &st,
                                    "installed-state publish failed");
  }
  gtav_logf("broker: frame-hook installed target=0x%llx thunk=0x%llx jump_len=%u verified=1",
            (unsigned long long)st.target_addr, (unsigned long long)st.thunk_addr, st.jump_len);
  return 0;
}
#endif
