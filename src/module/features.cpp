#include "features_internal.hpp"

#if GTAV_MENU_ENABLE_FRAME_HOOK
// Per-frame re-assertion of the held toggles (god mode, vehicle toggles, multipliers, ...),
// run on the game/script thread from gtav_features_game_thread_tick() (weapon_fx.inc, composed
// inside namespace gtavmenu::features below). Declared here in the GLOBAL namespace -- matching
// its definition further down -- so the in-namespace call site binds to that one entity. A
// declaration inside the namespace would instead name a distinct, never-defined function (the
// global definition would then read as unused).
static void reassert_toggles_game_thread(void);
#endif

namespace gtavmenu {
namespace features {

// The state and helpers only the fragments below use.
#include "features_state.hpp"

// The state and helpers features_internal.hpp declares for both translation units.
FeatureNatives g_n;
GtavFeatureState g_state;

void set_message(const char* message) {
  snprintf(g_state.last_message, sizeof(g_state.last_message), "%s", message ? message : "");
}

// Last refusal of a pack-lane step (REGISTER_PACK..ADD_PACK_LABELS), so the one-press pack load can
// say why it stopped. Written only by the thread that runs the steps (the game thread); the worker
// reads it through a sequence counter (odd while a write is in progress) and clears it by moving
// the floor to the current sequence.
static char g_pack_step_refusal_text[GTAV_FEATURE_MESSAGE_LEN];
static uint32_t g_pack_step_refusal_seq;
static uint32_t g_pack_step_refusal_floor;

void note_pack_step_refusal(uint32_t action, const char* message) {
  if (action < GTAV_NATIVE_SHELL_ACTION_REGISTER_PACK ||
      action > GTAV_NATIVE_SHELL_ACTION_ADD_PACK_LABELS)
    return;
  __atomic_add_fetch(&g_pack_step_refusal_seq, 1u, __ATOMIC_SEQ_CST);
  snprintf(g_pack_step_refusal_text, sizeof(g_pack_step_refusal_text), "%s",
           message ? message : "");
  __atomic_add_fetch(&g_pack_step_refusal_seq, 1u, __ATOMIC_RELEASE);
}

void pack_step_refusal(char* out, size_t size) {
  out[0] = '\0';
  for (int attempt = 0; attempt < 8; ++attempt) {
    const uint32_t before = __atomic_load_n(&g_pack_step_refusal_seq, __ATOMIC_ACQUIRE);
    if (before & 1u) continue;
    if (before == __atomic_load_n(&g_pack_step_refusal_floor, __ATOMIC_ACQUIRE)) return;
    char copy[sizeof(g_pack_step_refusal_text)];
    memcpy(copy, g_pack_step_refusal_text, sizeof(copy));
    copy[sizeof(copy) - 1u] = '\0';
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&g_pack_step_refusal_seq, __ATOMIC_RELAXED) == before) {
      snprintf(out, size, "%s", copy);
      return;
    }
  }
}

void pack_step_refusal_clear() {
  __atomic_store_n(&g_pack_step_refusal_floor,
                   __atomic_load_n(&g_pack_step_refusal_seq, __ATOMIC_ACQUIRE) & ~1u,
                   __ATOMIC_RELEASE);
}

uint32_t unavailable(uint32_t action, const char* message) {
  note_pack_step_refusal(action, message);
  g_state.last_action = action;
  g_state.last_result = GTAV_FEATURE_RESULT_UNAVAILABLE;
  set_message(message);
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "feature unavailable action=%s reason=%s",
                     gtav_feature_action_name(action), message);
  return g_state.last_result;
}

uint32_t ok(uint32_t action, const char* message) {
  g_state.last_action = action;
  g_state.last_result = GTAV_FEATURE_RESULT_OK;
  set_message(message);
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "feature ok action=%s message=%s",
                     gtav_feature_action_name(action), message);
  return g_state.last_result;
}

uint32_t failed(uint32_t action, const char* message) {
  note_pack_step_refusal(action, message);
  g_state.last_action = action;
  g_state.last_result = GTAV_FEATURE_RESULT_FAILED;
  set_message(message);
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "feature failed action=%s reason=%s",
                     gtav_feature_action_name(action), message);
  return g_state.last_result;
}

// GET_ENTITY_COORDS returns a rage scrVector: three floats each padded to 8
// bytes (x at returns[0], y at returns[1], z at returns[2]).
Vec3 invoke_vector(uint64_t address, int entity, int alive) {
  Vec3 zero = {0.0f, 0.0f, 0.0f};
  if (!address) return zero;  // unresolved native slot: zeroed vec, never a null jump
  gtavmenu::NativeCallContext ctx;
  ctx.reset();
  ctx.push(entity);
  ctx.push(alive);
  gtavmenu::note_native_call(address);
  ((void (*)(gtavmenu::NativeArg*))(uintptr_t)address)(&ctx.native_arg);
  Vec3 v;
  v.x = *reinterpret_cast<const float*>(&ctx.returns[0]);
  v.y = *reinterpret_cast<const float*>(&ctx.returns[1]);
  v.z = *reinterpret_cast<const float*>(&ctx.returns[2]);
  return v;
}

int native_player_ped_id() {
  return invoke_return<int>(g_n.player_ped_id);
}

// Feature implementations, split into per-group fragments for readability. These
// are textually composed (not separate translation units), so their statics stay
// local to this file and share the state and helpers above. The custom-pack lane is
// its own translation unit (custom_packs.cpp); features_internal.hpp declares what
// the two call in each other. The order matters (definitions before the
// dispatch/worker-tick below), so keep clang-format from sorting these includes.
// clang-format off
#include "features/self_actions.inc"
#include "features/population.inc"
#include "features/spawned_entities.inc"
#include "features/spawn_skin.inc"
#include "features/vehicle_preview.inc"
#include "features/vehicle_weapons.inc"
#include "features/toggles.inc"
#include "features/world.inc"
#include "features/weapon_tint.inc"
#include "features/weapon_attachments.inc"
#include "features/vehicle_controls.inc"
#include "features/wardrobe.inc"
#include "features/lsc.inc"
#include "features/saved_vehicles.inc"
#include "features/effects.inc"
#include "features/spawn_entity.inc"
#include "features/companions.inc"
#include "features/ped_control.inc"
#include "features/scenarios.inc"
#include "features/emotes.inc"
static void scene_cancel_game_thread();
#include "features/weapon_fx.inc"
#include "features/noclip.inc"
#include "features/fly.inc"
#include "features/object_move.inc"
#include "features/gun_toolkit.inc"
#include "features/free_cam.inc"
#include "features/spectacle.inc"
#include "features/autopilot.inc"
#include "features/minigame.inc"
#include "features/player_money.inc"
#include "features/keybinds.inc"
#include "features/session.inc"
#include "features/spooner.inc"
#include "features/weapon_components.inc"
#include "features/spooner_tweaks.inc"
#include "features/instructional_buttons.inc"
// clang-format on

#include "features/readouts.inc"

#include "features/profile.inc"

// GTA V vehicle class (0..21) for catalog entry `index`, via
// GET_VEHICLE_CLASS_FROM_NAME(GET_HASH_KEY(model)). The menu calls this while filtering
// the spawner list, so repeat reads must be cheap (a plain cache read).
//
// Build thread: with the frame hook live the cache is computed on the GAME/script thread
// (warm_vehicle_class_cache_game_thread, reached from reassert_toggles_game_thread's
// first valid-context frame) because GET_VEHICLE_CLASS_FROM_NAME dereferences internal
// script context and faults from the scePad worker on 01.010.002. Only in the worker-only
// lane (no frame hook, so there is no game-thread warmer) does the worker build it
// directly, where the pure hash lookup is proven safe. Returns -1 until warmed -- callers
// treat -1 as "unknown" (shown under no class).
// Sized to cover the vehicle catalog (mirrors native_bridge.cpp's spawn-row cap).
#ifndef GTAV_MENU_VEHICLE_ROWS_MAX
#define GTAV_MENU_VEHICLE_ROWS_MAX 1024u
#endif
static int8_t g_vehicle_class_cache[GTAV_MENU_VEHICLE_ROWS_MAX];
static int g_vehicle_class_cached;

[[maybe_unused]] static void build_vehicle_class_cache() {
  uint32_t n = gtav_vehicle_catalog_count;
  const uint32_t cap = (uint32_t)(sizeof(g_vehicle_class_cache) / sizeof(g_vehicle_class_cache[0]));
  if (n > cap) n = cap;
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t h = gtav_vehicle_catalog[i].model_hash;
    int c = invoke_return<int>(g_n.get_vehicle_class_from_name, h);
    g_vehicle_class_cache[i] = (int8_t)((c >= 0 && c <= 31) ? c : -1);
  }
  __atomic_store_n(&g_vehicle_class_cached, 1, __ATOMIC_RELEASE);
}

// Incremental warm-up for a target whose catalog is not its own build's (the PS4 Legacy worker
// shares the Enhanced catalog): at most CHUNK entries per frame, and only models the executable's
// CD image actually has (others stay -1, "unknown"). 0 = the whole catalog in one frame, unguarded.
#ifndef GTAV_MENU_VEHICLE_CLASS_WARM_CHUNK
#define GTAV_MENU_VEHICLE_CLASS_WARM_CHUNK 0
#endif
#if GTAV_MENU_VEHICLE_CLASS_WARM_CHUNK
static uint32_t g_vehicle_class_warm_next;

static void build_vehicle_class_cache_chunk() {
  uint32_t n = gtav_vehicle_catalog_count;
  const uint32_t cap = (uint32_t)(sizeof(g_vehicle_class_cache) / sizeof(g_vehicle_class_cache[0]));
  if (n > cap) n = cap;
  uint32_t i = g_vehicle_class_warm_next;
  const uint32_t stop = (n - i > GTAV_MENU_VEHICLE_CLASS_WARM_CHUNK)
                            ? i + (uint32_t)GTAV_MENU_VEHICLE_CLASS_WARM_CHUNK
                            : n;
  for (; i < stop; ++i) {
    const uint32_t h = gtav_vehicle_catalog[i].model_hash;
    int c = -1;
    if (!g_n.is_model_in_cdimage || invoke_return<int>(g_n.is_model_in_cdimage, h)) {
      c = invoke_return<int>(g_n.get_vehicle_class_from_name, h);
    }
    g_vehicle_class_cache[i] = (int8_t)((c >= 0 && c <= 31) ? c : -1);
  }
  g_vehicle_class_warm_next = i;
  if (i >= n) __atomic_store_n(&g_vehicle_class_cached, 1, __ATOMIC_RELEASE);
}
#endif

// Game-thread warmer: reached from the frame-hook tick's first valid-context frame.
// No-op after the first build (a single volatile read per tick). The worker never calls it
// (a worker GET_VEHICLE_CLASS_FROM_NAME dereferences a null script context on 01.010.002).
#if GTAV_MENU_ENABLE_FRAME_HOOK
[[maybe_unused]] static void warm_vehicle_class_cache_game_thread() {
  if (__atomic_load_n(&g_vehicle_class_cached, __ATOMIC_ACQUIRE)) return;
  if (!g_n.get_hash_key || !g_n.get_vehicle_class_from_name) return;
#if GTAV_MENU_VEHICLE_CLASS_WARM_CHUNK
  build_vehicle_class_cache_chunk();
#else
  build_vehicle_class_cache();
#endif
}
#endif

extern "C" int gtav_features_vehicle_class(uint32_t index) {
  if (index >= gtav_vehicle_catalog_count) return -1;
#if GTAV_MENU_ENABLE_FRAME_HOOK
  // Frame-hook build: ONLY the game-thread warmer may build the cache. A worker-direct
  // GET_VEHICLE_CLASS_FROM_NAME on 01.010.002 dereferences a null script context, so the
  // worker never runs the native here; until the warmer lands the filter reads -1 ("All").
  if (!__atomic_load_n(&g_vehicle_class_cached, __ATOMIC_ACQUIRE)) return -1;
#else
  // Worker-only lane: no frame hook -> no game-thread warmer -> the worker builds the
  // cache itself (the getter is a pure hash lookup, proven safe on this lane).
  if (!g_vehicle_class_cached) {
    if (!g_n.get_hash_key || !g_n.get_vehicle_class_from_name) return -1;
    build_vehicle_class_cache();
  }
#endif
  if (index >= (uint32_t)(sizeof(g_vehicle_class_cache) / sizeof(g_vehicle_class_cache[0])))
    return -1;
  return g_vehicle_class_cache[index];
}

extern "C" int gtav_features_vehicle_classes_ready(void) {
  return __atomic_load_n(&g_vehicle_class_cached, __ATOMIC_ACQUIRE);
}

#include "features/teleport.inc"
static void load_feature_natives() {
  memset(&g_n, 0, sizeof(g_n));
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
#define GTAV_FEATURE_NATIVE(field, suffix) g_n.field = GTAV_NATIVE_ADDR_##suffix;
#include "gtavmenu/feature_natives.def"
#undef GTAV_FEATURE_NATIVE
  // Build-gated natives (see feature_natives.def): bound only when the build flag and the
  // resolved address are present; left 0 by the memset above otherwise.
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW
#ifdef GTAV_NATIVE_ADDR_REQUEST_STREAMED_TEXTURE_DICT
  g_n.request_streamed_texture_dict = GTAV_NATIVE_ADDR_REQUEST_STREAMED_TEXTURE_DICT;
  g_n.has_streamed_texture_dict_loaded = GTAV_NATIVE_ADDR_HAS_STREAMED_TEXTURE_DICT_LOADED;
  g_n.set_streamed_texture_dict_as_no_longer_needed =
      GTAV_NATIVE_ADDR_SET_STREAMED_TEXTURE_DICT_AS_NO_LONGER_NEEDED;
#ifdef GTAV_NATIVE_ADDR_GET_TEXTURE_RESOLUTION
  g_n.get_texture_resolution = GTAV_NATIVE_ADDR_GET_TEXTURE_RESOLUTION;
#endif
#endif
#endif
#if defined(GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM) && GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM
#ifdef GTAV_NATIVE_ADDR_REQUEST_SCALEFORM_MOVIE
  g_n.request_scaleform_movie = GTAV_NATIVE_ADDR_REQUEST_SCALEFORM_MOVIE;
  g_n.has_scaleform_movie_loaded = GTAV_NATIVE_ADDR_HAS_SCALEFORM_MOVIE_LOADED;
  g_n.begin_scaleform_movie_method = GTAV_NATIVE_ADDR_BEGIN_SCALEFORM_MOVIE_METHOD;
  g_n.end_scaleform_movie_method = GTAV_NATIVE_ADDR_END_SCALEFORM_MOVIE_METHOD;
  g_n.scaleform_movie_method_add_param_int = GTAV_NATIVE_ADDR_SCALEFORM_MOVIE_METHOD_ADD_PARAM_INT;
  g_n.scaleform_movie_method_add_param_player_name_string =
      GTAV_NATIVE_ADDR_SCALEFORM_MOVIE_METHOD_ADD_PARAM_PLAYER_NAME_STRING;
  g_n.begin_text_command_scaleform_string = GTAV_NATIVE_ADDR_BEGIN_TEXT_COMMAND_SCALEFORM_STRING;
  g_n.end_text_command_scaleform_string = GTAV_NATIVE_ADDR_END_TEXT_COMMAND_SCALEFORM_STRING;
  g_n.add_text_component_substring_player_name =
      GTAV_NATIVE_ADDR_ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME;
  g_n.draw_scaleform_movie_fullscreen = GTAV_NATIVE_ADDR_DRAW_SCALEFORM_MOVIE_FULLSCREEN;
  g_n.set_scaleform_movie_as_no_longer_needed =
      GTAV_NATIVE_ADDR_SET_SCALEFORM_MOVIE_AS_NO_LONGER_NEEDED;
  g_n.get_control_instructional_buttons_string =
      GTAV_NATIVE_ADDR_GET_CONTROL_INSTRUCTIONAL_BUTTONS_STRING;
#endif
#endif
#endif
}

static void finish_spawn_request(uint32_t action, uint32_t model) {
  switch (action) {
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_PED:
      spawn_ped_model_hash(model, 0);
      break;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT:
      spawn_object_model_hash(model, 0);
      break;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD:
      spawn_bodyguard_model_hash(model, 0);
      break;
    case GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL:
      apply_requested_skin(model);
      break;
    default:
      spawn_vehicle_model_hash(model, 0);
      break;
  }
}

}  // namespace features
}  // namespace gtavmenu

using namespace gtavmenu::features;

#if defined(__x86_64__) || defined(__amd64__)
// Borrowed game-thread context (rage sysThreadType*), declared in features_internal.hpp. Exposed
// via gtav_features_borrowed_ctx_slot() for the agent to fill.
extern "C" {
volatile uintptr_t gtav_borrowed_game_thread_ctx __attribute__((used, visibility("default"))) = 0;
}
extern "C" uintptr_t gtav_features_borrowed_ctx_slot() {
  return reinterpret_cast<uintptr_t>(&gtav_borrowed_game_thread_ctx);
}
#endif

#if GTAV_MENU_ENABLE_FRAME_HOOK
extern "C" void gtav_features_run_job(uint32_t action, uint32_t param, void* ctx);
#endif

// Telemetry drives log verbosity: ON => DEBUG (verbose tracing reaches the worker log ring /
// loader file), OFF => INFO (light but useful). Called at init and on every telemetry flip.
// Session-only: telemetry resets to off each inject, so verbosity starts light.
static void apply_telemetry_log_level(void) {
  gtav_log_set_level(g_state.telemetry_enabled ? GTAV_LOG_DEBUG : GTAV_LOG_INFO);
}

extern "C" void gtav_features_init(const GtavNativeAddressTable* table) {
  // This initializer runs on the worker before any game-thread feature jobs.
  if (!spawn_requests_busy()) {
    __atomic_store_n(&g_vehicle_requests_cancelled, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_spawn_publishers, 0u, __ATOMIC_RELEASE);
  }
  gtav_custom_game_root_init();
  (void)table;  // Feature addresses come from the pinned generated table.
  memset(&g_state, 0, sizeof(g_state));
  apply_telemetry_log_level();  // telemetry just reset to off => INFO baseline
  g_last_spawned_vehicle = 0;
  g_last_spawned_object = 0;
  // Interactive object move mode is transient (not in feature_toggles.def), so reset it here.
  g_object_move_mode_enabled = 0;
  g_object_move_entity = 0;
  g_object_move_vis_request = 0;
  g_object_move_aim_mode = 0;
  g_object_move_surface_snap = 0;
  g_object_move_sel_index = -1;
  g_object_move_aim_dist = 3.0f;
  memset(g_spawned_vehicle_roster, 0, sizeof(g_spawned_vehicle_roster));
  memset(g_spawned_ped_roster, 0, sizeof(g_spawned_ped_roster));
  memset(g_spawned_object_roster, 0, sizeof(g_spawned_object_roster));
  memset(g_spawned_object_model, 0, sizeof(g_spawned_object_model));
  memset(g_bodyguard_roster, 0, sizeof(g_bodyguard_roster));
  g_spawned_vehicle_count = 0;
  g_spawned_ped_count = 0;
  g_spawned_object_count = 0;
  memset(g_spawned_reserved, 0, sizeof(g_spawned_reserved));
  __atomic_store_n(&g_spawned_closing, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&g_spawned_cleanup_busy, 0, __ATOMIC_RELEASE);
  if (!scene_cleanup_pending()) __atomic_store_n(&g_scene_publication_gate, 0u, __ATOMIC_RELEASE);
  g_bodyguard_count = 0;
  // Reset every display/persistence toggle to its default from the shared list, so a new
  // toggle can never be left out of init (the speed/coords/fps HUD elements default on).
#define GTAV_TOGGLE(name, state, reactivate, default_on) state = default_on;
#include "gtavmenu/feature_toggles.def"
  g_saved_location_valid = 0;
  g_weather_index = 0;
  g_time_index = 0;
  g_wanted_index = 0;
  g_nitro_power_index = 1u;
  g_timescale_index = 0;
  g_gravity_index = 0;
  g_clock_hour = 12u;
  g_move_rate_index = 1u;
  g_bodyguard_health_index = 1u;
  g_bodyguard_armor_index = 1u;
  g_bodyguard_formation_index = 0u;
  g_bodyguard_aggression_index = 0u;
  g_bodyguard_weapon_index = 0u;
  g_bodyguard_accuracy_index = 2u;
  g_bodyguard_blips_enabled = 0;
  g_bodyguard_combat_dirty = 0;
  g_cruise_speed_index = 2u;
  g_paint_primary_index = 0;
  g_paint_secondary_index = 0;
  g_window_tint_index = 0;
  g_neon_index = 0;
  g_tyre_smoke_index = 0;
  g_wheel_type_index = 0;
  g_livery_stage = -1;
  g_livery_vehicle = 0;
  g_plate_style_index = 0;
  g_plate_text_index = 0;
  g_pearl_color_index = 0;
  g_wheel_color_index = 0;
  g_custom_primary_index = 0;
  g_custom_secondary_index = 0;
  // The toggle flags themselves were reset by the feature_toggles.def loop above; these are
  // the non-toggle bits of animation/selection state that ride alongside them.
  g_rainbow_neon_phase = 0;
  g_weapon_damage_index = 0;
  g_rainbow_paint_phase = 0;
  g_noclip_entity = 0;
  // Fly modes are volatile mode state (not toggle bits), so the feature_toggles.def reset loop
  // doesn't clear them -- do it here so "Disable All Features" / profile load lands fly off.
  g_fly_mode = 0;
  g_vehicle_fly_mode = 0;
  g_active_gun = 0;
  g_wind_index = 0;
  g_cam_shake_index = 0;
  // Free camera is a transient mode (not a saved toggle); land it off on disable-all / profile
  // load.
  g_free_cam_active = 0;
  g_free_cam_vis_request = 0;
  // The g_minigame_on[] display flags were cleared by the feature_toggles.def loop above;
  // also reset the authoritative active id (it is not a toggle row).
  g_active_minigame = GTAV_MINIGAME_NONE;
  for (uint32_t i = 0; i < GTAV_NUM_MOD_SLOTS; ++i) g_mod_stage[i] = -1;
  g_mod_stage_ready = 1;
  g_tp_active = 0;
  g_state.abi_version = GTAV_FEATURES_ABI_VERSION;
  load_feature_natives();
  g_state.native_ready = has_core_player_natives() ? 1u : 0u;
  set_message(g_state.native_ready ? "native table ready" : "native table unavailable");
#if !GTAV_FEATURES_SKIP_PROFILE_LOAD
  // Restore the saved profile (toggles + cycler selections) so a setup survives a
  // restart. Non-fatal: a missing/unreadable file just leaves defaults in place.
  gtav_features_profile_load_default();
#endif
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "features initialized native_ready=%u",
                     g_state.native_ready);
}

// Arm the main-thread execution consumer so gated entity-creating actions can run in a valid
// game-thread context. Split out of gtav_features_init so probe/calibration lanes (native
// features off) still wire the hook: a failure here is non-fatal — the actions simply stay
// gated (unavailable) instead of crashing — and the frame-hook context probe still fires.
extern "C" void gtav_features_init_frame_hook(void) {
#if GTAV_MENU_ENABLE_FRAME_HOOK && !GTAV_FEATURES_SKIP_FRAME_HOOK_SETUP
#if GTAV_FRAME_HOOK_EXTERNAL_INSTALL
  // External mode: we set up the thunk + gateway but do NOT patch .text in-process
  // (PS5 faults on that). Emit the thunk address so an external kernel-write agent
  // (ps5debug) can jump the target here. The hook only fires once that write lands.
  const int hook_rc = gtav_frame_hook_install_external(gtav_features_run_job, nullptr, 0);
  uint32_t broker_expected_len = 0;
  const uint8_t* broker_expected = gtav_frame_hook_expected_bytes(&broker_expected_len);
  if (hook_rc == 0 && gtav_frame_hook_code_locked()) {
    // The loader already hooked the script thread; there is no jump to describe.
  } else if (hook_rc == 0) {
    gtav_patch_broker_publish_frame_hook(
        (uint64_t)GTAV_MENU_FRAME_HOOK_TARGET, gtav_frame_hook_patch_len(),
        gtav_frame_hook_stolen_len(), broker_expected, broker_expected_len,
        (uint64_t)gtav_frame_hook_thunk_address(), (uint64_t)gtav_frame_hook_gateway_address(),
        (uint64_t)gtav_frame_hook_gateway_continuation(), GTAV_MENU_DEFAULT_TARGET_ID);
  } else {
    gtav_patch_broker_set_state(GTAV_PATCH_BROKER_STATE_ERROR,
                                GTAV_PATCH_BROKER_ERROR_INVALID_REQUEST,
                                "frame hook external setup failed");
  }
  gtav_status_eventf(
      GTAV_MENU_EVENT_NATIVE_BRIDGE,
      "frame hook external rc=%d active=%d thunk=0x%llx target=0x%llx broker=%u", hook_rc,
      gtav_frame_hook_is_active(), (unsigned long long)gtav_frame_hook_thunk_address(),
      (unsigned long long)GTAV_MENU_FRAME_HOOK_TARGET, gtav_patch_broker_state.state);
#else
  const int hook_rc = gtav_frame_hook_install((uintptr_t)GTAV_MENU_FRAME_HOOK_TARGET,
                                              gtav_features_run_job, nullptr, 0);
  gtav_status_eventf(
      GTAV_MENU_EVENT_NATIVE_BRIDGE, "frame hook install target=0x%llx rc=%d active=%d",
      (unsigned long long)GTAV_MENU_FRAME_HOOK_TARGET, hook_rc, gtav_frame_hook_is_active());
#endif
  // Register the per-frame effect tick (explosive/fire ammo), independent of install mode.
  // It runs on the game/script thread each fire once the hook is live; the effects stay
  // inert until their toggle is enabled.
  gtav_frame_hook_set_tick_fn(gtav_features_game_thread_tick);
#endif
}

// Shutdown runs in three steps so a platform whose menu lives on the game thread (the PS4 one-shot
// hook) can keep ticking that thread while owned entities are released: begin turns every feature
// off, busy reports pending game-thread cleanup, finish reports completion. gtav_features_shutdown
// is the composition a worker-thread platform (PS5) uses, waiting for the frame hook to do the
// cleanup.
extern "C" void gtav_features_shutdown_begin(void) {
  scene_close_admission();
  spawned_entities_shutdown_begin();
  g_menu_open = 0;
  spawn_requests_cancel_all();
  disable_all_features();
#if GTAV_MENU_ENABLE_FRAME_HOOK
  crowd_request_stop(1);
#endif
}

extern "C" int gtav_features_shutdown_busy(void) {
  if (spawned_entities_shutdown_busy() || scene_cleanup_pending()) return 1;
  if (spawn_requests_busy()) return 1;
#if GTAV_MENU_ENABLE_FRAME_HOOK
  return __atomic_load_n(&g_crowd_busy, __ATOMIC_ACQUIRE) != 0;
#else
  return 0;
#endif
}

extern "C" void gtav_features_shutdown_finish(void) {
  if (gtav_features_shutdown_busy()) return;
  // The hook is still live. Admission rejects normal work; hook restoration later
  // quiesces its consumer. Never reset a queue concurrently with that consumer.
  gtav_status_event(GTAV_MENU_EVENT_SHUTDOWN, "features shutdown complete");
}

extern "C" void gtav_features_shutdown(void) {
  gtav_features_shutdown_begin();
#if GTAV_MENU_ENABLE_FRAME_HOOK
  // Let the existing game-thread tick release streaming requests and owned crowd entities.
  for (int i = 0; i < 50 && gtav_features_shutdown_busy(); ++i) usleep(10000);
#endif
  gtav_features_shutdown_finish();
}

#include "features/actions.inc"

#include "features/tick.inc"

extern "C" void gtav_features_snapshot(GtavFeatureState* out) {
  if (!out) return;
  memcpy(out, &g_state, sizeof(*out));
}

extern "C" uint64_t gtav_features_toggle_mask(void) {
  uint64_t mask = 0;
#define GTAV_TOGGLE(name, state, reactivate, default_on) \
  if (state) mask |= GTAV_FEATURE_TOGGLE_##name;
#include "gtavmenu/feature_toggles.def"
  return mask;
}

extern "C" const char* gtav_feature_action_name(uint32_t action) {
  // Per-slot mod pickers (contiguous range) map to distinct snake_case names.
  if (action >= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST &&
      action <= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_LAST) {
    return kVehicleModSlotActionNames[action - GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST];
  }
  switch (action) {
#define GTAV_ACTION_NAME(suffix, id, name) \
  case GTAV_NATIVE_SHELL_ACTION_##suffix:  \
    return name;
#include "gtavmenu/feature_actions.def"
    default:
      return "none";
  }
}

extern "C" const char* gtav_feature_result_name(uint32_t result) {
  switch (result) {
    case GTAV_FEATURE_RESULT_OK:
      return "ok";
    case GTAV_FEATURE_RESULT_UNAVAILABLE:
      return "unavailable";
    case GTAV_FEATURE_RESULT_FAILED:
      return "failed";
    case GTAV_FEATURE_RESULT_NONE:
    default:
      return "none";
  }
}

extern "C" int gtav_features_setting_enabled(uint32_t action) {
  switch (action) {
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_PRESERVE_SPEED:
      return g_spawn_preserve_speed;
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_REPLACE_PREVIOUS:
      return g_spawn_replace_previous;
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_AIRCRAFT_IN_FLIGHT:
      return g_spawn_aircraft_in_flight;
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_MAINTAIN_CROWD:
      return __atomic_load_n(&g_maintain_crowd, __ATOMIC_ACQUIRE);
    default:
      return 0;
  }
}
