// Work repeated every tick: held toggles, vehicle and player upkeep, and frame-hook telemetry.
//
// Source fragment of features.cpp.

// Per-tick work, split out of gtav_features_worker_tick for readability. Order is
// load-bearing (see the call site): telemetry, then player re-assertions, then the
// per-vehicle re-assertions -- do not reorder. Defined below; forward-declared here.
static void tick_frame_hook_telemetry(void);
static void tick_player_toggles(void);
static void tick_vehicle_toggles(int v);

// The per-tick "held" toggle re-assertions (god mode, vehicle god/health/grip, nitro/brake,
// auto-heal, wanted lock, movement multipliers, ...). Every native below resolves a script
// handle to a LIVE engine entity and walks/mutates it, so this MUST run on the game/script
// thread, serialized against the engine's own writers. Off the game thread it races the
// entity lifecycle and faults on a transiently-null internal sub-pointer during respawns /
// cutscenes / SP<->MP transitions -- the intermittent in-gameplay SIGSEGV this lane caused.
static void apply_held_toggles(void) {
  if (!has_core_player_natives()) return;
  tick_player_toggles();
  // Vehicle toggles all act on the current vehicle, so resolve it ONCE (re-resolving handles
  // the player switching cars) and reuse it -- one GET_VEHICLE_PED_IS_IN call instead of one
  // per feature. v==0 means on foot, and every vehicle native is guarded on it.
  if (g_vehicle_god_enabled || g_nitro_enabled || g_engine_on_enabled || g_keep_clean_enabled ||
      g_keep_repaired_enabled || g_stick_to_ground_enabled || g_drift_mode_enabled ||
      g_super_brake_enabled || g_cruise_control_enabled || g_slippery_enabled) {
    int v = current_vehicle_strict();
    tick_vehicle_toggles(v);
  }
}

#if GTAV_MENU_ENABLE_FRAME_HOOK
// Game-thread driver for the held-toggle re-assertions, run from gtav_features_game_thread_tick
// on the PLAYER_PED_ID frame hook (valid script context). The hook fires many times per
// rendered frame, so collapse to a single re-assertion per frame with GET_FRAME_COUNT: the
// speed-ramp toggles (nitro / super-brake) are cadence-sensitive and would slam to their cap
// otherwise, and the idempotent setters are simply wasteful to repeat thousands of times a
// second inside the hook's drain critical section.
static void reassert_toggles_game_thread(void) {
  if (g_n.get_frame_count) {
    static uint32_t s_last_frame;
    const uint32_t frame = invoke_return<uint32_t>(g_n.get_frame_count);
    if (frame == s_last_frame) return;  // already re-asserted this frame
    s_last_frame = frame;
  }
#if GTAV_MENU_ENABLE_VEHICLE_CLASSES
  // Vehicle-class cache: built here on the game/script thread (valid context) the first
  // frame the hook fires, so the spawner class filter never calls
  // GET_VEHICLE_CLASS_FROM_NAME from the scePad worker (which dereferences a null script
  // context on 01.010.002). No-op after the first build.
  warm_vehicle_class_cache_game_thread();
#endif
  apply_held_toggles();
}
#endif

extern "C" void gtav_features_set_menu_open(int menu_open) {
  // Called from gtav_menu_set_visible the instant visibility flips, so the game-thread
  // input-suppression predicate (weapon_fx.inc / noclip.inc read g_menu_open) is current on
  // the open/close frame itself rather than a worker tick later.
  g_menu_open = menu_open ? 1 : 0;
}

extern "C" void gtav_features_set_wardrobe_cam_active(int active) {
  // Worker writes this each tick from the open-submenu state (native_bridge worker tick); the
  // game-thread wardrobe-cam driver reads it. Plain volatile store -> thread-safe.
  g_wardrobe_cam_active = active ? 1 : 0;
}

extern "C" void gtav_features_worker_tick(int menu_visible) {
  // Mirror menu visibility for the game-thread noclip driver (it has no parameter and must
  // stand down while the menu is open). Set before any early return so it stays fresh.
  g_menu_open = menu_visible;
#if defined(GTAV_MENU_ENABLE_SCRIPT_GLOBALS) && GTAV_MENU_ENABLE_SCRIPT_GLOBALS
  // Skip-Prologue: while armed, stamp the prologue's flow-completion flags every worker
  // tick (BEFORE the native-readiness gate, so it runs during a story load). The gate
  // f_330[53] is one of a diff-derived candidate set; stamping all of them replicates the
  // post-prologue flag state and re-stamping wins the flow-controller's launch read on a
  // reload. Null-guarded plain stores; no native, safe off the game thread.
  if (g_prologue_skip_armed && (uintptr_t)GTAV_GLOBALS_BASE_ADDR != 0) {
    static const uint32_t kPrologueCandidates[] = GTAV_PROLOGUE_GLOBAL_CANDIDATES;
    for (unsigned i = 0; i < sizeof(kPrologueCandidates) / sizeof(kPrologueCandidates[0]); ++i) {
      if (kPrologueCandidates[i] != 0u)
        gtav_script_write_global((uintptr_t)GTAV_GLOBALS_BASE_ADDR, kPrologueCandidates[i], 1);
    }
  }
#endif
  tick_frame_hook_telemetry();
  // Custom Packs page: advance the one-press pack load (worker side; enqueues main-thread steps).
  pack_autoload_tick();
  // Host retail export: write a finished main-thread read (custom_retail_export.inc).
  retail_export_tick();
#if !GTAV_MENU_ENABLE_FRAME_HOOK
  // No game-thread frame-hook lane in this build, so fall back to re-asserting the held
  // toggles here on the worker. This is the historical lane and is NOT transition-safe (the
  // re-assertion natives walk live engine entities the game thread frees/rebuilds across state
  // changes). The shipped live menu always has the frame hook and re-asserts on the game/script
  // thread instead -- see reassert_toggles_game_thread / gtav_features_game_thread_tick. With
  // native features compiled in, reaching this line requires GTAV_MENU_ALLOW_WORKER_REASSERT=1
  // (the build-time guard at the top of this file otherwise hard-errors the combination); in the
  // inert / host-test builds there is no resolved native table, so apply_held_toggles is a no-op.
  apply_held_toggles();
#endif
}

// Re-assert the per-vehicle held toggles on the current vehicle handle `v` (0 = on foot).
// Runs from the game-thread frame-hook tick via apply_held_toggles (see
// reassert_toggles_game_thread). The "modify-existing" natives below do not allocate, but they
// still walk the live CVehicle, so they belong on the game/script thread, not the scePad
// worker -- the "(worker-safe)" notes below mean only "does not allocate", not "thread-safe".
static void tick_vehicle_toggles(int v) {
  // Vehicle God Mode: reassert invincibility on the current vehicle.
  if (v && g_vehicle_god_enabled && g_n.set_entity_invincible) {
    invoke_void(g_n.set_entity_invincible, v, 1);
  }
  // Nitro on Horn: while the horn is held, re-drive the vehicle's forward speed toward a hard
  // cap. SET_VEHICLE_FORWARD_SPEED only modifies an existing entity (no allocation). Reading
  // GET_ENTITY_SPEED and nudging up with an absolute clamp means it ramps quickly then
  // plateaus; the caller frame-gates this to one application per rendered frame (GET_FRAME_COUNT)
  // so it cannot run away at the hook's many-fires-per-frame rate. Releasing the horn returns
  // to normal physics.
  if (v && g_nitro_enabled && g_n.set_vehicle_forward_speed && g_n.get_entity_speed &&
      g_n.is_control_pressed &&
      invoke_return<int>(g_n.is_control_pressed, 0, GTAV_NITRO_HORN_CONTROL)) {
    // INPUT_VEH_HORN (control id 86), pad index 0.
    const NitroProfile& profile = current_nitro_profile();
    float speed = invoke_return<float>(g_n.get_entity_speed, v);
    float target = speed + profile.step_mps;
    if (target > profile.max_mps) target = profile.max_mps;
    invoke_void(g_n.set_vehicle_forward_speed, v, target);
  }
  // Super Brake: while the brake control is held, scale forward speed down toward zero
  // each frame so the car stops hard but smoothly. SET_VEHICLE_FORWARD_SPEED is
  // modify-existing (no allocation), same lane as Nitro above. Releasing the brake returns
  // to normal physics. Read the brake via IS_DISABLED_CONTROL_PRESSED as well so it still
  // works while the menu disables controls (see disabled-control read gotcha).
  //
  // The brake control (72) is ALSO the reverse control, and GET_ENTITY_SPEED is unsigned, so
  // a blind SET_VEHICLE_FORWARD_SPEED(v, speed * RETAIN) sets a POSITIVE forward speed every
  // frame and pins the car -- the player can brake to a stop but can never reverse. Gate the
  // bleed on the car actually moving FORWARD, recovered from the per-frame position delta
  // projected onto the car's facing (fwd = (-sin h, cos h), the engine's heading convention).
  if (v && g_super_brake_enabled && g_n.set_vehicle_forward_speed && g_n.get_entity_speed &&
      g_n.is_control_pressed) {
    // INPUT_VEH_BRAKE (control id 72), pad index 0.
    int braking = invoke_return<int>(g_n.is_control_pressed, 0, GTAV_SUPER_BRAKE_CONTROL);
    if (!braking && g_n.is_disabled_control_pressed) {
      braking = invoke_return<int>(g_n.is_disabled_control_pressed, 0, GTAV_SUPER_BRAKE_CONTROL);
    }
    // Default permissive only when we cannot read direction (coords/heading natives missing) so
    // the feature still hard-stops in a degraded build; the live build always resolves both.
    int moving_forward = 1;
    if (g_n.get_entity_coords && g_n.get_entity_heading) {
      Vec3 cur = invoke_vector(g_n.get_entity_coords, v, 1);
      // No prior sample (just entered the car / first frame) or an implausible jump (teleport,
      // car switch) -> direction is unknown this frame; don't force a forward speed.
      moving_forward = 0;
      if (g_super_brake_have_prev) {
        const float dx = cur.x - g_super_brake_prev_x;
        const float dy = cur.y - g_super_brake_prev_y;
        if (dx * dx + dy * dy < 100.0f) {  // < 10 m in one frame: a real driving delta
          const float h = invoke_return<float>(g_n.get_entity_heading, v) * GTAV_FEAT_DEG2RAD;
          const float fwd_x = -feat_sinf(h);
          const float fwd_y = feat_cosf(h);
          moving_forward = (dx * fwd_x + dy * fwd_y) > GTAV_SUPER_BRAKE_FWD_EPS;
        }
      }
      g_super_brake_prev_x = cur.x;
      g_super_brake_prev_y = cur.y;
      g_super_brake_have_prev = 1;
    }
    if (braking && moving_forward) {
      float speed = invoke_return<float>(g_n.get_entity_speed, v);
      invoke_void(g_n.set_vehicle_forward_speed, v, speed * GTAV_SUPER_BRAKE_RETAIN);
    }
  } else {
    // Not braking-eligible this frame (toggle off / on foot / natives missing): drop the
    // tracked sample so re-entering a vehicle can't project a stale, far-away delta.
    g_super_brake_have_prev = 0;
  }
  // Cruise Control: pin the current vehicle to the selected forward speed. If the player is
  // not in a vehicle, the caller passes v=0 and the toggle simply idles until they enter one.
  if (v && g_cruise_control_enabled && g_n.set_vehicle_forward_speed) {
    invoke_void(g_n.set_vehicle_forward_speed, v, selected_cruise_speed_mps());
  }
  // Engine Always On: keep the current vehicle's engine running (e.g. so it never
  // stalls). Modify-existing-entity native, worker-safe.
  if (v && g_engine_on_enabled && g_n.set_vehicle_engine_on) {
    invoke_void(g_n.set_vehicle_engine_on, v, 1, 1, 0);
  }
  // Keep Vehicle Clean: hold the dirt level at zero.
  if (v && g_keep_clean_enabled && g_n.set_vehicle_dirt_level) {
    invoke_void(g_n.set_vehicle_dirt_level, v, 0.0f);
  }
  // Keep Repaired: two layers.
  //  1) Pin engine/body/petrol-tank health to full every tick. These are plain field
  //     stores (like SET_VEHICLE_DIRT_LEVEL) and catch health loss that leaves no visual
  //     mark (engine shot, overheat) -- but they CANNOT undo body deformation or an
  //     "engine destroyed / on fire" latch.
  //  2) Run the full CVehicle::Fix (SET_VEHICLE_FIXED) to recover those states. Fix is a
  //     damage/deformation/fragment rebuild that deadlocks the console when hammered off
  //     the worker thread, so it is compiled ONLY into the game-thread frame-hook lane
  //     (this tick runs in valid script context there) and gated on actual damage so it
  //     does not rebuild a pristine car every frame. Because the health pin above masks
  //     the health fields, the gate reads GET_DOES_VEHICLE_HAVE_DAMAGE_DECALS -- the one
  //     damage signal the pin does not touch. A light throttle caps the rebuild rate.
  if (v && g_keep_repaired_enabled) {
    if (g_n.set_vehicle_engine_health) {
      invoke_void(g_n.set_vehicle_engine_health, v, GTAV_VEHICLE_FULL_HEALTH);
    }
    if (g_n.set_vehicle_petrol_tank_health) {
      invoke_void(g_n.set_vehicle_petrol_tank_health, v, GTAV_VEHICLE_FULL_HEALTH);
    }
    if (g_n.set_vehicle_body_health) {
      invoke_void(g_n.set_vehicle_body_health, v, GTAV_VEHICLE_FULL_HEALTH);
    }
#if GTAV_MENU_ENABLE_FRAME_HOOK
    // Game-thread-only: full Fix recovery for deformation / engine-destroyed states.
    if (g_n.set_vehicle_fixed && g_n.get_does_vehicle_have_damage_decals) {
      static uint32_t s_repair_tick;
      if ((s_repair_tick++ % 5u) == 0u &&  // ~12 Hz check (frame hook is ~60 Hz)
          invoke_return<int>(g_n.get_does_vehicle_have_damage_decals, v)) {
        invoke_void(g_n.set_vehicle_fixed, v);
        if (g_n.set_vehicle_undriveable) invoke_void(g_n.set_vehicle_undriveable, v, 0);
      }
    }
#endif
  }
  // Drift Mode: cut the current vehicle's grip so it slides under throttle, but only
  // once it is rolling -- at a standstill full grip makes the wheels spin without
  // moving (see drift_reduce_grip_now). SET_VEHICLE_REDUCE_GRIP is a modify-existing
  // field store (worker-safe). Re-asserted each tick so it tracks speed and follows the
  // player across car swaps.
  if (v && g_drift_mode_enabled && g_n.set_vehicle_reduce_grip) {
    invoke_void(g_n.set_vehicle_reduce_grip, v, drift_reduce_grip_now(v));
  }
  // Slippery Roads: constant reduced grip (ice physics) regardless of speed -- distinct from
  // Drift's speed-gated grip. Re-asserted each tick so it tracks car swaps. If both are on, this
  // wins (last writer per frame), which is the more-slippery behaviour the user asked for.
  if (v && g_slippery_enabled && g_n.set_vehicle_reduce_grip) {
    invoke_void(g_n.set_vehicle_reduce_grip, v, 1);
  }
  // Stick to Ground: keep the car on its wheels when it leaves the road. Only snap when
  // the vehicle sits within a sensible height BAND above the ground below it, and throttle
  // so a jump isn't re-snapped every tick. SET_VEHICLE_ON_GROUND_PROPERLY is modify-existing
  // (worker-safe).
  //   - Below MIN: normal driving / suspension travel / small bumps -> leave it alone so we
  //     don't fight the suspension (the old 1.5 m floor still jittered on rough roads).
  //   - Above MAX: GET_GROUND_Z reports the terrain UNDER an overpass/bridge, so a car
  //     driving on an elevated road reads as "tens of metres airborne" and the old code
  //     yanked it down through the structure -- the main source of the buggy/inconsistent
  //     feel. Treat an implausibly large gap as a false reading and skip the snap.
  if (v && g_stick_to_ground_enabled && g_n.set_vehicle_on_ground_properly) {
    static const float kStickMinAirborneM = 2.0f;  // ignore suspension travel / bumps
    static const float kStickMaxAirborneM = 8.0f;  // beyond this it's an overpass false read
    static uint32_t s_stick_tick;
    if ((s_stick_tick++ % 6u) == 0u) {  // ~15 Hz check
      bool snap = false;
      if (g_n.get_entity_coords && g_n.get_ground_z_for_3d_coord) {
        Vec3 p = invoke_vector(g_n.get_entity_coords, v, 1);
        float gz = 0.0f;
        // GET_GROUND_Z_FOR_3D_COORD(x, y, z, groundZ*, ignoreWater, p5) writes ground Z through a
        // float* out-param; the NativeArg ABI passes it as a pushed pointer arg. Returns BOOL
        // (0 = no ground). Pass all 6 args -- p5 was omitted (relied on the slot being zeroed).
        int found = invoke_return<int>(g_n.get_ground_z_for_3d_coord, p.x, p.y, p.z,
                                       (uint64_t)(uintptr_t)&gz, 0, 0);
        // No ground (over water/void) -> don't yank the car down.
        const float gap = p.z - gz;
        snap = found && gap > kStickMinAirborneM && gap < kStickMaxAirborneM;
      }
      if (snap) invoke_void(g_n.set_vehicle_on_ground_properly, v);
    }
  }
}

static void tick_frame_hook_telemetry(void) {
#if GTAV_MENU_ENABLE_FRAME_HOOK
  // Periodic fire-rate telemetry so the live test can confirm the hooked native
  // is actually called every frame (call_count climbing) and see job throughput.
  // The (+N/report) deltas are the per-report heartbeat: at the default ~60-tick
  // report cadence (~1s) they read directly as fires/sec and ctx-hits/sec -- the two
  // numbers that pick a steady, in-script-context per-frame hook target. A starved
  // target (e.g. DISABLE_CONTROL_ACTION idle) shows +0/report until the D-pad drives
  // the game's scripts; a true per-frame fn shows a steady non-zero delta while idle.
  static uint32_t s_hook_report_tick;
  static uint32_t s_prev_calls;
  static uint64_t s_prev_ctx_hits;
  gtav_patch_broker_tick(s_hook_report_tick, gtav_frame_hook_call_count(),
                         gtav_frame_hook_jobs_run());
  if ((s_hook_report_tick++ % 60u) == 0u) {
    GtavFrameHookProbeSnapshot probe{};
    gtav_frame_hook_probe_snapshot(&probe);
    const uint32_t calls = gtav_frame_hook_call_count();
    const uint32_t d_calls = calls - s_prev_calls;
    const uint64_t d_ctx = probe.calls_with_context - s_prev_ctx_hits;
    s_prev_calls = calls;
    s_prev_ctx_hits = probe.calls_with_context;
    // (+N) are the per-report deltas (see comment above): at the ~1s cadence they read
    // as fires/sec and ctx-hits/sec.
    //
    // Split across several events ON PURPOSE. A status event message is capped at
    // GTAV_MENU_STATUS_EVENT_LEN (80) and vsnprintf truncates silently, so a single
    // wide line loses its tail -- and, worse, cuts a hex field mid-number so the
    // surviving prefix still parses as a plausible (but wrong) value. That is exactly
    // what happened here: the pointer fields were reported as "fs=0x6f" / "fs=0x6fd",
    // which are the first 2-3 nibbles of a real 0x6fd......  TLS base surviving the cut
    // at 80 chars as the call counter grew a digit. A round of TLS "calibration" work
    // chased that artifact. Keep each line comfortably short, and put at most two
    // 64-bit hex fields on any one of them.
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "hook a=%d calls=%u (+%u) ctx+%llu jobs=%u",
                       gtav_frame_hook_is_active(), calls, d_calls, (unsigned long long)d_ctx,
                       gtav_frame_hook_jobs_run());
    // The detail lines go out far less often than the summary. The status event ring holds
    // GTAV_MENU_STATUS_EVENT_COUNT (16) slots: emitting five events every second evicts the
    // whole ring in ~3s, which hides exactly the feature results (spawn/weapon/skin outcomes)
    // an operator reads the ring for. One summary per second, the pointer detail every ~30s.
    if ((s_hook_report_tick % 1800u) == 0u) {
      gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE,
                         "frame hook ctx_hits=%llu (+%llu) ctx=0x%llx",
                         (unsigned long long)probe.calls_with_context, (unsigned long long)d_ctx,
                         (unsigned long long)probe.last_script_context);
      gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "frame hook fs=0x%llx rfs=0x%llx",
                         (unsigned long long)probe.last_fsbase,
                         (unsigned long long)probe.last_real_fsbase);
      gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "frame hook last_native=0x%llx nseq=%u",
                         (unsigned long long)gtavmenu::g_last_native_addr,
                         (unsigned)gtavmenu::g_last_native_seq);
    }
  }
#endif
}

// Drop the in-flight teleport entity onto the streamed ground at its destination XY, called
// from the teleport poll when the freeze is released. GET_GROUND_Z_FOR_3D_COORD casts DOWN from
// the probe point, so we probe from well above any terrain (a short descending ladder beats the
// native's occasional miss at extreme heights) and take the first hit. SNAP (waypoint /
// objective: no real Z) lands exactly on that ground; FLOOR (curated preset / saved location)
// raises only a Z that would otherwise sit below the ground, so an intentional rooftop or
// mountain height is preserved (the ground mesh under a rooftop is the street far below, so the
// max() keeps the roof). Over open water -- no solid ground -- we fall back to the water surface
// so the player lands on the sea instead of the seabed or mid-air; failing even that we leave
// the requested Z untouched. Self-guarding: if nothing resolves (e.g. the cell never streamed on
// a timeout release) the entity is simply unfrozen at its requested Z, the pre-clamp behaviour.
static void settle_teleport_onto_ground(void) {
  const uint64_t set_coords =
      g_n.set_entity_coords_no_offset ? g_n.set_entity_coords_no_offset : g_n.set_entity_coords;
  if (!set_coords || !g_n.get_ground_z_for_3d_coord) return;

  // Probe from the top down; the first height that resolves wins. Covers the tallest reachable
  // ground (Mt Chiliad ~800 m) with margin while still working down at sea level.
  static const float kProbeHeights[] = {1500.0f, 800.0f, 300.0f, 80.0f};
  float ground = 0.0f;
  int found = 0;
  for (unsigned i = 0; i < sizeof(kProbeHeights) / sizeof(kProbeHeights[0]); ++i) {
    float gz = 0.0f;
    // GET_GROUND_Z_FOR_3D_COORD(x, y, z, groundZ*, ignoreWater, p5): all 6 args; BOOL return.
    if (invoke_return<int>(g_n.get_ground_z_for_3d_coord, g_tp_x, g_tp_y, kProbeHeights[i],
                           (uint64_t)(uintptr_t)&gz, 0, 0)) {
      ground = gz;
      found = 1;
      break;
    }
  }

  const float off = g_tp_is_vehicle ? GTAV_TP_GROUND_OFFSET_VEHICLE : GTAV_TP_GROUND_OFFSET_PED;
  float final_z = g_tp_z;
  if (found) {
    const float on_ground = ground + off;
    // FLOOR never lowers the requested Z (keeps curated rooftops); SNAP places exactly on it.
    final_z = (g_tp_clamp == GTAV_TP_CLAMP_SNAP || on_ground > g_tp_z) ? on_ground : g_tp_z;
  } else if (g_n.get_water_height) {
    // No ground at this XY -> open water. Land on the surface (GET_WATER_HEIGHT(x,y,z,height*)).
    float wz = 0.0f;
    if (invoke_return<int>(g_n.get_water_height, g_tp_x, g_tp_y, g_tp_z + 1000.0f,
                           (uint64_t)(uintptr_t)&wz)) {
      final_z = wz + off;
    }
  }

  // Re-place at the resolved height. The no-offset setter takes one fewer trailing arg; mirror
  // every other call site's branch on which variant resolved.
  if (g_n.set_entity_coords_no_offset) {
    invoke_void(set_coords, g_tp_entity, g_tp_x, g_tp_y, final_z, 0, 0, 1);
  } else {
    invoke_void(set_coords, g_tp_entity, g_tp_x, g_tp_y, final_z, 0, 0, 0, 0);
  }
  // Seat a vehicle squarely on its wheels at the resolved height.
  if (g_tp_is_vehicle && g_n.set_vehicle_on_ground_properly) {
    invoke_void(g_n.set_vehicle_on_ground_properly, g_tp_entity);
  }
}

static void tick_player_toggles(void) {
  if (g_freeze_time_enabled && g_n.network_override_clock_time) {
    static uint32_t s_freeze_time_tick;
    if ((s_freeze_time_tick++ % 30u) == 0u) {
      apply_selected_time();
    }
  }

  // Advance an in-progress streaming-aware teleport: keep requesting collision at the
  // destination and release the freeze once the area has streamed in (so the entity
  // settles onto real ground) or the timeout elapses (so a failed stream still frees
  // the player instead of stranding them frozen).
  if (g_tp_active && g_n.request_collision_at_coord && g_n.has_collision_loaded_around_entity &&
      g_n.freeze_entity_position) {
    invoke_void(g_n.request_collision_at_coord, g_tp_x, g_tp_y, g_tp_z);
    int loaded = invoke_return<int>(g_n.has_collision_loaded_around_entity, g_tp_entity);
    if (g_tp_clamp == GTAV_TP_CLAMP_INTERIOR && !pack_interior_collision_ready()) loaded = 0;
    if (loaded || --g_tp_ticks_left <= 0) {
      // Resolve the destination onto real ground before releasing the freeze, so waypoint /
      // objective jumps stop landing in the sky or below the terrain. Run on both the streamed
      // and the timeout release: settle_teleport_onto_ground() self-guards on an unstreamed cell
      // (GET_GROUND_Z returns false -> entity left at its requested Z, the old behaviour).
      if (g_tp_clamp != GTAV_TP_CLAMP_NONE && g_tp_clamp != GTAV_TP_CLAMP_INTERIOR)
        settle_teleport_onto_ground();
      invoke_void(g_n.freeze_entity_position, g_tp_entity, 0);
      g_tp_active = 0;
    }
  }

  if (g_state.god_mode_enabled && g_n.set_player_invincible) {
    // Use the validated handle accessors, like every sibling toggle: PLAYER_ID can be -1 and
    // PLAYER_PED_ID can be 0 during loads/cutscenes, and passing those raw to the invincibility
    // natives walks a bad CPlayerInfo/CPed index the same way the spawn path guards against.
    int player = valid_player_id();
    int ped = valid_player_ped();
    if (player >= 0) invoke_void(g_n.set_player_invincible, player, 1);
    if (g_n.set_entity_invincible && ped) invoke_void(g_n.set_entity_invincible, ped, 1);
  }
  // Rainbow neon: sweep the current vehicle's underglow hue every tick while enabled.
  rainbow_neon_tick();
  // Rainbow paint: sweep the current vehicle's custom body colour every tick while enabled.
  rainbow_paint_tick();
  // Weapon damage multiplier: re-assert it (the engine resets it on weapon switch).
  apply_weapon_damage_tick();
  // Noclip is driven on the game thread (gtav_features_game_thread_tick via the frame
  // hook), not here -- its camera/move natives fault off the game thread.
  // Auto-Heal: top the player's health + armor back up every tick.
  if (g_auto_heal_enabled && g_n.set_entity_health && g_n.player_ped_id) {
    int ped = native_player_ped_id();
    if (ped) {
      int health = 200;
      if (g_n.get_ped_max_health) {
        int max = invoke_return<int>(g_n.get_ped_max_health, ped);
        if (max > 0) health = max;
      }
      invoke_void(g_n.set_entity_health, ped, health);
      if (g_n.set_ped_armour) invoke_void(g_n.set_ped_armour, ped, 100);
    }
  }
  // Wanted Lock: hold the wanted level at the selected star count every tick.
  if (g_wanted_lock_enabled && g_n.set_player_wanted_level && g_n.set_player_wanted_level_now) {
    int player = valid_player_id();
    int level = (int)(g_wanted_index % 6u);
    if (player >= 0) {
      invoke_void(g_n.set_player_wanted_level, player, level, 0);
      invoke_void(g_n.set_player_wanted_level_now, player, 0);
    }
  }
  // Movement multipliers reset each frame, so reassert while toggled on.
  if (g_state.super_run_enabled && g_n.set_run_sprint_multiplier) {
    int player = valid_player_id();
    if (player >= 0) invoke_void(g_n.set_run_sprint_multiplier, player, 1.49f);
  }
  if (g_state.fast_swim_enabled && g_n.set_swim_multiplier) {
    int player = valid_player_id();
    if (player >= 0) invoke_void(g_n.set_swim_multiplier, player, 1.49f);
  }
  // SET_SUPER_JUMP_THIS_FRAME only lasts one frame, so reassert while toggled on.
  if (g_super_jump_enabled && g_n.set_super_jump_this_frame) {
    int player = valid_player_id();
    if (player >= 0) invoke_void(g_n.set_super_jump_this_frame, player);
  }
  // Fast Movement: SET_PED_MOVE_RATE_OVERRIDE resets each frame, so reassert while
  // toggled on (speeds up all on-foot movement, not just sprint). The multiplier is the
  // Move Speed cycler's selection (default 1.4x) so the toggle's strength is tunable.
  if (g_fast_move_enabled && g_n.set_ped_move_rate_override && g_n.player_ped_id) {
    int ped = valid_player_ped();
    if (ped) invoke_void(g_n.set_ped_move_rate_override, ped, current_move_rate());
  }
  // No Ragdoll: keep ragdoll disabled (re-resolve the ped so it survives respawns).
  if (g_no_ragdoll_enabled && g_n.set_ped_can_ragdoll && g_n.player_ped_id) {
    int ped = valid_player_ped();
    if (ped) invoke_void(g_n.set_ped_can_ragdoll, ped, 0);
  }
  // Seatbelt: keep the never-knock-off state (bikes) AND the cleared
  // CanFlyThroughWindscreen flag (cars) asserted -- the engine restores the config flag,
  // so it must be re-cleared each frame (re-resolve ped so it survives respawns).
  if (g_seatbelt_enabled && g_n.set_ped_can_be_knocked_off_vehicle && g_n.player_ped_id) {
    int ped = valid_player_ped();
    if (ped) {
      invoke_void(g_n.set_ped_can_be_knocked_off_vehicle, ped, 1);
      if (g_n.set_ped_config_flag)
        invoke_void(g_n.set_ped_config_flag, ped, GTAV_PED_CONFIG_FLAG_FLY_THROUGH_WINDSCREEN, 0);
    }
  }
  // Super Proofs: reassert all damage proofs (re-resolve ped so it survives respawns).
  if (g_super_proofs_enabled && g_n.set_entity_proofs && g_n.player_ped_id) {
    int ped = valid_player_ped();
    if (ped) invoke_void(g_n.set_entity_proofs, ped, 1, 1, 1, 1, 1, 1, 1, 1);
  }
  // No Critical Hits: keep critical hits disabled.
  if (g_no_crit_enabled && g_n.set_ped_suffers_critical_hits && g_n.player_ped_id) {
    int ped = valid_player_ped();
    if (ped) invoke_void(g_n.set_ped_suffers_critical_hits, ped, 0);
  }
  // Infinite Stamina: refill stamina each tick so the player never tires.
  if (g_inf_stamina_enabled && g_n.reset_player_stamina && g_n.player_id) {
    int player = valid_player_id();
    if (player >= 0) invoke_void(g_n.reset_player_stamina, player);
  }
  // Infinite Special Ability: keep the special-ability meter topped up.
  if (g_inf_special_enabled && g_n.special_ability_fill_meter && g_n.player_id) {
    int player = valid_player_id();
    if (player >= 0) invoke_void(g_n.special_ability_fill_meter, player, 1);
  }
  // Never Wanted: keep zeroing the wanted level so stars never stick.
  if (g_never_wanted_enabled && g_n.set_player_wanted_level && g_n.set_player_wanted_level_now) {
    int player = valid_player_id();
    if (player >= 0) {
      invoke_void(g_n.set_player_wanted_level, player, 0, 0);
      invoke_void(g_n.set_player_wanted_level_now, player, 0);
    }
  }
  // Infinite Parachutes: keep a parachute granted so the player never runs out. GIVE_WEAPON_TO_PED
  // walks the ped weapon manager (game-thread only), so it lives here, not on the worker. Throttled
  // to ~every 32 frames -- re-granting every frame churns the weapon manager and is unnecessary
  // (the gadget persists). bForceInHand=0 so it never force-switches the player to the chute.
  if (g_inf_parachute_enabled && g_n.give_weapon_to_ped && g_n.player_ped_id) {
    static uint32_t s_para_div;
    if ((s_para_div++ & 31u) == 0u) {
      int ped = valid_player_ped();
      if (ped) invoke_void(g_n.give_weapon_to_ped, ped, GTAV_GADGET_PARACHUTE_HASH, 1, 0, 0);
    }
  }
  // Thin Population: hold the ped + vehicle population budgets at minimum. The engine re-raises
  // them, so re-assert every tick while enabled. Global int setters, no entity walk; the engine
  // restores normal density on its own once we stop forcing 0 (so no restore on disable).
  if (g_population_density_index != 1u && g_n.set_ped_population_budget &&
      g_n.set_vehicle_population_budget) {
    int budget = g_population_density_index == 0u ? 0 : (g_population_density_index == 2u ? 2 : 3);
    invoke_void(g_n.set_ped_population_budget, budget);
    invoke_void(g_n.set_vehicle_population_budget, budget);
  }
  // Ignored By Everyone: re-assert the police/peds/gangs ignore flags while enabled (sticky
  // setters, but re-asserting survives respawns). The handler restores defaults on disable.
  if (g_ignored_by_all_enabled && g_n.set_police_ignore_player && g_n.set_everyone_ignore_player) {
    int player = valid_player_id();
    if (player >= 0) {
      invoke_void(g_n.set_police_ignore_player, player, 1);
      invoke_void(g_n.set_everyone_ignore_player, player, 1);
      if (g_n.set_player_can_be_hassled_by_gangs)
        invoke_void(g_n.set_player_can_be_hassled_by_gangs, player, 0);
    }
  }
  // No-Reload / Infinite Clip: hold the infinite-clip flag on the player ped so the magazine never
  // empties (re-resolve the ped so it survives respawns / weapon switches).
  if (g_no_reload_enabled && g_n.set_ped_infinite_ammo_clip && g_n.player_ped_id) {
    int ped = valid_player_ped();
    if (ped) invoke_void(g_n.set_ped_infinite_ammo_clip, ped, 1);
  }
  bodyguard_game_thread_tick();
}
