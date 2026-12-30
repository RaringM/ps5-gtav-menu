// Running a menu action: which thread it needs, the job that runs it on the game thread, and the
// switch that calls the feature.
//
// Source fragment of features.cpp.

extern "C" uint32_t gtav_features_activate(uint32_t action) {
  return gtav_features_activate_param(action, 0);
}

// Actions whose natives create entities or drive model streaming
// (CREATE_VEHICLE, GIVE_WEAPON_TO_PED) require the game's main/script thread and
// crash when run from the scePad worker. Until a script-context consumer
// (currently the native-handler table slot wrapper) is active, gate them off so
// the live menu stays crash-free. Per-frame flag/field setters (god mode, heal, wanted,
// multipliers) do not ALLOCATE, but they still resolve + walk live engine entities, so they
// re-assert on the game-thread frame-hook tick (reassert_toggles_game_thread), NOT
// worker-direct -- running them off the game thread raced the entity lifecycle and crashed
// intermittently during state transitions.
#ifndef GTAV_MENU_GATE_MAINTHREAD_ACTIONS
#define GTAV_MENU_GATE_MAINTHREAD_ACTIONS 0
#endif

[[maybe_unused]] static int action_needs_main_thread(uint32_t action) {
  switch (action) {
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_CROWD:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MAINTAIN_CROWD:
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE:
    case GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPONS:
    // A single weapon give goes through the same ped weapon manager as GIVE_WEAPONS,
    // so it must run on the game thread too.
    case GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON:
    // REMOVE_ALL_PED_WEAPONS manipulates the ped weapon manager (vtable dispatch +
    // weapon-object teardown), which crashes off the game/script thread just like
    // GIVE_WEAPON_TO_PED. Gate it to the main-thread lane instead of crashing.
    case GTAV_NATIVE_SHELL_ACTION_REMOVE_WEAPONS:
    // SET_PLAYER_MODEL deletes and recreates the player ped (allocation-class), which
    // crashes off the game thread just like CREATE_VEHICLE. Route it to the game thread.
    case GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL:
    // ADD_OWNED_EXPLOSION creates an entity, so the spawn-explosion actions must run on
    // the game thread (like the explosive-ammo tick). FORCE_RAGDOLL mutates the ped task
    // tree, which is likewise unsafe off the script thread.
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_EXPLOSION_PLAYER:
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_EXPLOSION_WAYPOINT:
    case GTAV_NATIVE_SHELL_ACTION_FORCE_RAGDOLL:
    // Ped/object spawn allocate entities (like CREATE_VEHICLE). Ped-control enumerates the
    // script ped pool + mutates ped task trees. All must run on the game/script thread.
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_PED:
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT:
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD:
    case GTAV_NATIVE_SHELL_ACTION_PEDS_ATTACK_PLAYER:
    case GTAV_NATIVE_SHELL_ACTION_PEDS_FLEE_PLAYER:
    case GTAV_NATIVE_SHELL_ACTION_PEDS_STOP:
    // Scenarios mutate the player's ped task tree (TASK_START_SCENARIO_IN_PLACE / CLEAR_PED_TASKS),
    // not safe on the worker -> game/script thread.
    case GTAV_NATIVE_SHELL_ACTION_START_SCENARIO:
    case GTAV_NATIVE_SHELL_ACTION_STOP_SCENARIO:
    // Ragdoll-nearby enumerates the ped pool + mutates ped tasks, same as the other
    // ped-control actions -> game/script thread.
    case GTAV_NATIVE_SHELL_ACTION_RAGDOLL_NEARBY:
    // Give Max Ammo walks the ped weapon manager (SET_PED_AMMO), same class as GIVE_WEAPON ->
    // game/script thread.
    case GTAV_NATIVE_SHELL_ACTION_GIVE_MAX_AMMO:
    // Weapon attachments give/remove components via the ped weapon manager (GIVE/REMOVE_WEAPON_
    // COMPONENT_*), the same game-thread-only class as GIVE_WEAPON_TO_PED.
    case GTAV_NATIVE_SHELL_ACTION_APPLY_ATTACHMENTS:
    case GTAV_NATIVE_SHELL_ACTION_REMOVE_ATTACHMENTS:
    // DELETE_ENTITY tears down a vehicle entity (allocation-class, like CREATE_VEHICLE), so it
    // must run on the game/script thread.
    case GTAV_NATIVE_SHELL_ACTION_DELETE_VEHICLE:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_VEHICLES:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_PEDS:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_OBJECTS:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_ALL:
    case GTAV_NATIVE_SHELL_ACTION_BRING_BODYGUARDS:
    case GTAV_NATIVE_SHELL_ACTION_DISMISS_BODYGUARDS:
    // SET_VEHICLE_FIXED is a damage/deformation/fragment rebuild that deadlocks the console
    // off the worker thread -- the per-tick Keep-Repaired path already gates that exact native
    // to the frame-hook lane (see tick_vehicle_toggles). The one-shot Fix / Repair+Clean
    // actions and the Driver preset (which fixes the current car) call it too, so they marshal
    // onto the game thread for the same reason instead of running it worker-direct.
    case GTAV_NATIVE_SHELL_ACTION_FIX_VEHICLE:
    case GTAV_NATIVE_SHELL_ACTION_REPAIR_CLEAN_VEHICLE:
    case GTAV_NATIVE_SHELL_ACTION_PRESET_DRIVER:
    // Skip-prologue only arms the worker's re-stamp of the prologue globals (features/session.inc).
    // It still runs on the game thread, as its menu row's "needs main-thread hook" lock says;
    // moving it to the worker lane is a runtime change.
    case GTAV_NATIVE_SHELL_ACTION_SKIP_PROLOGUE:
    // Spawn Saved Vehicle creates a vehicle (CREATE_VEHICLE) and re-applies its mods, same
    // allocation-class lane as SPAWN_VEHICLE -> game/script thread.
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE:
    // Spooner load step CREATE_*s an entity at a saved transform (allocation-class). It is enqueued
    // directly by load_map(), but list it here too so the gating model stays honest.
    case GTAV_NATIVE_SHELL_ACTION_LOAD_MAP_STEP:
    // The pack steps and the texture card's residency queries/release all use the engine
    // main-thread context.
    case GTAV_NATIVE_SHELL_ACTION_SHOW_PACK_CARD:
    case GTAV_NATIVE_SHELL_ACTION_RELEASE_PACK_CARD:
    case GTAV_NATIVE_SHELL_ACTION_REGISTER_PACK:
    case GTAV_NATIVE_SHELL_ACTION_REQUEST_PACK_CARD:
    case GTAV_NATIVE_SHELL_ACTION_INSPECT_PACK:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_ARCHIVE:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_DATA:
    case GTAV_NATIVE_SHELL_ACTION_PUMP_PACK_DATA:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_TYP:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_MAP:
    case GTAV_NATIVE_SHELL_ACTION_FINISH_PACK_MAP:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_BOUNDS:
    case GTAV_NATIVE_SHELL_ACTION_ADD_PACK_LABELS:
    // Pack `hide` rows: CREATE_/REMOVE_MODEL_HIDE read the calling script thread's context.
    case GTAV_NATIVE_SHELL_ACTION_PACK_HIDE:
    // A pack screen effect resolves its modifier and calls SET/CLEAR_TIMECYCLE_MODIFIER, the
    // render-script state the Screen Effect cycler also applies on the game thread.
    case GTAV_NATIVE_SHELL_ACTION_APPLY_PACK_TIMECYCLE:
    // A pack particle effect streams its pack dictionary (REQUEST_NAMED_PTFX_ASSET) and starts the
    // effect, the Fireworks job's natives and lane, with the same bounded self-requeue.
    case GTAV_NATIVE_SHELL_ACTION_PLAY_PACK_PTFX:
    // A pack weapon component gives/equips its weapon and toggles the component (GIVE/REMOVE_
    // WEAPON_COMPONENT_TO/FROM_PED walk the ped weapon manager, like Apply Attachments).
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_COMPONENT:
    // Reverting the stock overrides rewrites streaming-info handles and overlay-map nodes, which
    // the game's own registration code changes on the main thread only.
    case GTAV_NATIVE_SHELL_ACTION_REVERT_PACK_OVERRIDES:
    // Fireworks streams a named PTFX asset (allocation/streaming class, like REQUEST_MODEL) then
    // starts the fx -> game/script thread, with non-blocking self-requeue while the asset loads.
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_FIREWORKS:
    // Teleport Into Last Vehicle walks the ped/vehicle managers (GET_LAST_DRIVEN_VEHICLE +
    // SET_PED_INTO_VEHICLE) -> game/script thread.
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_LAST_VEHICLE:
    // Rocket Boost applies an impulse to the live CVehicle (APPLY_FORCE_TO_ENTITY) -> game thread.
    case GTAV_NATIVE_SHELL_ACTION_VEHICLE_ROCKET_BOOST:
    // Spooner entity ops: Duplicate re-spawns the model (CREATE_*); Attach/Detach walk the entity
    // manager (ATTACH_ENTITY_TO_ENTITY / DETACH_ENTITY) -> game thread. The alpha cycler is
    // worker-safe (modify-existing field store) and is NOT listed here.
    case GTAV_NATIVE_SHELL_ACTION_DUPLICATE_LAST_ENTITY:
    case GTAV_NATIVE_SHELL_ACTION_ATTACH_LAST_ENTITY:
    case GTAV_NATIVE_SHELL_ACTION_DETACH_LAST_ENTITY:
      return 1;
    // Teleport (waypoint + presets) must run on the game/script thread. The
    // streaming-aware start_teleport() freezes the entity and SET_ENTITY_COORDS /
    // FREEZE_ENTITY_POSITION fault from the scePad worker on 01.010.002 (and
    // likely other builds) because they resolve internal script context; the poll
    // half already lives in tick_player_toggles() which runs on the game thread
    // when the frame hook is active, so gating the start keeps both halves on the
    // correct thread.
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_WAYPOINT:
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_OBJECTIVE:
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_PRESET:
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_PACK_MAP:
    // Return To Saved Location goes through the same start_teleport() as the presets
    // (FREEZE_ENTITY_POSITION + SET_ENTITY_COORDS fault from the scePad worker on
    // 01.010.002), so it must ride the game/script-thread lane too.
    case GTAV_NATIVE_SHELL_ACTION_RETURN_SAVED_LOCATION:
      return 1;
    default:
      return 0;
  }
}

// Exported single source of truth for "this action must run on the game/script
// thread" (entity creation, weapon manager teardown). Build-flag independent so a
// caller can decide which actions to marshal onto the game thread vs run worker-direct.
extern "C" int gtav_features_action_needs_game_thread(uint32_t action) {
  return action_needs_main_thread(action);
}

// UI lock predicate: is this row unavailable / refused if activated? Distinct from
// needs_game_thread() above -- a game-thread action drains via the frame hook in valid
// script context, so it reports ungated once the hook is live (otherwise activation would
// refuse before reaching the dispatch).
extern "C" int gtav_features_action_is_gated(uint32_t action) {
  // Every game-thread action (vehicle spawn, weapons, skin) drains via the frame hook in
  // valid script context, so each row is "runnable once the hook is live" and unlocks then
  // -- hardware-confirmed for spawn, weapons and skin on the always-firing PLAYER_PED_ID
  // pump.
  int hook_runnable = action_needs_main_thread(action);
  if (hook_runnable) {
#if GTAV_MENU_ENABLE_FRAME_HOOK
    return !gtav_frame_hook_is_active();
#else
    return 1;
#endif
  }
#if GTAV_MENU_GATE_MAINTHREAD_ACTIONS
  return action_needs_main_thread(action);
#else
  (void)action;
  return 0;
#endif
}

// True when a Save action would overwrite an already-occupied slot, so the menu can arm its
// one-press confirm only then (saving to an empty slot stays immediate). Reads worker-safe state.
extern "C" int gtav_features_save_slot_occupied(uint32_t action) {
  if (action == GTAV_NATIVE_SHELL_ACTION_SAVE_VEHICLE) return saved_vehicle_slot_occupied();
  if (action == GTAV_NATIVE_SHELL_ACTION_SAVE_OUTFIT) return saved_outfit_slot_occupied();
  return 0;
}

// Runs a gated action's real natives. Reached on the game's main/script thread
// (from a hook/handler-slot consumer) so CREATE_VEHICLE / GIVE_WEAPON_TO_PED
// execute in a valid context, or directly when main-thread gating is disabled.

[[maybe_unused]] static uint32_t run_gated_action(uint32_t action, uint32_t param) {
  switch (action) {
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_CROWD:
      return start_crowd();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MAINTAIN_CROWD:
      return toggle_maintain_crowd();
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE:
      // Queue contract: param is already the model joaat hash. Streaming and
      // CREATE_VEHICLE both run from this game-thread job, with non-blocking
      // requeue while the model is pending.
      gtav_features_run_spawn_hash_job(action, param, nullptr);
      return g_state.last_result;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE:
      run_vehicle_spawn_request(param);
      return g_state.last_result;
    case GTAV_NATIVE_SHELL_ACTION_LOAD_MAP_STEP:
      return load_map_step(param);
    case GTAV_NATIVE_SHELL_ACTION_SHOW_PACK_CARD:
      return show_pack_card(param);
    case GTAV_NATIVE_SHELL_ACTION_RELEASE_PACK_CARD:
      return release_pack_card(param);
    // Self-enqueued by the worker-direct EXPORT_RETAIL_FILE (not in action_needs_main_thread):
    // the packfile read needs the main thread's engine allocator.
    case GTAV_NATIVE_SHELL_ACTION_EXPORT_RETAIL_FILE:
      return retail_export_read(param);
    case GTAV_NATIVE_SHELL_ACTION_REGISTER_PACK:
      return register_pack();
    case GTAV_NATIVE_SHELL_ACTION_REQUEST_PACK_CARD:
      return request_pack_card(param);
    case GTAV_NATIVE_SHELL_ACTION_INSPECT_PACK:
      return inspect_pack();
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_ARCHIVE:
      return load_pack_archive();
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_DATA:
      return load_pack_data(param);
    case GTAV_NATIVE_SHELL_ACTION_PUMP_PACK_DATA:
      return pump_pack_data();
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_TYP:
      return load_pack_typ(param);
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_MAP:
      return load_pack_map(param);
    case GTAV_NATIVE_SHELL_ACTION_FINISH_PACK_MAP:
      return finish_pack_map(param);
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_BOUNDS:
      return load_pack_bounds(param);
    case GTAV_NATIVE_SHELL_ACTION_ADD_PACK_LABELS:
      return add_pack_labels();
    case GTAV_NATIVE_SHELL_ACTION_PACK_HIDE:
      return apply_pack_hide(param);
    case GTAV_NATIVE_SHELL_ACTION_APPLY_PACK_TIMECYCLE:
      return apply_pack_timecycle(param);
    case GTAV_NATIVE_SHELL_ACTION_PLAY_PACK_PTFX:
      return play_pack_ptfx(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_COMPONENT:
      return toggle_pack_component(param);
    case GTAV_NATIVE_SHELL_ACTION_REVERT_PACK_OVERRIDES:
      return revert_pack_overrides();
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_FIREWORKS:
      return spawn_fireworks();
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_LAST_VEHICLE:
      return teleport_last_vehicle();
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_WAYPOINT:
      return teleport_to_waypoint();
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_OBJECTIVE:
      return teleport_to_objective();
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_PRESET:
      return teleport_preset(param);
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_PACK_MAP:
      return teleport_pack_map(param);
    case GTAV_NATIVE_SHELL_ACTION_RETURN_SAVED_LOCATION:
      return return_saved_location();
    case GTAV_NATIVE_SHELL_ACTION_VEHICLE_ROCKET_BOOST:
      return vehicle_rocket_boost();
    case GTAV_NATIVE_SHELL_ACTION_DUPLICATE_LAST_ENTITY:
      return duplicate_last_entity();
    case GTAV_NATIVE_SHELL_ACTION_ATTACH_LAST_ENTITY:
      return attach_last_entity();
    case GTAV_NATIVE_SHELL_ACTION_DETACH_LAST_ENTITY:
      return detach_last_entity();
    case GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPONS:
      return give_weapons();
    case GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON:
      return give_weapon_single(param);
    case GTAV_NATIVE_SHELL_ACTION_REMOVE_WEAPONS:
      return remove_weapons();
    case GTAV_NATIVE_SHELL_ACTION_APPLY_ATTACHMENTS:
      return apply_weapon_attachments();
    case GTAV_NATIVE_SHELL_ACTION_REMOVE_ATTACHMENTS:
      return remove_weapon_attachments();
    case GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL:
      // Like SPAWN_VEHICLE: param is the model joaat hash; streaming + SET_PLAYER_MODEL
      // run from this game-thread job, with non-blocking requeue while the model loads.
      gtav_features_run_skin_hash_job(action, param, nullptr);
      return g_state.last_result;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_EXPLOSION_PLAYER:
      return spawn_explosion_at_player();
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_EXPLOSION_WAYPOINT:
      return spawn_explosion_at_waypoint();
    case GTAV_NATIVE_SHELL_ACTION_FORCE_RAGDOLL:
      return force_ragdoll();
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_PED:
      run_entity_spawn_job(action, param, /*is_ped=*/1);
      return g_state.last_result;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT:
      run_entity_spawn_job(action, param, /*is_ped=*/0);
      return g_state.last_result;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD:
      run_bodyguard_spawn_job(param);
      return g_state.last_result;
    case GTAV_NATIVE_SHELL_ACTION_PREWARM_MODEL:
      // Silent background accelerator: warm a model into the streamer on the game thread so a
      // confirmed spawn lands on its first fire. Does not touch g_state / the toast.
      run_prewarm_model_job(param);
      return GTAV_FEATURE_RESULT_NONE;
    case GTAV_NATIVE_SHELL_ACTION_PREVIEW_TXD:
      // Silent background helper: (re)stream the highlighted vehicle's preview texture dict on
      // the game thread so the renderer can submit its thumbnail. Does not touch g_state.
      run_preview_txd_job();
      return GTAV_FEATURE_RESULT_NONE;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TIMECYCLE:
      return apply_timecycle();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ANIMPOSTFX:
      return apply_animpostfx();
    // Self-enqueued by the worker-direct Component row's Cross (param = the component's joaat).
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_COMPONENT:
      return apply_weapon_component(param);
    case GTAV_NATIVE_SHELL_ACTION_PEDS_ATTACK_PLAYER:
      return peds_attack_player();
    case GTAV_NATIVE_SHELL_ACTION_PEDS_FLEE_PLAYER:
      return peds_flee_player();
    case GTAV_NATIVE_SHELL_ACTION_PEDS_STOP:
      return peds_stop();
    case GTAV_NATIVE_SHELL_ACTION_START_SCENARIO:
      // Queue contract: param is the gtav_scenario_catalog index of the chosen scenario.
      return start_scenario(param);
    case GTAV_NATIVE_SHELL_ACTION_STOP_SCENARIO:
      return stop_scenario();
    case GTAV_NATIVE_SHELL_ACTION_RAGDOLL_NEARBY:
      return ragdoll_nearby_peds();
    case GTAV_NATIVE_SHELL_ACTION_DELETE_VEHICLE:
      return delete_current_vehicle();
    case GTAV_NATIVE_SHELL_ACTION_GIVE_MAX_AMMO:
      return give_max_ammo();
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_VEHICLES:
      scene_cancel_game_thread();
      spawn_requests_cancel_existing(GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE);
      spawn_requests_cleanup_tick();
      return clear_spawned_vehicles();
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_PEDS:
      scene_cancel_game_thread();
      spawn_requests_cancel_existing(GTAV_NATIVE_SHELL_ACTION_SPAWN_PED);
      spawn_requests_cleanup_tick();
      return clear_spawned_peds();
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_OBJECTS:
      scene_cancel_game_thread();
      spawn_requests_cancel_existing(GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT);
      spawn_requests_cleanup_tick();
      return clear_spawned_objects();
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_ALL:
      scene_cancel_game_thread();
      spawn_requests_cancel_existing();
      spawn_requests_cleanup_tick();
      return clear_spawned_all_with_bodyguards();
    case GTAV_NATIVE_SHELL_ACTION_BRING_BODYGUARDS:
      return bring_bodyguards();
    case GTAV_NATIVE_SHELL_ACTION_DISMISS_BODYGUARDS:
      spawn_requests_cancel_existing(GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD);
      spawn_requests_cleanup_tick();
      return dismiss_bodyguards();
    case GTAV_NATIVE_SHELL_ACTION_SKIP_PROLOGUE:
      return skip_prologue();
    // Vehicle Fix / Repair+Clean and the Driver preset run SET_VEHICLE_FIXED, which deadlocks
    // off the worker thread -- drained here so the rebuild runs in valid script context.
    case GTAV_NATIVE_SHELL_ACTION_FIX_VEHICLE:
      return fix_vehicle();
    case GTAV_NATIVE_SHELL_ACTION_REPAIR_CLEAN_VEHICLE:
      return repair_clean_vehicle();
    case GTAV_NATIVE_SHELL_ACTION_PRESET_DRIVER:
      return preset_driver();
    default:
      return unavailable(action, "unsupported gated action");
  }
}

// Every custom-pack action: the menu rows, the host commands and the pack load's own jobs.
[[maybe_unused]] static int is_pack_action(uint32_t action) {
  return action == GTAV_NATIVE_SHELL_ACTION_SHOW_PACK_CARD ||
         action == GTAV_NATIVE_SHELL_ACTION_RELEASE_PACK_CARD ||
         (action >= GTAV_NATIVE_SHELL_ACTION_REGISTER_PACK &&
          action <= GTAV_NATIVE_SHELL_ACTION_REVERT_PACK_OVERRIDES &&
          action != GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_CATEGORY);
}

#if GTAV_MENU_ENABLE_FRAME_HOOK
// Consumer callback for the frame-hook job queue (main thread).
extern "C" void gtav_features_run_job(uint32_t action, uint32_t param, void* ctx) {
  if (__atomic_load_n(&g_vehicle_requests_cancelled, __ATOMIC_ACQUIRE)) return;
  (void)ctx;
  const uint32_t result = gtav_frame_hook_code_locked() && is_pack_action(action)
                              ? unavailable(action, GTAV_CUSTOM_PACKS_LOCKED)
                              : run_gated_action(action, param);
  // The worker already toasted "queued for main thread"; hand a refusal or failure back so the
  // player sees why the job did nothing (e.g. "<member> in use"). Only for the job the menu queued
  // (enqueue_game_thread_action): the pack load's stage jobs retry until ready and report their own
  // failure. One slot: a refusal raised while the previous one is untaken is dropped (the status
  // event and pack-notes keep it).
  uint32_t queued = action;
  if (!__atomic_compare_exchange_n(&g_job_menu_action, &queued, GTAV_NATIVE_SHELL_ACTION_NONE,
                                   false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    return;
  if ((result == GTAV_FEATURE_RESULT_UNAVAILABLE || result == GTAV_FEATURE_RESULT_FAILED) &&
      !__atomic_load_n(&g_job_refusal_ready, __ATOMIC_ACQUIRE)) {
    // Custom Packs rows (revert, effects, attachments, teleports) refuse with technical texts for
    // pack-notes; the toast gets the short one (custom_pack_checks.c, unknown texts unchanged).
    const int pack_row = action >= GTAV_NATIVE_SHELL_ACTION_REGISTER_PACK &&
                         action <= GTAV_NATIVE_SHELL_ACTION_REVERT_PACK_OVERRIDES &&
                         action != GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_CATEGORY &&
                         action != GTAV_NATIVE_SHELL_ACTION_EXPORT_RETAIL_FILE;
    snprintf(g_job_refusal, sizeof(g_job_refusal), "%s",
             pack_row ? gtav_custom_pack_user_reason(g_state.last_message) : g_state.last_message);
    g_job_refusal_result = result;
    __atomic_store_n(&g_job_refusal_ready, 1u, __ATOMIC_RELEASE);
  }
}
#endif

// Canonical list of every feature action: the switch below maps each
// GTAV_NATIVE_SHELL_ACTION_* to its handler. Adding a feature means adding a
// case here (plus the action enum and a menu row in native_bridge.cpp).
// Marshal a game-thread-only action onto the game thread via the live frame hook: when the
// hook is active, enqueue the job (ok) or report the queue full (failed); when the hook is
// not live -- or this build has no frame hook -- the action is unavailable. Collapses the
// three identical enqueue-or-fail sites below (spawn vehicle, spawn ped/object, and the
// gated main-thread actions). param is only consulted under the frame-hook build.
static uint32_t enqueue_game_thread_action(uint32_t action, [[maybe_unused]] uint32_t param) {
#if GTAV_MENU_ENABLE_FRAME_HOOK
  if (gtav_frame_hook_is_active()) {
    // Marked before the enqueue: the game thread may run the job before this thread returns.
    __atomic_store_n(&g_job_menu_action, action, __ATOMIC_RELEASE);
    if (gtav_frame_hook_enqueue(action, param)) {
      return ok(action, "queued for main thread");
    }
    __atomic_store_n(&g_job_menu_action, (uint32_t)GTAV_NATIVE_SHELL_ACTION_NONE, __ATOMIC_RELEASE);
    return failed(action, "main-thread job queue full");
  }
#endif
  return unavailable(action, "needs main-thread hook (not yet enabled)");
}

// Worker-direct dispatch table (defined below activate_param so the gating prelude reads first).
static uint32_t activate_worker_direct_action(uint32_t action, uint32_t param);

extern "C" uint32_t gtav_features_activate_param(uint32_t action, uint32_t param) {
  if (__atomic_load_n(&g_vehicle_requests_cancelled, __ATOMIC_ACQUIRE))
    return failed(action, "runtime stopping");
  g_state.activation_count++;
  g_state.last_param = param;
#if GTAV_MENU_ENABLE_FRAME_HOOK
  if (gtav_frame_hook_code_locked() && is_pack_action(action))
    return unavailable(action, GTAV_CUSTOM_PACKS_LOCKED);
#endif
#if defined(GTAV_MENU_ENABLE_SCRIPT_GLOBALS) && GTAV_MENU_ENABLE_SCRIPT_GLOBALS
  // Publish intent only: no GTA memory is touched from this worker-side path. The
  // verified game-thread tick consumes it before the vehicle job reaches CREATE_VEHICLE.
  if (action == GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE) {
    gtav_script_globals_arm();
  }
#endif
  // Pre-warm at QUEUE time so an instant select starts model streaming now instead of at
  // the first game-thread hook fire (collapses the spawn requeue delay). Non-blocking and
  // a no-op unless built with vehicle preload; only model-bearing actions carry a hash.
  if (action == GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE ||
      action == GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_PED ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD) {
    gtav_features_prewarm_model_hash(param);
  }
  if (action == GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_PED ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT ||
      action == GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD ||
      action == GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL) {
#if GTAV_MENU_ENABLE_FRAME_HOOK
    if (!gtav_frame_hook_is_active())
      return unavailable(action, "needs main-thread hook (not yet enabled)");
#else
    return unavailable(action, "needs main-thread hook (not yet enabled)");
#endif
    const uint32_t token = action == GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE
                               ? saved_vehicle_request_create()
                               : spawn_request_create(param, nullptr, action);
    if (!token) return failed(action, "empty slot or spawn request capacity unavailable");
    const uint32_t result =
        enqueue_game_thread_action(GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE, token);
    if (result != GTAV_FEATURE_RESULT_OK) {
      spawn_request_abort(token);
    }
    return result;
  }
#if GTAV_MENU_GATE_MAINTHREAD_ACTIONS
  // Hook live: marshal the call onto the game thread instead of refusing.
  if (action_needs_main_thread(action)) {
    return enqueue_game_thread_action(action, param);
  }
#endif
  // Per-slot mod pickers are a contiguous worker-safe range; one handler covers them all.
  if (action >= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST &&
      action <= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_LAST) {
    return cycle_vehicle_mod(action - GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST, param);
  }
  // Everything past the routing prelude runs on the worker thread: hand off to the flat
  // action -> handler table.
  return activate_worker_direct_action(action, param);
}

// Worker-direct dispatch: every action that runs ON the worker thread. The routing prelude in
// gtav_features_activate_param has already peeled off the model-streaming spawns, the
// game-thread-gated actions (action_needs_main_thread), and the contiguous mod-slot range, so
// this is a flat action -> handler map with no thread-routing concerns. Adding a worker-safe
// feature adds a case here (plus a feature_actions.def row + a menu row).
static uint32_t activate_worker_direct_action(uint32_t action, uint32_t param) {
  switch (action) {
    // Custom Packs page: starts the worker-side load state machine (it enqueues the main-thread
    // pack steps itself), so it runs here rather than on the game thread.
    case GTAV_NATIVE_SHELL_ACTION_PACK_AUTOLOAD:
      return start_pack_autoload();
    // Custom Packs page: plain file IO on packs/active (worker side, no game state).
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_ACTIVE:
      return toggle_pack_active(param);
    // Custom Packs page: step the uninstall target, or uninstall it (plain file IO, worker side).
    case GTAV_NATIVE_SHELL_ACTION_UNINSTALL_PACK:
      return uninstall_pack(param);
    // Host export of an allow-listed retail file: queues its own main-thread read, then the
    // worker tick writes the file (custom_retail_export.inc).
    case GTAV_NATIVE_SHELL_ACTION_EXPORT_RETAIL_FILE:
      return export_retail_file(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_TELEMETRY:
      g_state.telemetry_enabled = !g_state.telemetry_enabled;
      apply_telemetry_log_level();
      return ok(action, g_state.telemetry_enabled ? "telemetry enabled" : "telemetry disabled");
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_GOD_MODE:
      return toggle_god_mode();
    case GTAV_NATIVE_SHELL_ACTION_HEAL_ARMOR:
      return heal_armor();
    case GTAV_NATIVE_SHELL_ACTION_CLEAN_SELF:
      return clean_self();
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_WANTED:
      return clear_wanted();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SUPER_RUN:
      return toggle_super_run();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_FAST_SWIM:
      return toggle_fast_swim();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_INFINITE_AMMO:
      return toggle_infinite_ammo();
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE:
      // Reaches here only in a non-gated build; spawning off the game thread is refused.
      return unavailable(action, "needs main-thread hook (not yet enabled)");
    case GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL:
      // Reaches here only in a non-gated build; rebuilding the player ped is never
      // safe off the game thread, so refuse rather than run it worker-direct.
      return unavailable(action, "needs main-thread hook (not yet enabled)");
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE:
      // Non-gated build: respawning allocates (CREATE_VEHICLE), unsafe off the game thread.
      return unavailable(action, "needs main-thread hook (not yet enabled)");
    case GTAV_NATIVE_SHELL_ACTION_FIX_VEHICLE:
      // Reaches here only in a non-gated build; SET_VEHICLE_FIXED deadlocks off the game
      // thread, so refuse rather than run it worker-direct (gated builds enqueue it above).
      return unavailable(action, "needs main-thread hook (not yet enabled)");
    case GTAV_NATIVE_SHELL_ACTION_CLEAN_VEHICLE:
      return clean_vehicle();
    case GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPONS:
      return give_weapons();
    case GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON:
      return give_weapon_single(param);
    case GTAV_NATIVE_SHELL_ACTION_REMOVE_WEAPONS:
      return remove_weapons();
    case GTAV_NATIVE_SHELL_ACTION_APPLY_ATTACHMENTS:
      return apply_weapon_attachments();
    case GTAV_NATIVE_SHELL_ACTION_REMOVE_ATTACHMENTS:
      return remove_weapon_attachments();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SUPER_JUMP:
      return toggle_super_jump();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_INVISIBLE:
      return toggle_invisible();
    // List cyclers: param = 1 stage next, 2 stage prev (Left/Right), 0 apply (Select).
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEATHER:
      return cycle_weather(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TIME:
      return cycle_time(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_FREEZE_TIME:
      return toggle_freeze_time();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WANTED:
      return cycle_wanted(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_NITRO_POWER:
      return cycle_nitro_power(param);
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_WAYPOINT:
      return teleport_to_waypoint();
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_OBJECTIVE:
      return teleport_to_objective();
    case GTAV_NATIVE_SHELL_ACTION_SAVE_LOCATION:
      return save_location();
    case GTAV_NATIVE_SHELL_ACTION_RETURN_SAVED_LOCATION:
      return return_saved_location();
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_PRESET:
      return teleport_preset(param);
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_PACK_MAP:
      return teleport_pack_map(param);
    case GTAV_NATIVE_SHELL_ACTION_DISABLE_ALL:
      return disable_all_features();
    case GTAV_NATIVE_SHELL_ACTION_PLACE_ON_WHEELS:
      return place_on_wheels();
    case GTAV_NATIVE_SHELL_ACTION_REPAIR_CLEAN_VEHICLE:
      // Non-gated build only; SET_VEHICLE_FIXED is unsafe off the game thread (gated above).
      return unavailable(action, "needs main-thread hook (not yet enabled)");
    case GTAV_NATIVE_SHELL_ACTION_LAUNCH_BOOST:
      return launch_boost();
    case GTAV_NATIVE_SHELL_ACTION_PRESET_STEALTH:
      return preset_stealth();
    case GTAV_NATIVE_SHELL_ACTION_PRESET_STUNT:
      return preset_stunt();
    case GTAV_NATIVE_SHELL_ACTION_PRESET_SURVIVAL:
      return preset_survival();
    case GTAV_NATIVE_SHELL_ACTION_PRESET_DRIVER:
      // Driver preset runs SET_VEHICLE_FIXED on the current car, unsafe off the game thread;
      // non-gated build refuses (gated builds enqueue it above). Stealth/Stunt/Survival/Parkour
      // touch only worker-safe field stores and stay worker-direct.
      return unavailable(action, "needs main-thread hook (not yet enabled)");
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_NEVER_WANTED:
      return toggle_never_wanted();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_VEHICLE_GOD:
      return toggle_vehicle_god();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_NITRO:
      return toggle_nitro();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_ENGINE_ON:
      return toggle_engine_on();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_FAST_MOVE:
      return toggle_fast_move();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_LOW_GRAVITY:
      return toggle_low_gravity();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SLOW_MOTION:
      return toggle_slow_motion();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_INF_STAMINA:
      return toggle_inf_stamina();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_INF_SPECIAL:
      return toggle_inf_special();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SUPER_PROOFS:
      return toggle_super_proofs();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_NO_CRIT:
      return toggle_no_crit();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_NO_RAGDOLL:
      return toggle_no_ragdoll();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SEATBELT:
      return toggle_seatbelt();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_KEEP_CLEAN:
      return toggle_keep_clean();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_AUTO_HEAL:
      return toggle_auto_heal();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_WANTED_LOCK:
      return toggle_wanted_lock();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_KEEP_REPAIRED:
      return toggle_keep_repaired();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_STICK_TO_GROUND:
      return toggle_stick_to_ground();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_DRIFT_MODE:
      return toggle_drift_mode();
    case GTAV_NATIVE_SHELL_ACTION_LS_MAX_PERFORMANCE:
      return ls_max_performance();
    case GTAV_NATIVE_SHELL_ACTION_LS_STOCK_VEHICLE:
      return ls_stock_vehicle();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PAINT_PRIMARY:
      return cycle_paint_primary(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PAINT_SECONDARY:
      return cycle_paint_secondary(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WINDOW_TINT:
      return cycle_window_tint(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_NEON:
      return cycle_neon(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TYRE_SMOKE:
      return cycle_tyre_smoke(param);
    case GTAV_NATIVE_SHELL_ACTION_LS_INSTALL_COSMETICS:
      return ls_install_cosmetics();
    case GTAV_NATIVE_SHELL_ACTION_LS_BULLETPROOF_TYRES:
      return ls_bulletproof_tyres();
    case GTAV_NATIVE_SHELL_ACTION_BURST_TYRES:
      return burst_tyres();
    case GTAV_NATIVE_SHELL_ACTION_FIX_TYRES:
      return fix_tyres();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_XENON:
      return toggle_xenon_lights();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WHEEL_TYPE:
      return cycle_wheel_type(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_LIVERY:
      return cycle_livery(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PLATE_STYLE:
      return cycle_plate_style(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PLATE_TEXT:
      return cycle_plate_text(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PEARLESCENT:
      return cycle_pearlescent(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WHEEL_COLOR:
      return cycle_wheel_color(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CUSTOM_PRIMARY:
      return cycle_custom_primary(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CUSTOM_SECONDARY:
      return cycle_custom_secondary(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_RAINBOW_NEON:
      return toggle_rainbow_neon();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_EXPLOSIVE_AMMO:
      return toggle_explosive_ammo();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_FIRE_AMMO:
      return toggle_fire_ammo();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_DAMAGE:
      return cycle_weapon_damage(param);
    case GTAV_NATIVE_SHELL_ACTION_KILL_SELF:
      return kill_self();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_RAINBOW_PAINT:
      return toggle_rainbow_paint();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_NOCLIP:
      return toggle_noclip();
    // Minigame modes: one mutually-exclusive toggle handler covers all of them (it maps the
    // action to an internal id). Like noclip, the per-frame work runs on the game thread, so
    // the handler refuses until the frame hook is live.
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_RIOT:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_METEOR:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_STORM:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_INFERNO:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_RAGDOLL:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_BLACKOUT:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_ZOMBIES:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_FLOOD:
      return toggle_minigame(action);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_DEBUG_OVERLAY:
      g_debug_overlay_enabled = !g_debug_overlay_enabled;
      return ok(action, g_debug_overlay_enabled ? "debug overlay on" : "debug overlay off");
    case GTAV_NATIVE_SHELL_ACTION_GIVE_MONEY:
      return give_money(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CASH:
      return set_cash(param);
    case GTAV_NATIVE_SHELL_ACTION_MAX_ALL_STATS:
      return max_all_stats();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_INFINITE_PARACHUTES:
      return toggle_infinite_parachutes();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_MAXED:
      return toggle_spawn_maxed();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_INVINCIBLE:
      return toggle_spawn_invincible();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_UPGRADED:
      return toggle_spawn_upgraded();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KIT_SLOT:
      return cycle_kit_slot(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KIT_PART:
      return cycle_kit_part(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_POPULATION_DENSITY: {
      // Left/Right (param 1/2) only stage; Cross (param 0) applies the staged density.
      population_pick();
      if (stage_step(&g_population_pick, 4u, param))
        return ok(action, kPopulationLabels[g_population_pick % 4u]);
      if (!g_n.set_ped_population_budget || !g_n.set_vehicle_population_budget)
        return unavailable(action, "missing population natives");
      g_population_density_index = g_population_pick % 4u;
      g_population_seen = g_population_density_index;
      g_thin_population_enabled = g_population_density_index == 0u;
      char msg[GTAV_FEATURE_MESSAGE_LEN];
      snprintf(msg, sizeof(msg), "population: %s", kPopulationLabels[g_population_density_index]);
      return ok(action, msg);
    }
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_PRESERVE_SPEED:
      g_spawn_preserve_speed = !g_spawn_preserve_speed;
      return ok(action,
                g_spawn_preserve_speed ? "preserve speed enabled" : "preserve speed disabled");
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_REPLACE_PREVIOUS:
      g_spawn_replace_previous = !g_spawn_replace_previous;
      return ok(action, g_spawn_replace_previous ? "replace menu vehicle enabled"
                                                 : "replace menu vehicle disabled");
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_AIRCRAFT_IN_FLIGHT:
      g_spawn_aircraft_in_flight = !g_spawn_aircraft_in_flight;
      return ok(action, g_spawn_aircraft_in_flight ? "aircraft in flight enabled"
                                                   : "aircraft in flight disabled");
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_IGNORED_BY_ALL:
      return toggle_ignored_by_all();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SUPER_BRAKE:
      return toggle_super_brake();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CRUISE_SPEED:
      return cycle_cruise_speed(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_CRUISE_CONTROL:
      return toggle_cruise_control();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_DOOR:
      return cycle_vehicle_door(param);
    case GTAV_NATIVE_SHELL_ACTION_OPEN_VEHICLE_DOOR:
      return open_close_vehicle_door(GTAV_NATIVE_SHELL_ACTION_OPEN_VEHICLE_DOOR, 1);
    case GTAV_NATIVE_SHELL_ACTION_CLOSE_VEHICLE_DOOR:
      return open_close_vehicle_door(GTAV_NATIVE_SHELL_ACTION_CLOSE_VEHICLE_DOOR, 0);
    case GTAV_NATIVE_SHELL_ACTION_ROLL_DOWN_WINDOWS:
      return roll_vehicle_windows(GTAV_NATIVE_SHELL_ACTION_ROLL_DOWN_WINDOWS, 1);
    case GTAV_NATIVE_SHELL_ACTION_ROLL_UP_WINDOWS:
      return roll_vehicle_windows(GTAV_NATIVE_SHELL_ACTION_ROLL_UP_WINDOWS, 0);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_HEADLIGHTS:
      return cycle_vehicle_headlights(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_LOCK:
      return cycle_vehicle_lock(param);
    case GTAV_NATIVE_SHELL_ACTION_RAISE_VEHICLE_ROOF:
      return convertible_roof(GTAV_NATIVE_SHELL_ACTION_RAISE_VEHICLE_ROOF, 1);
    case GTAV_NATIVE_SHELL_ACTION_LOWER_VEHICLE_ROOF:
      return convertible_roof(GTAV_NATIVE_SHELL_ACTION_LOWER_VEHICLE_ROOF, 0);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WARDROBE_SLOT:
      return cycle_wardrobe_slot(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WARDROBE_STYLE:
      return cycle_wardrobe_style(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WARDROBE_TEXTURE:
      return cycle_wardrobe_texture(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_SAVED_VEHICLE_SLOT:
      return cycle_saved_vehicle_slot(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OUTFIT_SLOT:
      return cycle_outfit_slot(param);
    case GTAV_NATIVE_SHELL_ACTION_WARDROBE_RESET:
      return wardrobe_reset();
    case GTAV_NATIVE_SHELL_ACTION_WARDROBE_CLEAR_PROP:
      return wardrobe_clear_prop();
    case GTAV_NATIVE_SHELL_ACTION_SAVE_OUTFIT:
      return save_outfit();
    case GTAV_NATIVE_SHELL_ACTION_APPLY_OUTFIT:
      return apply_outfit();
    case GTAV_NATIVE_SHELL_ACTION_SAVE_VEHICLE:
      return save_vehicle();
    case GTAV_NATIVE_SHELL_ACTION_PLAY_EMOTE:
      return play_emote(param);
    case GTAV_NATIVE_SHELL_ACTION_STOP_EMOTE:
      return stop_emote();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_EMOTE_LOOP:
      return toggle_emote_loop();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_TINT:
      return cycle_weapon_tint(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_COMPONENT:
      return cycle_weapon_component(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_SUPP:
      return cycle_weapon_attachment(action, GTAV_WATTACH_SUPP, param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_SCOPE:
      return cycle_weapon_attachment(action, GTAV_WATTACH_SCOPE, param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_GRIP:
      return cycle_weapon_attachment(action, GTAV_WATTACH_GRIP, param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_CLIP:
      return cycle_weapon_attachment(action, GTAV_WATTACH_CLIP, param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_FLASH:
      return cycle_weapon_attachment(action, GTAV_WATTACH_FLASH, param);
    case GTAV_NATIVE_SHELL_ACTION_SAVE_MAP:
      return save_map();
    case GTAV_NATIVE_SHELL_ACTION_LOAD_MAP:
      return load_map();
    case GTAV_NATIVE_SHELL_ACTION_CANCEL_MAP_LOAD:
      return cancel_map_load();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_AUTOPILOT_MODE:
      return cycle_autopilot_mode(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_AUTOPILOT_AGGRESSION:
      return cycle_autopilot_aggression(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_AUTOPILOT_SPEED:
      return cycle_autopilot_speed(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_FLY_MODE:
      return cycle_fly_mode(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_FLY:
      return cycle_vehicle_fly(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ACTIVE_GUN:
      return cycle_active_gun(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WIND:
      return cycle_wind(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CAM_SHAKE:
      return cycle_cam_shake(param);
    case GTAV_NATIVE_SHELL_ACTION_FREE_CAM:
      return enter_free_cam();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_FREE_CAM_SPEED:
      return cycle_free_cam_speed(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_NO_RELOAD:
      return toggle_no_reload();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SLIPPERY:
      return toggle_slippery();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_EXPLOSIVE_MELEE:
      return toggle_explosive_melee();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ENTITY_ALPHA:
      return cycle_entity_alpha(param);
    case GTAV_NATIVE_SHELL_ACTION_STOP_AUTOPILOT:
      return stop_autopilot();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_HEALTH:
      return cycle_bodyguard_health(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_ARMOR:
      return cycle_bodyguard_armor(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_BODYGUARD_INVINCIBLE:
      return toggle_bodyguard_invincible();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_FORMATION:
      return cycle_bodyguard_formation(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_AGGRESSION:
      return cycle_bodyguard_aggression(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_WEAPON:
      return cycle_bodyguard_weapon(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_ACCURACY:
      return cycle_bodyguard_accuracy(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_BODYGUARD_BLIPS:
      return toggle_bodyguard_blips();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_0:
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_1:
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_2:
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_3:
      return cycle_keybind(action - GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_0, param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_NIGHT_VISION:
      return toggle_night_vision();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SEETHROUGH:
      return toggle_seethrough();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TIMECYCLE:
      return cycle_timecycle(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ANIMPOSTFX:
      return cycle_animpostfx(param);
    // Game-thread actions reach here only in a non-gated build; their entity/ped-task
    // natives are never safe worker-direct, so refuse (the gated build enqueues them).
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_EXPLOSION_PLAYER:
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_EXPLOSION_WAYPOINT:
    case GTAV_NATIVE_SHELL_ACTION_FORCE_RAGDOLL:
    case GTAV_NATIVE_SHELL_ACTION_DELETE_VEHICLE:
    case GTAV_NATIVE_SHELL_ACTION_GIVE_MAX_AMMO:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_VEHICLES:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_PEDS:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_OBJECTS:
    case GTAV_NATIVE_SHELL_ACTION_CLEAR_SPAWNED_ALL:
    case GTAV_NATIVE_SHELL_ACTION_BRING_BODYGUARDS:
    case GTAV_NATIVE_SHELL_ACTION_DISMISS_BODYGUARDS:
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_CROWD:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MAINTAIN_CROWD:
    case GTAV_NATIVE_SHELL_ACTION_SHOW_PACK_CARD:
    case GTAV_NATIVE_SHELL_ACTION_RELEASE_PACK_CARD:
    case GTAV_NATIVE_SHELL_ACTION_REGISTER_PACK:
    case GTAV_NATIVE_SHELL_ACTION_REQUEST_PACK_CARD:
    case GTAV_NATIVE_SHELL_ACTION_INSPECT_PACK:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_ARCHIVE:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_DATA:
    case GTAV_NATIVE_SHELL_ACTION_PUMP_PACK_DATA:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_TYP:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_MAP:
    case GTAV_NATIVE_SHELL_ACTION_FINISH_PACK_MAP:
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PACK_BOUNDS:
    case GTAV_NATIVE_SHELL_ACTION_ADD_PACK_LABELS:
    case GTAV_NATIVE_SHELL_ACTION_APPLY_PACK_TIMECYCLE:
    case GTAV_NATIVE_SHELL_ACTION_PLAY_PACK_PTFX:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_COMPONENT:
    case GTAV_NATIVE_SHELL_ACTION_PACK_HIDE:
    case GTAV_NATIVE_SHELL_ACTION_REVERT_PACK_OVERRIDES:
      return unavailable(action, "needs main-thread hook (not yet enabled)");
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CLOCK_HOUR:
      return cycle_clock_hour(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TIME_SCALE:
      return cycle_time_scale(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_GRAVITY:
      return cycle_gravity(param);
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_HUD:
      return toggle_hud();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_HUD_SPEEDO:
      return toggle_hud_speedo();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_HUD_COORDS:
      return toggle_hud_coords();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_HUD_FPS:
      return toggle_hud_fps();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_HUD_DISTANCE:
      return toggle_hud_distance();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_MOVE_RATE:
      return cycle_move_rate(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_SPAWN_AT:
      return cycle_object_spawn_at(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_DISTANCE:
      return cycle_object_distance(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_HEADING:
      return cycle_object_heading(param);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_ON_GROUND:
      return cycle_object_on_ground(param);
    case GTAV_NATIVE_SHELL_ACTION_MOVE_LAST_OBJECT:
      // Worker-direct: only flips transient flags + raises a menu-hide request (no entity
      // native here). The game-thread driver acquires + drives the object next frame.
      return enter_object_move_mode();
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_AUTO_EDIT_OBJECT:
      return toggle_auto_edit_object();
    case GTAV_NATIVE_SHELL_ACTION_PRESET_PARKOUR:
      return preset_parkour();
    case GTAV_NATIVE_SHELL_ACTION_SAVE_PROFILE:
      return gtav_features_profile_save_default() == 0 ? ok(action, "profile saved")
                                                       : failed(action, "profile save failed");
    case GTAV_NATIVE_SHELL_ACTION_LOAD_PROFILE:
      return gtav_features_profile_load_default() == 0 ? ok(action, "profile loaded")
                                                       : unavailable(action, "no saved profile");
    default:
      return unavailable(action, "unsupported feature action");
  }
}
