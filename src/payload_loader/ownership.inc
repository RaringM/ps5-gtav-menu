// Included by main.c; keeps the loader in one translation unit.

#if GTAV_MENU_PAYLOAD_INJECT
// A remote image cannot currently be unmapped safely. Distinguish failure before allocation,
// failure after a partial/full image mapping, and broker failure after the worker starts so the
// persistent daemon never retries by stacking another image in the same game instance or reports a
// partial install as success.
#define GTAV_INJECT_ALREADY_LOADED 1
#define GTAV_INJECT_BUSY 2
// A partial mapping stays resident and the lock remains held. Relaunch GTA before another run.
#define GTAV_INJECT_PARTIAL_BROKER_FAILED (-2)
#define GTAV_INJECT_PARTIAL_MAP_FAILED (-3)

// Loader-owned handles for the one resident worker installed in a persistent daemon's current
// game instance. The mapped image deliberately remains resident after retirement; these addresses
// exist only so the privileged loader can stop the worker, verify every in-process callback is
// restored, and remove its own eboot .text detour exactly. Nothing here authorizes a second mapping
// in the same process -- the inject lock remains until relaunch.
typedef struct LoaderResidentInstall {
  int valid;
  int pid;
  uint64_t token;
  const GtavBuildPin* pin;
#if GTAV_LOADER_UNIVERSAL
  const GtavLoaderTargetProfile* profile;
#endif
  uintptr_t base;
  size_t image_size;
  uintptr_t broker;
  uintptr_t mailbox;
  uintptr_t status;
  uintptr_t render_phase_state;
  uintptr_t render_phase_slot;
  uintptr_t render_phase_wrapper;
#if GTAV_LOADER_UNIVERSAL
  // Locked-code lane: the frame hook is one pointer in place of the broker's jump.
  int code_locked;
  uintptr_t run_slot;
  uint64_t run_original;
  uint64_t run_thunk;
#endif
} LoaderResidentInstall;

#if GTAV_LOADER_CAVE_INJECT
// This is a separate, one-way activation after the broker transaction has finished. Once the
// authorization write is attempted, even a failed return can mean the worker started. Retain its
// lifecycle handles first and never roll the broker back from this point. An
// unreadable/non-starting worker stays quarantined with its owner until normal game exit; it is
// never retried in-process.
static int authorize_worker_self_start(int pid, uint64_t expected_token,
                                       uintptr_t authorization_address,
                                       LoaderResidentInstall* resident,
                                       LoaderResidentInstall* resident_out) {
  const uint32_t authorized = 1u;
  uint32_t check = 0u;
#if GTAV_PAYLOAD_PERSISTENT && GTAV_MENU_INSTALL_PATCH_BROKER
  resident->valid = 1;
  if (resident_out != NULL) *resident_out = *resident;
#else
  (void)resident;
  (void)resident_out;
#endif
  if (!loader_instance_token_matches(pid, expected_token, "worker self-start authorization") ||
      gtav_proc_write(pid, authorization_address, &authorized, sizeof(authorized)) != 0 ||
      gtav_proc_read(pid, authorization_address, &check, sizeof(check)) != 0 ||
      check != authorized) {
    gtav_logf(
        "inject: self-start authorization unverified; worker may have started; retaining "
        "lifecycle ownership where available; close GTA before another injection");
    return -1;
  }
  return 0;
}
#endif

// Read the feature-menu ELF from disk and inject it into the target, starting its
// worker thread. Returns 0 on success.
#if GTAV_PAYLOAD_INJECT_GUARD
#define GTAV_INJECT_CLAIM_ERROR (-1)
#define GTAV_INJECT_CLAIMED 0
#define GTAV_INJECT_CLAIM_ALREADY 1
#define GTAV_INJECT_CLAIM_BUSY 2

// Seconds since the lock's last heartbeat (mtime), or -1 if it cannot be stat'd.
static long inject_lock_age_seconds(const char* path) {
  struct stat st;
  time_t now;
  if (stat(path, &st) != 0) {
    return -1;
  }
  now = time(NULL);
  return now > st.st_mtime ? (long)(now - st.st_mtime) : 0;  // clamp clock skew to fresh
}

// Read the route-neutral process-start token only while the production app-id identity still
// matches the transaction. Sampling app id on both sides of the uncached allproc walk prevents a
// same-pid process replacement from binding T2's start token to a T1 transaction. The app id
// remains the identity used by every process-control stage; this token exists only for cross-route
// lock ownership and relaunch reclamation.
static int read_bound_process_start_token(int pid, uint64_t expected_app_id, const char* phase,
                                          uint64_t* start_token_out) {
  uint64_t app_before;
  uint64_t start_token;
  uint64_t app_after;
  if (start_token_out == NULL || expected_app_id == 0) {
    return -1;
  }
  *start_token_out = 0;
  app_before = gtav_proc_app_id(pid);
  start_token = gtav_proc_start_token(pid);
  app_after = gtav_proc_app_id(pid);
  if (app_before == 0 || app_before != expected_app_id || app_after != expected_app_id ||
      start_token == 0 || (start_token & GTAV_INJECT_PROCESS_START_TOKEN_MARKER) == 0) {
    gtav_logf(
        "inject: %s identity changed/unknown pid=%d app=0x%llx->0x%llx expected=0x%llx "
        "start=0x%llx",
        phase != NULL ? phase : "lock token", pid, (unsigned long long)app_before,
        (unsigned long long)app_after, (unsigned long long)expected_app_id,
        (unsigned long long)start_token);
    return -1;
  }
  *start_token_out = start_token;
  return 0;
}

// Atomically claim the right to inject into `pid`. The first loader to reach a given
// pid creates the lock (O_CREAT|O_EXCL) and proceeds; a later one sees it and skips, so the worker
// is never double-loaded. An existing lock is reclaimed only when a FINALIZED transaction has a
// definite marker-bearing process-start mismatch (the same pid now belongs to a new launch).
// Legacy/untyped finalized records and all QUARANTINED
// partial/in-flight transactions, age, and foreground loss never authorize reclaim. Returns
// CLAIMED for a newly acquired lock, ALREADY for an unreconciled existing/racing claim, and ERROR
// for identity/filesystem failures.
static int claim_inject_under_guard(int pid, uint64_t expected_token, uint64_t* lock_token_out) {
  char path[GTAV_INJECT_LOCK_PATH_MAX];
  int fd;
  uint64_t lock_token = 0;
  uint64_t verified_lock_token = 0;
  if (lock_token_out == NULL) {
    return GTAV_INJECT_CLAIM_ERROR;
  }
  *lock_token_out = 0;
  if (read_bound_process_start_token(pid, expected_token, "lock claim", &lock_token) != 0) {
    return GTAV_INJECT_CLAIM_ERROR;
  }
  gtav_inject_lock_path(path, sizeof(path), pid);
  fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0644);
  if (fd < 0) {
    if (errno != EEXIST) {
      gtav_logf("inject: cannot create lock %s: errno=%d", path, errno);
      return GTAV_INJECT_CLAIM_ERROR;
    }
    // Foreground loss is not proof that this pid/instance died. Reclaim authority comes only from
    // a definite typed process-start mismatch; all same/unknown identity cases remain quarantined.
    int live = -1;
    long age = inject_lock_age_seconds(path);
    int age_errno = age < 0 ? errno : 0;
    if (age < 0) {
      if (age_errno != ENOENT) {
        gtav_logf("inject: cannot stat existing lock %s: errno=%d", path, age_errno);
        return GTAV_INJECT_CLAIM_ERROR;
      }
      // The lock vanished between the failed O_EXCL create and stat. Retry exactly once: success
      // means we own it; EEXIST means another loader won the race; anything else is a real error.
      fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0644);
      if (fd >= 0) {
        goto claimed;
      }
      if (errno == EEXIST) {
        return GTAV_INJECT_CLAIM_ALREADY;
      }
      gtav_logf("inject: cannot claim vanished lock %s: errno=%d", path, errno);
      return GTAV_INJECT_CLAIM_ERROR;
    }
    unsigned char lock_state = 0;
    uint64_t prev = 0;
    int record_ok = gtav_inject_lock_read_record(path, &lock_state, &prev) == 0;
    int record_finalized = record_ok &&
                           (lock_state == GTAV_INJECT_LOCK_STATE_FINALIZED ||
                            lock_state == GTAV_INJECT_LOCK_STATE_MANUAL_FINALIZED) &&
                           (prev & GTAV_INJECT_PROCESS_START_TOKEN_MARKER) != 0;
    // Unknown/incomplete/quarantined records fail closed like a token match. A definite nonzero
    // typed process-start difference authorizes reclaim only after the prior transaction published
    // I/M. An in-flight or partial map must remain quarantined across a same-pid transition.
    int token_matches = (!record_finalized || prev == 0 || prev == lock_token) ? 1 : 0;
    if (!record_ok) {
      gtav_logf("inject: lock %s has no complete recognized record; retaining fail-closed", path);
    } else if ((lock_state == GTAV_INJECT_LOCK_STATE_FINALIZED ||
                lock_state == GTAV_INJECT_LOCK_STATE_MANUAL_FINALIZED ||
                lock_state == GTAV_INJECT_LOCK_STATE_LEGACY) &&
               !record_finalized) {
      gtav_logf("inject: lock %s uses a legacy/untyped finalized record; retaining fail-closed",
                path);
    }
    if (!gtav_inject_lock_is_stale(live, age, GTAV_INJECT_LOCK_STALE_SECONDS, token_matches)) {
      return GTAV_INJECT_CLAIM_ALREADY;  // live worker owns this instance; health not reconciled
    }
    gtav_logf("reclaiming stale inject lock %s (live=%d age=%lds start=0x%llx->0x%llx)", path, live,
              age, (unsigned long long)prev, (unsigned long long)lock_token);
    if (unlink(path) != 0 && errno != ENOENT) {
      gtav_logf("inject: cannot remove stale lock %s: errno=%d", path, errno);
      return GTAV_INJECT_CLAIM_ERROR;
    }
    fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) {
      if (errno == EEXIST) {
        return GTAV_INJECT_CLAIM_ALREADY;  // lost the race; never treat it as our success
      }
      gtav_logf("inject: cannot reclaim lock %s: errno=%d", path, errno);
      return GTAV_INJECT_CLAIM_ERROR;
    }
  }
claimed:
  close(fd);
  if (read_bound_process_start_token(pid, expected_token, "lock publish", &verified_lock_token) !=
          0 ||
      verified_lock_token != lock_token) {
    // Keep the O_EXCL main lock as a fail-closed quarantine. It is not safe to publish either
    // process generation after the identity crossed while stale-lock reclamation was in progress.
    gtav_logf("inject: process-start identity changed before quarantine publish; refusing map");
    return GTAV_INJECT_CLAIM_ERROR;
  }
  if (gtav_inject_lock_write_token(pid, lock_token) != 0) {
    // The O_EXCL file remains in place. Treat its unknown/partial contents as a permanent
    // quarantine rather than mapping without a durable guard.
    gtav_logf("inject: cannot initialize verified quarantine record %s; refusing map", path);
    return GTAV_INJECT_CLAIM_ERROR;
  }
  *lock_token_out = lock_token;
  return GTAV_INJECT_CLAIMED;
}

// Serialize the entire claim/map/finalize transaction for one pid. Unlike the main worker lock,
// this mutex is never lease-reclaimed: if a loader dies while ownership is ambiguous, leaving the
// guard behind is safer than permitting a second loader to ABA-unlink a newly-created quarantine.
// CLAIMED deliberately keeps the guard; run_inject releases it only after a durable Q/I/M record
// (or a proven pre-allocation failure) represents the outcome.
static int claim_inject(int pid, uint64_t expected_token, uint64_t* lock_token_out) {
  char guard_path[GTAV_INJECT_LOCK_PATH_MAX];
  int fd;
  int rc;
  gtav_inject_claim_guard_path(guard_path, sizeof(guard_path), pid);
  fd = open(guard_path, O_CREAT | O_EXCL | O_WRONLY, 0644);
  if (fd < 0) {
    if (errno == EEXIST) {
      // The owner can still abort a pre-inject Q or transition Q->I/M, so no main-lock snapshot is
      // terminal while this mutex exists. Always report BUSY and retry after it disappears; only
      // then may claim_inject_under_guard classify the canonical record as ALREADY or reclaim it.
      gtav_logf("inject: transaction guard active for pid=%d; retry after owner publishes outcome",
                pid);
      return GTAV_INJECT_CLAIM_BUSY;
    }
    gtav_logf("inject: cannot create transaction guard %s: errno=%d", guard_path, errno);
    return GTAV_INJECT_CLAIM_ERROR;
  }
  close(fd);
  if (lock_token_out == NULL) {
    unlink(guard_path);
    return GTAV_INJECT_CLAIM_ERROR;
  }
  *lock_token_out = 0;
  rc = claim_inject_under_guard(pid, expected_token, lock_token_out);
  if (rc != GTAV_INJECT_CLAIMED) {
    unlink(guard_path);  // no mapping began; no ownership ambiguity remains
  }
  return rc;
}

static void release_claim_guard(int pid) {
  char path[GTAV_INJECT_LOCK_PATH_MAX];
  gtav_inject_claim_guard_path(path, sizeof(path), pid);
  unlink(path);
}

// Release the transaction mutex only if the canonical main lock still carries a complete state that
// blocks same-instance retries. If the file vanished or was replaced, retain the mutex as the final
// PID-wide quarantine; a healthy mapped worker without any guard must never be reported as safely
// re-injectable.
static void release_claim_guard_if_protected(int pid, uint64_t expected_lock_token) {
  char lock_path[GTAV_INJECT_LOCK_PATH_MAX];
  char guard_path[GTAV_INJECT_LOCK_PATH_MAX];
  unsigned char state = 0;
  uint64_t token = 0;
  gtav_inject_lock_path(lock_path, sizeof(lock_path), pid);
  if (gtav_inject_lock_read_record(lock_path, &state, &token) == 0 &&
      (state == GTAV_INJECT_LOCK_STATE_QUARANTINED || state == GTAV_INJECT_LOCK_STATE_FINALIZED ||
       state == GTAV_INJECT_LOCK_STATE_MANUAL_FINALIZED) &&
      (token & GTAV_INJECT_PROCESS_START_TOKEN_MARKER) != 0 && token == expected_lock_token) {
    release_claim_guard(pid);
    return;
  }
  gtav_inject_claim_guard_path(guard_path, sizeof(guard_path), pid);
  gtav_logf("inject: retaining transaction guard %s; canonical lock is missing/foreign",
            guard_path);
}

// Drop our claim only after a proven pre-allocation failure. Once an image may exist, or in the
// external frame-hook lane whose eboot jump outlives worker shutdown, the lock is retained until a
// different process-start token proves game relaunch. App id is still checked independently so a
// same-pid replacement can never make us delete the prior transaction's quarantine.
static void release_inject_if_owned(int pid, uint64_t expected_token,
                                    uint64_t expected_lock_token) {
  char path[GTAV_INJECT_LOCK_PATH_MAX];
  unsigned char state = 0;
  uint64_t stored_token = 0;
  uint64_t current_lock_token = 0;
  gtav_inject_lock_path(path, sizeof(path), pid);
  if (read_bound_process_start_token(pid, expected_token, "lock release", &current_lock_token) !=
          0 ||
      current_lock_token != expected_lock_token ||
      gtav_inject_lock_read_record(path, &state, &stored_token) != 0 ||
      state != GTAV_INJECT_LOCK_STATE_QUARANTINED || stored_token != expected_lock_token) {
    gtav_logf(
        "inject: retaining lock %s; ownership changed/unknown app=0x%llx "
        "start=0x%llx->0x%llx",
        path, (unsigned long long)expected_token, (unsigned long long)expected_lock_token,
        (unsigned long long)current_lock_token);
    return;
  }
  unlink(path);
}
#endif

#endif  // GTAV_MENU_PAYLOAD_INJECT
