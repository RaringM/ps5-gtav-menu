// Included by main.c; keeps the loader in one translation unit.

#if GTAV_LOADER_TARGET_TRANSACTION && GTAV_LOADER_VERIFY_VERSION
// Build-pin detection: bind the running game to one row of the loader's compiled
// build-pin table (loader_pins_generated.h / include/gtavmenu/build_pin.h). The
// loader auto-detects which supported GTA V build is live by probing each row's
// version signature -- the GET_FRAME_COUNT prologue, real game code the loader never
// patches (unlike the frame-hook target, whose prologue it rewrites) -- and runs with
// the first matching build's pins (frame-hook contract, .text guard range, SP-ready
// anchor). This is how one loader deploy covers every supported build and how an
// unsupported build is rejected cleanly.
//
// GET_FRAME_COUNT lives in execute-only .text: a raw PT_IO read of a no-read page
// comes back short (there is no kernel copyout for a *process* VA -- ps5debug reads
// the same bytes fine that way). So mirror run_install_broker's .text access: fault
// the page in, gtav_proc_protect it to add READ (keep EXEC so the running game keeps
// executing GET_FRAME_COUNT), then read. The .text vm-entry path EFAULTs
// intermittently (residency / entry split), so retry a few times.
//
// Result codes:
//   GTAV_BUILD_BIND_OK          matched a build pin; *pin_out points into the table
//   GTAV_BUILD_BIND_UNSUPPORTED no compiled pin matched (unsupported/undumped build)
//   GTAV_BUILD_BIND_ERROR       unrecoverable (no kernel R/W, instance changed mid-probe)
#define GTAV_BUILD_BIND_OK 0
#define GTAV_BUILD_BIND_ERROR (-1)
#define GTAV_BUILD_BIND_UNSUPPORTED (-2)
// Probe result: the console has locked the game's code, so its bytes cannot tell the build.
#define GTAV_PROBE_CODE_LOCKED 2
// Probe one build pin's version signature. Returns 1 on an exact byte match, 0 when the
// signature does not match (try the next build), and -1 on a hard probe error that makes
// further detection unreliable (token/ABI change or unreadable target) -- the caller
// aborts the whole ballot rather than mislabel the build as unsupported. Never performs
// a write that survives -- .text is protect-touched to READ|EXEC exactly as the broker
// does, and no bytes are modified.
static int probe_version_signature(int pid, uint64_t expected_token, const GtavBuildPin* pin) {
  uint8_t got[GTAV_BUILD_PIN_VERSION_BYTES_N];
  const uintptr_t addr = (uintptr_t)pin->version_signature_addr;
  const uintptr_t page = addr & ~(uintptr_t)0x3fffu;
  int rd = -1;
  int attempt;
  // Never gtav_proc_protect a probe address outside the pinned .text live range: a
  // stale pin would otherwise re-protect an unrelated mapping via kernel R/W before
  // we even compare bytes.
  if (!loader_text_write_ok(pin, addr, sizeof(got))) {
    gtav_logf("build detect: probe 0x%llx outside %s .text live range [0x%llx,0x%llx)",
              (unsigned long long)addr, pin->target_id,
              (unsigned long long)(uintptr_t)pin->text_live_start,
              (unsigned long long)(uintptr_t)pin->text_live_end);
    return -1;
  }
#if GTAV_LOADER_UNIVERSAL
  // Asked of the page tables, before any read: a failed read can also mean that the game is
  // loading.
  if (gtav_proc_code_is_locked(pid, addr)) return GTAV_PROBE_CODE_LOCKED;
#endif
  for (attempt = 0; attempt < 6 && rd != 0; ++attempt) {
    if (attempt) {
      usleep(150000);
    }
    if (!loader_instance_token_matches(pid, expected_token, "build detect")) {
      return -1;
    }
#if GTAV_LOADER_PROBE_NOSTOP
    // No PT_ATTACH and no protection change: mdbg copies the prologue straight out of the
    // running process. `page` is unused on this path.
    (void)page;
    rd = gtav_proc_read_nostop(pid, addr, got, sizeof(got));
#else
    gtav_proc_read(pid, addr, got, sizeof(got)); /* fault the page in */
    if (!loader_instance_token_matches(pid, expected_token, "build detect protect")) {
      return -1;
    }
    gtav_proc_protect(pid, page, 0x4000, GTAV_PROC_PROT_READ | GTAV_PROC_PROT_EXEC);
    rd = gtav_proc_read(pid, addr, got, sizeof(got));
#endif
  }
  if (rd != 0) {
    gtav_logf("build detect: cannot read %s prologue at 0x%llx (%s)", pin->target_id,
              (unsigned long long)addr, gtav_proc_last_error());
    return -1;
  }
  if (!loader_instance_token_matches(pid, expected_token, "build detect accept")) {
    return -1;
  }
  if (memcmp(got, pin->version_signature_expected, sizeof(got)) != 0) {
    gtav_logf("build detect: %s signature mismatch at 0x%llx; checking next build", pin->target_id,
              (unsigned long long)addr);
    return 0;
  }
  gtav_logf("build detect: target confirmed %s", pin->target_id);
  return 1;
}

// Probe every compiled row and fail closed:
// an unsupported build returns GTAV_BUILD_BIND_UNSUPPORTED *before* any worker map or
// privileged write is attempted, so the game is left untouched and the caller can
// notify the user.
#if !GTAV_LOADER_UNIVERSAL
static int bind_build(int pid, uint64_t expected_token, const GtavBuildPin** pin_out) {
  size_t i;
  if (pin_out != NULL) {
    *pin_out = NULL;
  }
  gtav_logf("build detect: target credential/root elevation is absent from production");
  if (!loader_instance_token_matches(pid, expected_token, "build detect ballot")) {
    return GTAV_BUILD_BIND_ERROR;
  }
#if GTAV_LOADER_VERIFY_VERSION && GTAV_BUILD_PIN_COUNT == 0
  gtav_logf(
      "build detect: no compiled build pins (loader_pins_generated.h empty); "
      "refusing inject");
  return GTAV_BUILD_BIND_UNSUPPORTED;
#else
  for (i = 0; i < GTAV_BUILD_PIN_COUNT; i++) {
    int prc = probe_version_signature(pid, expected_token, &gtav_build_pins[i]);
    if (prc == 1) {
#ifdef GTAV_LOADER_EXPECT_TARGET_ID
      if (strcmp(gtav_build_pins[i].target_id, GTAV_LOADER_EXPECT_TARGET_ID) != 0) {
        gtav_logf("build detect: live target %s does not match embedded worker target %s; refusing",
                  gtav_build_pins[i].target_id, GTAV_LOADER_EXPECT_TARGET_ID);
        return GTAV_BUILD_BIND_UNSUPPORTED;
      }
#endif
      if (pin_out != NULL) {
        *pin_out = &gtav_build_pins[i];
      }
      return GTAV_BUILD_BIND_OK;
    }
    if (prc == -1) {
      gtav_logf("build detect: probing %s failed; aborting detection (stale pins?)",
                gtav_build_pins[i].target_id);
      return GTAV_BUILD_BIND_ERROR;
    }
  }
  return GTAV_BUILD_BIND_UNSUPPORTED;
#endif
}
#else
typedef struct LoaderProfileProbeContext {
  int pid;
  uint64_t token;
  const char* title;
  int locked;  // the code cannot be read; vtables tell the build
  int empty;   // a vtable is still zero: the game is starting
} LoaderProfileProbeContext;

static int loader_probe_identity(const LoaderProfileProbeContext* probe) {
  char title[128];
  int pid = -1;
  uint64_t token = 0;
#if GTAV_PAYLOAD_PERSISTENT
  if (daemon_should_stop()) return 0;
#endif
  return gtav_proc_foreground(title, sizeof(title), &pid, &token) == 0 && pid == probe->pid &&
         token != 0 && token == probe->token && strcmp(title, probe->title) == 0;
}

static int loader_profile_probe(void* context, const GtavLoaderTargetProfile* profile) {
  LoaderProfileProbeContext* probe = context;
  const GtavBuildPin* pin = &profile->pin;
  uint8_t broker[GTAV_BUILD_PIN_BROKER_EXPECTED_BYTES_N];
  if (!loader_probe_identity(probe)) return -1;
  int version = probe->locked ? GTAV_PROBE_CODE_LOCKED
                              : probe_version_signature(probe->pid, probe->token, pin);
  if (version == GTAV_PROBE_CODE_LOCKED) {
    probe->locked = 1;
    version = locked_profile_matches(probe->pid, profile, &probe->empty);
    return loader_probe_identity(probe) ? version : -1;
  }
  if (version != 1) return version;
  if (pin->broker_stolen_len != sizeof(broker) || pin->broker_patch_len != 14u ||
      pin->broker_continuation != pin->broker_target + pin->broker_stolen_len ||
      !loader_text_write_ok(pin, pin->broker_target, sizeof(broker)) ||
      !loader_probe_identity(probe) ||
      gtav_proc_read_nostop(probe->pid, pin->broker_target, broker, sizeof(broker)) != 0 ||
      !loader_probe_identity(probe))
    return -1;
  if (memcmp(broker, pin->broker_expected, sizeof(broker)) != 0) {
    gtav_logf("build detect: %s exact broker mismatch; refusing target", pin->target_id);
    return 0;
  }
  return 1;
}

// Check the selected embedded bytes before cave allocation or any game-memory write.
static int loader_profile_worker_valid(const GtavLoaderTargetProfile* profile) {
  GtavSha256 sha;
  uint8_t digest[32];
  char hex[65];
  static const char digits[] = "0123456789abcdef";
  uintptr_t start = (uintptr_t)profile->worker_start, end = (uintptr_t)profile->worker_end;
  if (!start || end <= start || end - start > LONG_MAX || !profile->worker_sha256 ||
      strlen(profile->worker_sha256) != 64u || !profile->cave_address ||
      !profile->cave_allocation || !profile->pin.sp_ready_addr ||
      !profile->pin.sp_ready_deref_offset)
    return 0;
  gtav_sha256_init(&sha);
  gtav_sha256_update(&sha, profile->worker_start, end - start);
  gtav_sha256_final(&sha, digest);
  for (size_t i = 0; i < sizeof(digest); ++i) {
    hex[i * 2] = digits[digest[i] >> 4];
    hex[i * 2 + 1] = digits[digest[i] & 15u];
  }
  hex[64] = 0;
  return strcmp(hex, profile->worker_sha256) == 0;
}

static int bind_build(int pid, uint64_t expected_token, const GtavBuildPin** pin_out) {
  char title[128];
  int foreground_pid = -1;
  uint64_t foreground_token = 0;
  const GtavLoaderTargetProfile* selected = NULL;
  if (!pin_out) return GTAV_BUILD_BIND_ERROR;
  *pin_out = NULL;
  if (gtav_proc_foreground(title, sizeof(title), &foreground_pid, &foreground_token) != 0 ||
      pid != foreground_pid || expected_token == 0 || foreground_token != expected_token)
    return GTAV_BUILD_BIND_ERROR;
  LoaderProfileProbeContext probe = {pid, expected_token, title, 0, 0};
  if (!loader_probe_identity(&probe)) return GTAV_BUILD_BIND_ERROR;
  if (g_loader_profile && g_loader_profile_pid == pid && g_loader_profile_token == expected_token) {
    // Readiness retries keep the same immutable contract; installed broker bytes
    // cannot make a previously bound instance select a different worker.
    if (strcmp(title, g_loader_profile->title_id) != 0) return GTAV_BUILD_BIND_ERROR;
    *pin_out = &g_loader_profile->pin;
    return GTAV_BUILD_BIND_OK;
  }
  // The persistent caller has already proved its previous resident gone before
  // reaching a fresh instance. Never reset this selection from readiness/retirement.
  g_loader_profile = NULL;
  g_loader_profile_pid = -1;
  g_loader_profile_token = 0;
  g_loader_code_locked = 0;
  gtav_locked_end();
  int result;
  for (int attempt = 0;; ++attempt) {
    probe.empty = 0;
    result = gtav_loader_select_profile(gtav_loader_profiles, GTAV_LOADER_PROFILE_COUNT, title,
                                        loader_profile_probe, &probe, &selected);
    // The vtables fill in while the game starts; give that up to 20 seconds.
    if (result != GTAV_LOADER_SELECT_UNSUPPORTED || !probe.empty || attempt >= 40) break;
#if GTAV_PAYLOAD_PERSISTENT
    if (daemon_wait_interruptible(500000) != 0) break;
#else
    usleep(500000);
#endif
  }
  if (result != GTAV_LOADER_SELECT_OK) {
    gtav_logf("build detect: universal title=%s ballot=%d; no target writes", title, result);
    return result == GTAV_LOADER_SELECT_ERROR ? GTAV_BUILD_BIND_ERROR : GTAV_BUILD_BIND_UNSUPPORTED;
  }
  if (!loader_profile_worker_valid(selected) || !loader_probe_identity(&probe)) {
    gtav_logf("build detect: selected worker hash/instance invalid; no target writes");
    return GTAV_BUILD_BIND_ERROR;
  }
  g_loader_profile = selected;
  g_loader_profile_pid = pid;
  g_loader_profile_token = expected_token;
  g_loader_code_locked = probe.locked;
  if (probe.locked) gtav_locked_begin(pid);
  *pin_out = &selected->pin;
  gtav_logf(
      "build detect: universal selected title=%s target=%s pid=%d token=0x%llx packs=%d "
      "worker_sha256=%s",
      title, selected->pin.target_id, pid, (unsigned long long)expected_token,
      selected->custom_packs, selected->worker_sha256);
  return GTAV_BUILD_BIND_OK;
}

#endif
#endif  // GTAV_LOADER_TARGET_TRANSACTION && GTAV_LOADER_VERIFY_VERSION
