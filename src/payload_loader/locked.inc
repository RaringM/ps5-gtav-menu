// Included by main.c; keeps the loader in one translation unit.
//
// The locked-code lane (gtavmenu/locked_game.h): PS5 firmware 14.40 and newer can lock a game's
// code against reading and writing. The build is then recognised by two script-thread vtables, the
// worker goes into shared memory, and its frame hook is the vtable entry of scrThread::Run in place
// of a jump.

#if GTAV_LOADER_UNIVERSAL
#ifndef GTAV_LOCKED_REMOTE_WAIT_USEC
#define GTAV_LOCKED_REMOTE_WAIT_USEC 20000000ul
#endif
#ifndef GTAV_LOCKED_REMOTE_POLL_USEC
#define GTAV_LOCKED_REMOTE_POLL_USEC 500000ul
#endif

// Same layout as the worker's GtavScriptRunHook (src/module/frame_hook.c).
typedef struct LoaderScriptRunHook {
  uint64_t original;
  uint32_t thread_state_offset;
  uint32_t thread_handler_offset;
  uint32_t code_locked;
  uint32_t reserved;
} LoaderScriptRunHook;

static const char* g_locked_refusal;

// 1 when all entries are the pinned ones, 0 when not (*empty: they are all still zero), -1
// unreadable.
static int locked_vtable_matches(int pid, uintptr_t vtable, const uintptr_t* expected, int* empty) {
  uint64_t entries[GTAV_SCRIPT_RUN_ENTRIES] = {0};
  int same = 1, zeros = 1;
  if (!vtable || gtav_proc_read_nostop(pid, vtable, entries, sizeof(entries)) != 0) return -1;
  for (size_t i = 0; i < GTAV_SCRIPT_RUN_ENTRIES; ++i) {
    if (!expected[i] || entries[i] != expected[i]) same = 0;
    if (entries[i]) zeros = 0;
  }
  if (zeros) *empty = 1;
  return same;
}

static int locked_profile_matches(int pid, const GtavLoaderTargetProfile* profile, int* empty) {
  const GtavScriptRunPin* run = &profile->script_run;
  const int derived = locked_vtable_matches(pid, run->vtable, run->entries, empty);
  if (derived < 0) return -1;
  const int base = locked_vtable_matches(pid, run->base_vtable, run->base_entries, empty);
  if (base < 0) return -1;
  gtav_logf("build detect: code is locked; %s script vtables %s", profile->pin.target_id,
            derived && base ? "match" : "differ");
  return derived && base;
}

// Shared memory in place of the cave's mapping. Needs kstuff, which may still be starting.
static int locked_acquire_region(int pid, uint64_t* base_out, uint64_t* reserved_out) {
  const size_t size = (size_t)(GTAV_LOADER_CAVE_ALLOC);
  unsigned long waited = 0;
  uintptr_t base = 0;
  g_locked_refusal = "GTAVMenu could not share memory with the game. The menu was not started.";
  while (!gtav_locked_remote_ready(pid)) {
    if (waited >= GTAV_LOCKED_REMOTE_WAIT_USEC) {
      g_locked_refusal =
          "GTAVMenu needs kstuff for this copy: the console locks its code. The menu was not "
          "started.";
      gtav_logf("locked: kstuff's remote system call does not answer; nothing was changed");
      return -1;
    }
#if GTAV_PAYLOAD_PERSISTENT
    if (daemon_wait_interruptible(GTAV_LOCKED_REMOTE_POLL_USEC) != 0) return -1;
#else
    usleep((useconds_t)GTAV_LOCKED_REMOTE_POLL_USEC);
#endif
    waited += GTAV_LOCKED_REMOTE_POLL_USEC;
    if (!loader_instance_token_matches(pid, g_loader_profile_token, "kstuff wait")) return -1;
  }
  if (!loader_instance_token_matches(pid, g_loader_profile_token, "shared region")) return -1;
  if (gtav_locked_region_create(pid, size, &base) != 0) {
    gtav_logf("locked: no shared region: %s", gtav_locked_error());
    return -1;
  }
  g_locked_refusal = NULL;
  *base_out = base;
  *reserved_out = size;
  gtav_logf("locked: 0x%lx (%zu bytes) shared with pid=%d", (unsigned long)base, size, pid);
  return 0;
}

// The one executable segment, which must have its 16 KiB pages to itself.
static int locked_code_segment(const uint8_t* elf, size_t len, uint64_t* start_out,
                               uint64_t* size_out) {
  uint64_t table, start = 0, end = 0;
  uint16_t entry_size, count;
  if (len < 0x40) return -1;
  memcpy(&table, elf + 0x20, sizeof(table));
  memcpy(&entry_size, elf + 0x36, sizeof(entry_size));
  memcpy(&count, elf + 0x38, sizeof(count));
  if (entry_size < 56 || table > len || (uint64_t)entry_size * count > len - table) return -1;
  for (int pass = 0; pass < 2; ++pass) {
    for (uint16_t i = 0; i < count; ++i) {
      const uint8_t* row = elf + table + (uint64_t)i * entry_size;
      uint32_t kind, flags;
      uint64_t address, size;
      memcpy(&kind, row, sizeof(kind));
      memcpy(&flags, row + 4, sizeof(flags));
      memcpy(&address, row + 16, sizeof(address));
      memcpy(&size, row + 40, sizeof(size));
      if (kind != 1 || !size) continue;
      if (size > UINT32_MAX || address > UINT32_MAX) return -1;
      if (pass == 0 && (flags & 1u)) {
        if (end || address % 0x4000u) return -1;
        start = address;
        end = (address + size + 0x3fffu) & ~0x3fffull;
      } else if (pass == 1 && !(flags & 1u) && address < end && address + size > start) {
        return -1;
      }
    }
  }
  if (!end) return -1;
  *start_out = start;
  *size_out = end - start;
  return 0;
}

static int locked_put_original_back(int pid, uintptr_t slot, uint64_t thunk, uint64_t original) {
  uint64_t now = 0;
  for (int attempt = 0; attempt < 6; ++attempt) {
    if (attempt) usleep(150000);
    if (gtav_proc_read_nostop(pid, slot, &now, sizeof(now)) != 0) continue;
    if (now == original) return 0;
    if (now != thunk) {
      gtav_logf("locked: 0x%lx holds 0x%llx, neither ours nor the game's; left alone",
                (unsigned long)slot, (unsigned long long)now);
      return -1;
    }
    if (gtav_locked_replace_pointer(pid, slot, thunk, original) != 0)
      gtav_logf("locked: restoring 0x%lx: %s", (unsigned long)slot, gtav_locked_error());
  }
  return -1;
}

// Tell the worker how it is hooked, make its code run-only, then point the vtable entry at it.
// Until the last step the game does not know the worker exists.
static int locked_install_hook(int pid, uint64_t expected_token, uintptr_t base, const uint8_t* elf,
                               size_t len, size_t image_size, LoaderResidentInstall* resident) {
  const GtavScriptRunPin* run = &g_loader_profile->script_run;
  const LoaderScriptRunHook hook = {run->entries[GTAV_SCRIPT_RUN_ENTRY], run->thread_state_offset,
                                    run->thread_handler_offset, 1u, 0u};
  const uintptr_t slot = run->vtable + GTAV_SCRIPT_RUN_ENTRY * sizeof(uint64_t);
  uint64_t hook_off = 0, thunk_off = 0, code_start = 0, code_size = 0, thunk = 0, now = 0;
  LoaderScriptRunHook check;
  int empty = 0;

  if (gtav_elf_symbol_value(elf, len, "gtav_script_run_hook", &hook_off) != 0 ||
      gtav_elf_symbol_value(elf, len, "gtav_script_run_thunk_value", &thunk_off) != 0 ||
      !loader_image_contains(base, image_size, base + (uintptr_t)hook_off, sizeof(hook)) ||
      !loader_image_contains(base, image_size, base + (uintptr_t)thunk_off, sizeof(thunk)) ||
      locked_code_segment(elf, len, &code_start, &code_size) != 0) {
    gtav_logf("locked: the worker has no script-run hook or no code segment of its own");
    return -1;
  }
  if (gtav_proc_read(pid, base + (uintptr_t)hook_off, &check, sizeof(check)) != 0 ||
      check.original || check.code_locked ||
      gtav_proc_read(pid, base + (uintptr_t)thunk_off, &thunk, sizeof(thunk)) != 0 ||
      thunk < base + code_start || thunk >= base + code_start + code_size ||
      gtav_proc_write(pid, base + (uintptr_t)hook_off, &hook, sizeof(hook)) != 0 ||
      gtav_proc_read(pid, base + (uintptr_t)hook_off, &check, sizeof(check)) != 0 ||
      memcmp(&check, &hook, sizeof(hook)) != 0) {
    gtav_logf("locked: the worker's hook block is not as built: %s", gtav_proc_last_error());
    return -1;
  }
  if (gtav_locked_region_run_only(pid, base + (uintptr_t)code_start, (size_t)code_size) != 0) {
    gtav_logf("locked: %s", gtav_locked_error());
    return -1;
  }
  if (!loader_target_is_live(pid) ||
      !loader_instance_token_matches(pid, expected_token, "script-run hook") ||
      locked_profile_matches(pid, g_loader_profile, &empty) != 1)
    return -1;
#if GTAV_PAYLOAD_PERSISTENT
  if (daemon_wait_interruptible(0) != 0) return -1;
#endif
  resident->code_locked = 1;
  resident->run_slot = slot;
  resident->run_original = hook.original;
  resident->run_thunk = thunk;
  if (gtav_locked_replace_pointer(pid, slot, hook.original, thunk) != 0 ||
      gtav_proc_read_nostop(pid, slot, &now, sizeof(now)) != 0 || now != thunk) {
    gtav_logf("locked: hooking 0x%lx failed: %s", (unsigned long)slot, gtav_locked_error());
    const int restored = locked_put_original_back(pid, slot, thunk, hook.original);
    gtav_logf("locked: the game's own pointer is %s",
              restored == 0 ? "in place" : "NOT confirmed; close the game");
    return -1;
  }
  gtav_logf("locked: script-run hook installed slot=0x%lx 0x%llx -> 0x%llx", (unsigned long)slot,
            (unsigned long long)hook.original, (unsigned long long)thunk);
  return 0;
}
#endif
