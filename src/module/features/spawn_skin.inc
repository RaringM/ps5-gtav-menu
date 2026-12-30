// Vehicle spawn + ped skin (model streaming, hash jobs, preload/prewarm)
//
// Source fragment of features.cpp, textually included inside its anonymous
// namespace -- these stay file-local statics sharing g_n / g_state and the
// helpers defined in features.cpp. Not a standalone translation unit.

static int wait_for_model(uint32_t model, int allow_block) {
  // Request the model and poll until streamed. allow_block=1 (worker/preload
  // context) spins up to ~1.5s; allow_block=0 (game-thread frame-hook context)
  // must NOT block -- a 1.5s spin inside the per-frame hook would stall the
  // script thread and freeze the game, so it does a single request + check. The
  // spawn-hash job requeues itself while the model is pending.
  // allow_block doubles as the worker-lane flag (see invoke_*_ctx): worker can block.
  const int worker = allow_block;
  invoke_void_ctx(worker, g_n.request_model, model);
  if (!allow_block) {
    return invoke_return_ctx<int>(worker, g_n.has_model_loaded, model);
  }
  for (int i = 0; i < 150; ++i) {
    if (invoke_return_ctx<int>(worker, g_n.has_model_loaded, model)) return 1;
    usleep(10000);
    invoke_void_ctx(worker, g_n.request_model, model);
  }
  return invoke_return_ctx<int>(worker, g_n.has_model_loaded, model);
}

static float f32_from_bits(uint32_t bits) {
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

static uint32_t direct_spawn_result(uint32_t result, const char* message) {
  g_state.last_action = GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE;
  g_state.last_result = result;
  set_message(message);
  gtav_status_event(GTAV_MENU_EVENT_NATIVE_SHELL, message);
  return result;
}

// --- Model pre-warm (game-thread) ---------------------------------------------------------
//
// Warming a model means issuing REQUEST_MODEL so the streamer loads it BEFORE a spawn/skin is
// confirmed -- then the drained spawn job finds HAS_MODEL_LOADED already true and reaches
// CREATE_VEHICLE on its FIRST game-thread fire instead of re-queueing for seconds while the
// model streams. REQUEST_MODEL / IS_MODEL_VALID are NOT worker-safe (on hardware, issuing them
// from the scePad worker faulted GTA to the dashboard), so the warm
// runs on the GAME thread as a lightweight PREWARM_MODEL job drained by the frame hook -- the
// exact lane the spawn/skin jobs already use. The worker only records the desired model and,
// edge-triggered, enqueues the job; every streaming-native call happens in
// run_prewarm_model_job() below.

// Pre-warm progress marker (diagnostics), written on the game thread: 0 idle, 1 streaming
// (requeued), 2 resident (ready), 3 gave up (deadline/queue full). Exported like
// gtav_spawn_stage so a status/crash read can see the warmer's state.
extern "C" {
volatile uint32_t gtav_prewarm_stage = 0;
}

// The model the worker wants kept warm right now (0 = none). Written on the scePad worker
// (gtav_features_prewarm_enqueue), read on the game thread (run_prewarm_model_job), so the job
// always converges to the LATEST request and any stale queued job is harmless. volatile for
// cross-thread visibility -- a plain 32-bit store/load, no dependent data rides it.
static volatile uint32_t g_prewarm_target_model = 0;

// Worker-safe: record the model to keep warm and, on change, kick a game-thread PREWARM job.
// 0 means "stop warming" (cursor left the spawn rows). NEVER calls a streaming native on the
// worker. The hover preload is retired, so this is now a no-op: cold models stream through the
// game-thread spawn job.
static void prewarm_enqueue(uint32_t model) {
  (void)model;
}

// Non-blocking preload of the vehicle model under the menu cursor. Called every worker tick
// with the highlighted vehicle's model hash, or 0 when the cursor is not on a spawn row (or
// the menu is hidden), so the previously-warmed model is released and scrolling the browser
// does not pin every model. Worker-safe: it only records the target and enqueues a game-thread
// PREWARM job -- the REQUEST_MODEL itself runs on the game thread. The actual CREATE_VEHICLE
// still runs from the drained spawn job (which re-requests the model itself), so the preload
// is a pure accelerator: a failed/cold preload never blocks or breaks a spawn.
extern "C" void gtav_features_preload_highlighted_vehicle(uint32_t model) {
  prewarm_enqueue(model);
}

// One-shot pre-warm issued at the moment a spawn/skin is QUEUED, so an instant select (no
// hover dwell) still starts model streaming at queue time. Shares prewarm_enqueue's single
// warming slot with the hover preload (one game-thread REQUEST_MODEL owner / one release).
extern "C" void gtav_features_prewarm_model_hash(uint32_t model) {
  if (model) prewarm_enqueue(model);
}

// Spawn progress marker, written on the game/script thread as the drained spawn job
// advances through GTA's vehicle natives. Exported (external linkage) so the loader /
// ps5debug can read it after a game-thread fault to pinpoint WHICH native died -- such
// a fault is otherwise opaque. 0 = idle/clean. Stages:
//   1 entered  2 model-ready  3 have-ped  4 have-coords  5 create-vehicle  6 configure  7 done
// A crash read of 5 => died in CREATE_VEHICLE; 3 => died in GET_ENTITY_COORDS;
// 6 => died configuring the spawned vehicle. 7 (or 0 after) => spawn completed.
extern "C" {
volatile uint32_t gtav_spawn_stage = 0;
}

// Weapon progress marker, same idea as gtav_spawn_stage: written on the game/script
// thread as give_weapons()/remove_weapons() walk GTA's weapon natives, so a fault is
// localizable from a crash read instead of being opaque. 0 = idle/clean.
//   give_weapons:   1 entered  2 ped-valid  100+i about-to-give catalog weapon i
//   remove_weapons: 10 entered 11 ped-valid 12 about-to-remove-all
// A crash read of 100+i => died in GIVE_WEAPON_TO_PED for weapon index i;
// 12 => died in REMOVE_ALL_PED_WEAPONS. 0 after => completed cleanly.
extern "C" {
volatile uint32_t gtav_weapon_stage = 0;
}

// Skin progress marker, same idea as gtav_spawn_stage/gtav_weapon_stage: written on the
// game/script thread as gtav_features_run_skin_hash_job() walks GTA's model + player natives,
// so a fault (SET_PLAYER_MODEL recreates the player ped -- the most invasive action) is
// localizable from a crash read instead of being opaque. 0 = idle/clean.
//   1 entered (streaming/validate)  2 model resident  3 about-to SET_PLAYER_MODEL
//   4 about-to SET_PED_DEFAULT_COMPONENT_VARIATION  5 about-to SET_MODEL_AS_NO_LONGER_NEEDED
// A crash read of 3 => died in SET_PLAYER_MODEL; 4 => component variation. 0 after => clean.
extern "C" {
volatile uint32_t gtav_skin_stage = 0;
}

// Bounded immutable submissions. Slot state publishes payload before queue visibility.
struct VehicleSpawnRequest {
  uint32_t state, token, model, saved, action, abort_token;
  uint32_t mods[GTAV_SAVED_VEHICLE_MOD_SLOTS];
  int policy[6];
  time_t deadline;
  uint32_t attempts, last_frame, requested, reported;
};
static VehicleSpawnRequest g_vehicle_requests[32];
static uint32_t g_vehicle_request_serial;
static uint32_t g_vehicle_requests_cancelled;
static uint32_t g_spawn_publishers;
struct SpawnPublisher {
  bool admitted = false;
  SpawnPublisher() {
    uint32_t state = __atomic_load_n(&g_spawn_publishers, __ATOMIC_ACQUIRE);
    while (!(state & 0x80000000u) && (state & 0x7fffffffu) != 0x7fffffffu) {
      if (__atomic_compare_exchange_n(&g_spawn_publishers, &state, state + 1, false,
                                      __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        admitted = true;
        break;
      }
    }
  }
  ~SpawnPublisher() {
    if (admitted) __atomic_fetch_sub(&g_spawn_publishers, 1u, __ATOMIC_RELEASE);
  }
};
static uint32_t g_spawn_cancel_cutoff[5];
static unsigned spawn_request_family(uint32_t action) {
  switch (action) {
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_PED:
      return 1;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT:
      return 2;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD:
      return 3;
    case GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL:
      return 4;
    default:
      return 0;
  }
}
// action==0 cancels the existing set without closing admission for future requests.
static void spawn_requests_cancel_existing(uint32_t action = 0) {
  const uint32_t cutoff = __atomic_load_n(&g_vehicle_request_serial, __ATOMIC_ACQUIRE);
  for (unsigned i = 0; i < 5; ++i) {
    if (action && i != spawn_request_family(action)) continue;
    uint32_t old = __atomic_load_n(&g_spawn_cancel_cutoff[i], __ATOMIC_RELAXED);
    while (old < cutoff &&
           !__atomic_compare_exchange_n(&g_spawn_cancel_cutoff[i], &old, cutoff, false,
                                        __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
    }
  }
}
static bool spawn_request_cancelled(const VehicleSpawnRequest* r) {
  return __atomic_load_n(&r->abort_token, __ATOMIC_ACQUIRE) >= r->token ||
         __atomic_load_n(&g_vehicle_requests_cancelled, __ATOMIC_ACQUIRE) ||
         r->token <= __atomic_load_n(&g_spawn_cancel_cutoff[spawn_request_family(r->action)],
                                     __ATOMIC_ACQUIRE);
}
static VehicleSpawnRequest* g_active_vehicle_request;
static bool scene_model_requested(uint32_t model);
static bool spawn_model_requested(uint32_t model) {
  for (auto& r : g_vehicle_requests)
    if (__atomic_load_n(&r.state, __ATOMIC_ACQUIRE) == 2 && r.requested && r.model == model)
      return true;
  return false;
}

static uint32_t spawn_request_create(uint32_t model, const uint32_t* mods,
                                     uint32_t action = GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE) {
  const SpawnPublisher publisher;
  if (!publisher.admitted) return 0;
  if (__atomic_load_n(&g_vehicle_requests_cancelled, __ATOMIC_ACQUIRE)) return 0;
  for (auto& r : g_vehicle_requests) {
    uint32_t empty = 0;
    if (!__atomic_compare_exchange_n(&r.state, &empty, 1u, false, __ATOMIC_ACQUIRE,
                                     __ATOMIC_RELAXED))
      continue;
    uint32_t serial = __atomic_load_n(&g_vehicle_request_serial, __ATOMIC_RELAXED);
    do {
      if (serial == UINT32_MAX) {
        __atomic_store_n(&r.state, 0u, __ATOMIC_RELEASE);
        return 0;
      }
    } while (!__atomic_compare_exchange_n(&g_vehicle_request_serial, &serial, serial + 1, false,
                                          __ATOMIC_RELAXED, __ATOMIC_RELAXED));
    __atomic_store_n(&r.token, serial + 1, __ATOMIC_RELAXED);
    r.model = model;
    r.action = action;
    r.saved = mods != nullptr;
    r.policy[0] = g_spawn_preserve_speed;
    r.policy[1] = g_spawn_aircraft_in_flight;
    r.policy[2] = g_spawn_replace_previous;
    r.policy[3] = g_spawn_upgraded_enabled;
    r.policy[4] = g_spawn_maxed_enabled;
    r.policy[5] = g_spawn_invincible_enabled;

    if (mods) memcpy(r.mods, mods, sizeof(r.mods));
    r.deadline = 0;
    r.attempts = r.requested = r.reported = 0;
    r.last_frame = UINT32_MAX;
    __atomic_store_n(&r.state, 2u, __ATOMIC_RELEASE);
    return serial + 1;
  }
  return 0;
}
static VehicleSpawnRequest* spawn_request_find(uint32_t token) {
  for (auto& r : g_vehicle_requests)
    if (__atomic_load_n(&r.state, __ATOMIC_ACQUIRE) == 2 &&
        __atomic_load_n(&r.token, __ATOMIC_RELAXED) == token)
      return &r;
  return nullptr;
}
static void spawn_request_abort(uint32_t token) {
  auto* r = spawn_request_find(token);
  if (!r) return;
  uint32_t old = __atomic_load_n(&r->abort_token, __ATOMIC_RELAXED);
  while (old < token && !__atomic_compare_exchange_n(&r->abort_token, &old, token, false,
                                                     __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
  }
}
static int spawn_policy(unsigned index, int current) {
  return g_active_vehicle_request ? g_active_vehicle_request->policy[index] : current;
}
static void release_vehicle_model(int worker, uint32_t model) {
  // The request owns the release when creation is running inside a request.
  if (!g_active_vehicle_request && g_n.set_model_as_no_longer_needed)
    invoke_void_ctx(worker, g_n.set_model_as_no_longer_needed, model);
}
static void spawn_request_retire(VehicleSpawnRequest* r) {
  if (r->requested && g_n.set_model_as_no_longer_needed) {
    bool shared = false;
    for (auto& other : g_vehicle_requests)
      if (&other != r && __atomic_load_n(&other.state, __ATOMIC_ACQUIRE) == 2 && other.requested &&
          other.model == r->model)
        shared = true;
    if (!shared && !scene_model_requested(r->model))
      invoke_void_ctx(0, g_n.set_model_as_no_longer_needed, r->model);
  }
  __atomic_store_n(&r->state, 0u, __ATOMIC_RELEASE);
}
static void spawn_requests_cancel_all() {
  __atomic_fetch_or(&g_spawn_publishers, 0x80000000u, __ATOMIC_ACQ_REL);
  __atomic_store_n(&g_vehicle_requests_cancelled, 1u, __ATOMIC_RELEASE);
}
static int spawn_requests_busy() {
  if (__atomic_load_n(&g_spawn_publishers, __ATOMIC_ACQUIRE) & 0x7fffffffu) return 1;
  for (auto& r : g_vehicle_requests)
    if (__atomic_load_n(&r.state, __ATOMIC_ACQUIRE)) return 1;
  return 0;
}
[[maybe_unused]] static void spawn_requests_cleanup_tick() {
  for (auto& r : g_vehicle_requests)
    if (__atomic_load_n(&r.state, __ATOMIC_ACQUIRE) == 2 && spawn_request_cancelled(&r))
      spawn_request_retire(&r);
}

// Defined in saved_vehicles.inc: apply only the active immutable request snapshot.
static void saved_vehicle_build_begin(uint32_t model);
static void saved_vehicle_build_end();

// Limit saved-build application to the active creation attempt.
struct SavedVehicleBuildScope {
  explicit SavedVehicleBuildScope(uint32_t model) {
    saved_vehicle_build_begin(model);
  }
  ~SavedVehicleBuildScope() {
    saved_vehicle_build_end();
  }
  SavedVehicleBuildScope(const SavedVehicleBuildScope&) = delete;
  SavedVehicleBuildScope& operator=(const SavedVehicleBuildScope&) = delete;
};

static uint32_t spawn_vehicle_model_hash(uint32_t model, int allow_block) {
  const SavedVehicleBuildScope saved_build(model);
  gtav_spawn_stage = 1;
  g_state.last_param = model;
#if defined(GTAV_MENU_ENABLE_SCRIPT_GLOBALS) && GTAV_MENU_ENABLE_SCRIPT_GLOBALS
  // The global prevents shop_controller from ejecting the player from MP/DLC
  // vehicles. Demand-arm it here as well as at menu activation so mailbox/direct
  // job callers cannot bypass the contract. The state machine is bounded and this
  // call runs on the verified game thread. If it cannot prove + read back the flag,
  // fail before CREATE_VEHICLE instead of spawning a car that will be reclaimed.
  GtavScriptGlobalsStatus script_globals{};
  gtav_script_globals_arm();
  // IDLE selects DIRECT/DERIVE on the first step and performs the bounded
  // validation/write on the second. Usually the per-frame tick has already done
  // both while this spawn job waited for its next-frame/model gate.
  for (int step = 0; step < 2 && script_globals.state != GTAV_SCRIPT_GLOBALS_DONE &&
                     script_globals.state != GTAV_SCRIPT_GLOBALS_FAILED;
       ++step) {
    gtav_script_globals_tick(&script_globals);
  }
  if (script_globals.state != GTAV_SCRIPT_GLOBALS_DONE) {
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_UNAVAILABLE,
                               "vehicle session guard not ready; retry");
  }
#endif
  if (!g_n.create_vehicle || !g_n.request_model || !g_n.has_model_loaded || !g_n.player_ped_id ||
      !g_n.get_entity_coords || !g_n.get_vehicle_ped_is_in || !g_n.set_ped_into_vehicle ||
      !g_n.delete_entity) {
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_UNAVAILABLE, "missing vehicle spawn natives");
  }
  if (g_n.is_model_valid && !invoke_return<int>(g_n.is_model_valid, model)) {
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, "model not valid");
  }
  if (g_n.is_model_in_cdimage && !invoke_return<int>(g_n.is_model_in_cdimage, model)) {
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, "model not in cdimage");
  }
  if (!wait_for_model(model, allow_block)) {
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, "model not loaded");
  }
  gtav_spawn_stage = 2;

  int ped = native_player_ped_id();
  // Entity-creating natives need a live player ped (and thus an active game world).
  // Calling GET_ENTITY_COORDS / CREATE_VEHICLE with an invalid ped -- e.g. on a loading
  // screen, in a cutscene, or before the world is up -- faults the game thread. Bail
  // gracefully so the menu reports it instead of crashing GTA.
  if (ped <= 0) {
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED,
                               "no valid player ped (be in active gameplay)");
  }
  gtav_spawn_stage = 3;
  const int previous_menu_vehicle = g_last_spawned_vehicle;
  int previous_owned = 0;
  if (previous_menu_vehicle > 0 && roster_handle_alive(previous_menu_vehicle)) {
    for (int i = 0; i < g_spawned_vehicle_count; ++i) {
      if (g_spawned_vehicle_roster[i] == previous_menu_vehicle) {
        previous_owned = 1;
        break;
      }
    }
  }
  // Refuse before creation even for replacement: deletion may fail.
  if (spawned_vehicle_room() <= 0) {
    if (g_n.set_model_as_no_longer_needed) release_vehicle_model(allow_block, model);
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, kSpawnedVehiclesFull);
  }
  int occupied = invoke_return<int>(g_n.get_vehicle_ped_is_in, ped, 0);
  if (occupied < 0) occupied = 0;
  const int anchor = occupied ? occupied : ped;
  Vec3 pos = invoke_vector(g_n.get_entity_coords, anchor, 1);
  float speed = occupied && spawn_policy(0, g_spawn_preserve_speed) && g_n.get_entity_speed
                    ? invoke_return<float>(g_n.get_entity_speed, occupied)
                    : 0.0f;
  if (!__builtin_isfinite(speed) || speed < 0.0f) speed = 0.0f;
  int cls = g_n.get_vehicle_class_from_name
                ? invoke_return<int>(g_n.get_vehicle_class_from_name, model)
                : -1;
  const int airborne = spawn_policy(1, g_spawn_aircraft_in_flight) && (cls == 15 || cls == 16);
  float sx = pos.x + f32_from_bits(0x40a00000u);  // 5.0f
  float sy = pos.y;
  float sz = pos.z + f32_from_bits(0x3f800000u);  // 1.0f
  // Keep a foreign vehicle intact and avoid creating its replacement inside it.
  if (occupied && occupied == previous_menu_vehicle && previous_owned &&
      spawn_policy(2, g_spawn_replace_previous))
    sx = pos.x;
  float heading =
      g_n.get_entity_heading ? invoke_return<float>(g_n.get_entity_heading, anchor) : 0.0f;
  if (airborne) {
    sz = pos.z + 60.0f;
    if (speed < 55.0f) speed = 55.0f;
  }
  gtav_spawn_stage = 4;

  const int worker = allow_block;
  gtav_spawn_stage = 5;
  int vehicle =
      invoke_return_ctx<int>(worker, g_n.create_vehicle, model, sx, sy, sz, heading, 0, 0);
  if (!vehicle) {
    if (g_n.set_model_as_no_longer_needed) release_vehicle_model(worker, model);
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, "create vehicle failed");
  }
  track_spawned_vehicle(vehicle);
  gtav_spawn_stage = 6;

  if (g_n.set_entity_as_mission_entity)
    invoke_void_ctx(worker, g_n.set_entity_as_mission_entity, vehicle, 1, 1);
  if (!airborne && g_n.set_vehicle_on_ground_properly)
    invoke_void_ctx(worker, g_n.set_vehicle_on_ground_properly, vehicle);
  if (g_n.set_vehicle_engine_on)
    invoke_void_ctx(worker, g_n.set_vehicle_engine_on, vehicle, 1, 1, 0);
  apply_spawn_vehicle_defaults(worker, vehicle);
  invoke_void_ctx(worker, g_n.set_ped_into_vehicle, ped, vehicle, -1);
  const int seated = invoke_return_ctx<int>(worker, g_n.get_vehicle_ped_is_in, ped, 0) == vehicle;
  if (!seated) {
    invoke_void_ctx(worker, g_n.delete_entity, &vehicle);
    if (g_n.set_model_as_no_longer_needed) release_vehicle_model(worker, model);
    gtav_spawn_stage = 0;
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, "vehicle seat transfer failed");
  }
  if (g_n.set_vehicle_forward_speed && speed > 0.0f)
    invoke_void_ctx(worker, g_n.set_vehicle_forward_speed, vehicle, speed);
  // The roster is the authority: world and mission vehicles are never eligible. The old car is
  // claimed first, as Delete Vehicle and Clear Vehicles do; one the game kept stays tracked, so
  // Clear Vehicles can still delete it (on PS4 an unclaimed car outlived its delete, left the
  // roster and was never cleared).
  if (spawn_policy(2, g_spawn_replace_previous) && previous_owned &&
      previous_menu_vehicle != vehicle && g_n.delete_entity) {
    for (int i = 0; i < g_spawned_vehicle_count; ++i) {
      if (g_spawned_vehicle_roster[i] != previous_menu_vehicle) continue;
      int owned = previous_menu_vehicle;
      if (g_n.set_entity_as_mission_entity)
        invoke_void_ctx(worker, g_n.set_entity_as_mission_entity, owned, 1, 1);
      invoke_void_ctx(worker, g_n.delete_entity, &owned);
      if (!roster_handle_alive(previous_menu_vehicle)) g_spawned_vehicle_roster[i] = 0;
      break;
    }
  }
  // Re-stamp mission-entity ownership AFTER seating. MP-only models (e.g. Apocalypse Bruiser)
  // were getting reclaimed by the population/streaming manager shortly after spawn, ejecting
  // the player; claiming the vehicle as a mission entity again once the ped is in it makes the
  // game keep it. (set_entity_as_mission_entity(entity, isMission=1, grabFromOtherScript=1).)
  // NOTE: needs on-hardware iteration -- some MP models may still eject via game scripts; the
  // fuller fix (SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER / population suppression) needs new natives.
  if (g_n.set_entity_as_mission_entity)
    invoke_void_ctx(worker, g_n.set_entity_as_mission_entity, vehicle, 1, 1);

  // Release the model LAST, after the vehicle exists, is owned, and the ped is seated, so the
  // streamer never frees it out from under the seat assignment.
  if (g_n.set_model_as_no_longer_needed) release_vehicle_model(worker, model);

  g_last_spawned_vehicle = vehicle;
  gtav_spawn_stage = 7;
  if (spawn_policy(2, g_spawn_replace_previous) && previous_owned &&
      previous_menu_vehicle != vehicle && roster_handle_alive(previous_menu_vehicle))
    return direct_spawn_result(GTAV_FEATURE_RESULT_FAILED,
                               "spawned vehicle; previous vehicle cleanup pending");
  return direct_spawn_result(GTAV_FEATURE_RESULT_OK, "spawned vehicle");
}

// Hard ceiling on real (frame-advanced) streaming attempts for one in-flight request,
// independent of the wall clock. The wall-clock budget alone is NOT sufficient: its
// deadline lives in a single static per job family while the hook's queue can hold jobs
// for DIFFERENT models at once, so two spawns in flight each reset the other's deadline on
// every execution and the budget never expires. On hardware: ~606k requeues against an
// 8s budget, which saturated the game thread and hung GTA. This cap cannot be reset by an
// interleaved request -- only a terminal status clears it -- so total work stays bounded
// however the queue interleaves. ~2x the frames in the wall-clock budget at 60fps.
#ifndef GTAV_MODEL_STREAM_MAX_ATTEMPTS
#define GTAV_MODEL_STREAM_MAX_ATTEMPTS 960u
#endif

// Shared game-thread model-streaming step for the spawn jobs (vehicle / ped / object /
// bodyguard). The caller has already recorded *pending = model + a deadline and checked
// readiness/validity; this issues REQUEST_MODEL once and reports whether the model is resident,
// still streaming (self-requeued onto the frame hook), or terminally failed -- centralizing the
// frame-hook requeue + deadline/queue-full handling that every job otherwise copy-pastes. It
// clears *pending on every terminal status except LOADED, where the caller clears it after the
// spawn succeeds. The caller maps the returned status onto its own result reporter + message.
enum ModelStreamStatus {
  MODEL_STREAM_LOADED,        // resident -> caller spawns now
  MODEL_STREAM_PENDING,       // still streaming, requeued onto the frame hook
  MODEL_STREAM_QUEUE_FULL,    // frame-hook job queue full
  MODEL_STREAM_NO_HOOK,       // no frame hook in this build
  MODEL_STREAM_TIMEOUT,       // streaming wall-clock budget exhausted
  MODEL_STREAM_NOT_RESIDENT,  // cold model, and issuing the request would poison the streamer
};

// Per-job-family streaming state.
//
// Every field here used to be a function-local `static` shared by ALL the streaming families
// (vehicle / ped / object / bodyguard / prewarm), which was wrong in two ways that both showed up
// live:
//   * `attempts` -- a terminal status in one family zeroed another family's accumulated budget, so
//     GTAV_MODEL_STREAM_MAX_ATTEMPTS was not per-request as its comment claims.
//   * `last_frame` -- the frame claim was global, so with two streaming jobs in flight the first
//     to run each frame consumed the frame and the other starved. They alternated frames at best.
// Giving each family its own instance makes the budget and the frame claim mean what they say.
typedef struct ModelStreamJob {
  uint32_t pending;     // model currently in flight for this family (0 = idle)
  time_t deadline;      // wall-clock give-up for `pending`
  uint32_t attempts;    // frame-advanced attempts spent on `pending`
  uint32_t last_frame;  // frame this family last claimed
  uint32_t reported;    // model the "pending" status has already been reported for
} ModelStreamJob;

// Has the game rendered a new frame since this family's last streaming step?
//
// The frame hook CHAINS a native the scripts call many times per rendered frame -- on the
// PLAYER_PED_ID lane that measured ~8235 fires/sec, i.e. ~137 per frame. The streamer,
// however, makes progress per FRAME. Re-issuing REQUEST_MODEL on every fire therefore does
// no extra good and actively harms: it re-registers the same request ~137x per frame and
// floods the streaming system, which is how a single spawn ran up 2.7M drained jobs and
// left the model permanently "pending" (seen on hardware).
//
// Returning 0 means "defer": the caller requeues without touching a native, so the job
// stays alive and its wall-clock deadline keeps running, but the streamer is touched at
// most once per frame. Mirrors reassert_toggles_game_thread()'s GET_FRAME_COUNT gate.
// Without the counter resolved there is nothing to gate on, so fall back to per-fire.
static int model_stream_frame_advanced(ModelStreamJob* job) {
  if (!g_n.get_frame_count) return 1;
  const uint32_t frame = invoke_return<uint32_t>(g_n.get_frame_count);
  if (frame == job->last_frame) return 0;
  job->last_frame = frame;
  return 1;
}

// Requeue this streaming job unchanged, doing no native work. Shared by the frame-gate defer path
// and the "still streaming" tail below.
static ModelStreamStatus model_stream_requeue([[maybe_unused]] uint32_t action,
                                              [[maybe_unused]] uint32_t model,
                                              ModelStreamJob* job) {
#if GTAV_MENU_ENABLE_FRAME_HOOK
  if (gtav_frame_hook_enqueue(action, model)) {
    return MODEL_STREAM_PENDING;
  }
  job->pending = 0;
  return MODEL_STREAM_QUEUE_FULL;
#else
  job->pending = 0;
  return MODEL_STREAM_NO_HOOK;
#endif
}

// Adopt `model` as this family's in-flight request if it is new, (re)arming the wall-clock budget.
// Split out of the job bodies so the deadline/attempt reset happens in exactly one place.
static void model_stream_adopt(uint32_t model, ModelStreamJob* job) {
  if (job->pending == model) return;
  job->pending = model;
  job->deadline = time(NULL) + GTAV_MODEL_STREAM_WAIT_SECONDS;
  job->attempts = 0;
  job->reported = 0;
}

// Should this streaming job stand down until the game renders another frame?
//
// Call this EXACTLY ONCE per job execution, at the very top of the body, before any native. It is
// check-and-set on the frame: the first call in a new frame claims it and returns 0 (proceed),
// later calls return 1 after silently requeueing. Calling it twice in one execution is a bug --
// the first call claims the frame, the second then defers unconditionally, so the job requeues
// forever (on hardware: jobs_run climbing ~16k/sec with gtav_spawn_stage stuck at 0).
//
// Deferred fires are deliberately silent: at ~137 fires per frame per job, reporting them would
// push a status event per fire, evicting the 16-slot event ring in milliseconds and hiding the
// result an operator is waiting for.
//
// Gating the WHOLE body (not just the REQUEST_MODEL call) keeps every native the job issues,
// the terminal SET_MODEL_AS_NO_LONGER_NEEDED included, to one execution per frame.
[[maybe_unused]] static int model_stream_defer_to_next_frame(uint32_t action, uint32_t model,
                                                             ModelStreamJob* job) {
  // Adopt FIRST so the wall-clock budget is armed before anything can defer.
  model_stream_adopt(model, job);
  if (model_stream_frame_advanced(job)) return 0;
  (void)model_stream_requeue(action, model, job);
  return 1;
}

// Should the caller report "model pending" for this execution?
//
// Edge-triggered: once per in-flight model, not once per frame. The frame gate already cut the
// rate from ~8235/s to ~60/s, but the status ring is 16 slots, so even 60 writes/sec evicts
// everything else ~4x a second and hides exactly the result the operator is waiting for -- and
// each write is a string copy inside the drain's critical section.
[[maybe_unused]] static int model_stream_should_report_pending(ModelStreamJob* job) {
  if (job->reported == job->pending) return 0;
  job->reported = job->pending;
  return 1;
}

#if GTAV_MENU_ENABLE_FRAME_HOOK
extern "C" {
volatile uint32_t gtav_ms_requests_issued = 0;
}
#endif

[[maybe_unused]] static ModelStreamStatus model_stream_step(uint32_t action, uint32_t model,
                                                            ModelStreamJob* job) {
#if GTAV_MENU_STREAM_RESIDENT_ONLY
  // Refuse to request a model that is not ALREADY resident.
  //
  // Cold streaming has never worked on either build -- a requested-but-not-resident model sits at
  // strStreamingInfo status 2 indefinitely -- so this removes no working functionality. It is also
  // correlated with a harmful state: the ring consumer in the pump 0x35633f0 stops at the first
  // slot whose completion flag ([slot + 0x1848]) is clear, so one never-completing read can freeze
  // the ring `tail` and block completed reads behind it, and a stuck ring was directly observed.
  //
  // Whether OUR request CAUSES that jam is NOT established -- a process whose injection failed and
  // rolled back (no worker, no hook, no spawn) reached the same saturated ring state. Either way
  // this guard is the conservative choice.
  if (!invoke_return_ctx<int>(0, g_n.has_model_loaded, model)) {
    job->attempts = 0;
    job->pending = 0;
    return MODEL_STREAM_NOT_RESIDENT;
  }
#endif
  invoke_void_ctx(0, g_n.request_model, model);
#if GTAV_MENU_ENABLE_FRAME_HOOK
  gtav_ms_requests_issued = gtav_ms_requests_issued + 1;
#endif
  if (invoke_return_ctx<int>(0, g_n.has_model_loaded, model)) {
    job->attempts = 0;
    return MODEL_STREAM_LOADED;
  }
  // Counts only frame-advanced attempts, and is cleared solely by a terminal status here or by
  // model_stream_adopt() taking a new model -- see GTAV_MODEL_STREAM_MAX_ATTEMPTS.
  if (time(NULL) >= job->deadline || ++job->attempts >= GTAV_MODEL_STREAM_MAX_ATTEMPTS) {
    job->attempts = 0;
    job->pending = 0;
    return MODEL_STREAM_TIMEOUT;
  }
  return model_stream_requeue(action, model, job);
}

// Game-thread PREWARM job, drained by the frame hook (run_gated_action). Mirrors
// gtav_features_run_spawn_hash_job MINUS the CREATE_VEHICLE tail: validate + REQUEST_MODEL on
// the game-thread lane (ctx 0), self-requeue while the model streams (wall-clock bounded by
// GTAV_MODEL_STREAM_WAIT_SECONDS), and stop once it is resident. Reads g_prewarm_target_model
// (not its param) so it converges to the worker's latest request and stale queued jobs are
// harmless; releases the previously-warmed model when the target moves, so browsing the spawn
// list does not pin every model. Does NOT touch g_state / the toast -- it is a silent
// background accelerator. Always compiled; the requeue is frame-hook-gated.
static int model_stream_frame_advanced(ModelStreamJob* job);

static void run_prewarm_model_job(uint32_t param) {
  (void)param;
  static uint32_t warmed_model = 0;  // game-thread-owned: the model currently kept warm
  // Unused under GTAV_MENU_STREAM_RESIDENT_ONLY, where the warmer stands down before any
  // wall-clock budget matters.
  [[maybe_unused]] static time_t deadline = 0;
  // Own streaming state, so the warmer and a real spawn cannot steal each other's frame claim.
  static ModelStreamJob warm_job;
  const uint32_t target = g_prewarm_target_model;

  if (target != warmed_model) {
    // Target moved: release the old model so the streamer can drop it, then adopt the new one.
    if (warmed_model && g_n.set_model_as_no_longer_needed) {
      invoke_void_ctx(0, g_n.set_model_as_no_longer_needed, warmed_model);
    }
    warmed_model = target;
    deadline = time(NULL) + GTAV_MODEL_STREAM_WAIT_SECONDS;
  }
  if (!warmed_model) {
    gtav_prewarm_stage = 0;  // nothing to warm
    return;
  }
  if (!g_n.request_model || !g_n.has_model_loaded) {
    warmed_model = 0;
    gtav_prewarm_stage = 0;
    return;
  }
  // Same per-frame gate as model_stream_step: the warmer self-requeues on the same
  // many-fires-per-frame hook, so without it it would re-issue REQUEST_MODEL ~137x a frame.
  if (!model_stream_frame_advanced(&warm_job)) {
#if GTAV_MENU_ENABLE_FRAME_HOOK
    if (gtav_frame_hook_enqueue(GTAV_NATIVE_SHELL_ACTION_PREWARM_MODEL, warmed_model)) {
      gtav_prewarm_stage = 1;
      return;
    }
#endif
    gtav_prewarm_stage = 3;
    return;
  }
  if ((g_n.is_model_valid && !invoke_return_ctx<int>(0, g_n.is_model_valid, warmed_model)) ||
      (g_n.is_model_in_cdimage &&
       !invoke_return_ctx<int>(0, g_n.is_model_in_cdimage, warmed_model))) {
    warmed_model = 0;  // a hash the game would reject -- drop it, never pin
    gtav_prewarm_stage = 0;
    return;
  }
#if GTAV_MENU_STREAM_RESIDENT_ONLY
  // Same hazard as model_stream_step: a request for a non-resident model jams the streamer's I/O
  // ring for the rest of the session. The warmer's whole purpose is to pull in a COLD model, so
  // under this guard it cannot do anything useful and must simply stand down.
  if (!invoke_return_ctx<int>(0, g_n.has_model_loaded, warmed_model)) {
    warmed_model = 0;
    gtav_prewarm_stage = 3;
    return;
  }
  gtav_prewarm_stage = 2;
  return;
#else
  invoke_void_ctx(0, g_n.request_model, warmed_model);
  if (invoke_return_ctx<int>(0, g_n.has_model_loaded, warmed_model)) {
    gtav_prewarm_stage = 2;  // resident: a spawn lands on its first fire. Stop requeuing.
    return;
  }
  // Still streaming: keep warming until it loads or the wall-clock budget runs out. The read
  // of `deadline` stays OUTSIDE the frame-hook guard so it is never a set-but-unused static in
  // a no-frame-hook build (mirrors gtav_features_run_spawn_hash_job).
  if (time(NULL) < deadline && g_prewarm_target_model == warmed_model) {
#if GTAV_MENU_ENABLE_FRAME_HOOK
    if (gtav_frame_hook_enqueue(GTAV_NATIVE_SHELL_ACTION_PREWARM_MODEL, warmed_model)) {
      gtav_prewarm_stage = 1;  // requeued -- warm again on the next fire
      return;
    }
#endif
  }
  gtav_prewarm_stage = 3;  // deadline hit / queue full / target changed: stop warming
#endif
}

static void finish_spawn_request(uint32_t action, uint32_t model);

// Queue payload is an identity, never a model hash or mutable garage slot.
static void run_vehicle_spawn_request(uint32_t token) {
  auto* r = spawn_request_find(token);
  if (!r) return;
  if (spawn_request_cancelled(r)) {
    spawn_request_retire(r);
    return;
  }
  auto fail = [&](const char* message) {
    spawn_request_retire(r);
    direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, message);
  };
  if (!r->deadline) r->deadline = time(NULL) + GTAV_MODEL_STREAM_WAIT_SECONDS;
  if (time(NULL) >= r->deadline || r->attempts >= GTAV_MODEL_STREAM_MAX_ATTEMPTS) {
    fail("model not loaded");
    return;
  }
  if (!g_n.request_model || !g_n.has_model_loaded || !g_n.set_model_as_no_longer_needed) {
    fail("missing model streaming natives");
    return;
  }
  const uint32_t frame =
      g_n.get_frame_count ? invoke_return<uint32_t>(g_n.get_frame_count) : r->last_frame + 1;
  if (frame != r->last_frame) {
    r->last_frame = frame;
    ++r->attempts;
    if ((g_n.is_model_valid && !invoke_return_ctx<int>(0, g_n.is_model_valid, r->model)) ||
        (g_n.is_model_in_cdimage &&
         !invoke_return_ctx<int>(0, g_n.is_model_in_cdimage, r->model))) {
      fail("model not valid");
      return;
    }
#if GTAV_MENU_STREAM_RESIDENT_ONLY
    if (!invoke_return_ctx<int>(0, g_n.has_model_loaded, r->model)) {
      fail("model not streamed in");
      return;
    }
#endif
    invoke_void_ctx(0, g_n.request_model, r->model);
    r->requested = 1;
    if (invoke_return_ctx<int>(0, g_n.has_model_loaded, r->model)) {
      if (spawn_request_cancelled(r)) {
        spawn_request_retire(r);
        return;
      }
      g_active_vehicle_request = r;
      finish_spawn_request(r->action, r->model);
      g_active_vehicle_request = nullptr;
      spawn_request_retire(r);
      return;
    }
  }
#if GTAV_MENU_ENABLE_FRAME_HOOK
  if (r->attempts >= GTAV_MODEL_STREAM_MAX_ATTEMPTS) {
    fail("model not loaded");
    return;
  }
  if (gtav_frame_hook_enqueue(GTAV_NATIVE_SHELL_ACTION_SPAWN_SAVED_VEHICLE, token)) {
    if (r->attempts == 1 && !r->reported) {
      r->reported = 1;
      direct_spawn_result(GTAV_FEATURE_RESULT_OK, "model pending");
    }
    return;
  }
#endif
  fail("main-thread job queue full");
}
extern "C" void gtav_features_run_spawn_hash_job(uint32_t action, uint32_t model, void* ctx) {
  (void)action;
  (void)ctx;
  const uint32_t token = spawn_request_create(model, nullptr);
  if (token)
    run_vehicle_spawn_request(token);
  else
    direct_spawn_result(GTAV_FEATURE_RESULT_FAILED, "spawn request capacity unavailable");
}

// Skin changer: rebuild the player ped to `model`. Mirrors gtav_features_run_spawn_hash_job
// (game-thread, non-blocking model-streaming with self-requeue) but finishes with
// SET_PLAYER_MODEL + SET_PED_DEFAULT_COMPONENT_VARIATION instead of CREATE_VEHICLE.
// SET_PLAYER_MODEL is allocation-class (deletes/recreates the player ped) so it must
// run on the game thread, exactly like spawning.
static void apply_requested_skin(uint32_t model) {
  const uint32_t feat = GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL;
  if (!g_n.set_player_model || !g_n.player_id) {
    unavailable(feat, "missing skin natives");
    return;
  }
  // Model resident. SET_PLAYER_MODEL takes the PLAYER index (0 is the valid local
  // player; -1 is invalid), so guard with valid_player_id() which preserves index 0.
  gtav_skin_stage = 2;
  int player = valid_player_id();
  if (player < 0) {
    gtav_skin_stage = 0;
    if (g_n.set_model_as_no_longer_needed) release_vehicle_model(0, model);
    failed(feat, "no valid player");
    return;
  }
  gtav_skin_stage = 3;
  // Existing spawn operations resolve player-relative state; invalidate them before replacement.
  // The active skin request retires normally after this call, never during its own stack frame.
  spawn_requests_cancel_existing();
  invoke_void_ctx(0, g_n.set_player_model, player, model);
  // SET_PLAYER_MODEL recreates the ped, so the handle changes -- re-fetch it and apply
  // the default component variation, or the new model can appear with no clothes.
  int ped = valid_player_ped();
  if (ped && g_n.set_ped_default_component_variation) {
    gtav_skin_stage = 4;
    invoke_void_ctx(0, g_n.set_ped_default_component_variation, ped);
  }
  gtav_skin_stage = 5;
  if (g_n.set_model_as_no_longer_needed) release_vehicle_model(0, model);
  gtav_skin_stage = 0;
  ok(feat, "player model set");
}
extern "C" void gtav_features_run_skin_hash_job(uint32_t action, uint32_t model, void* ctx) {
  (void)ctx;
  const uint32_t token = spawn_request_create(model, nullptr, action);
  if (token)
    run_vehicle_spawn_request(token);
  else
    failed(action, "spawn request capacity unavailable");
}
