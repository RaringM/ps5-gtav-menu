// The toggle and menu state of features.cpp's fragments in features/, their tuning constants and
// helpers, and the forward declarations the fragments call across each other. features.cpp includes
// it once, inside namespace gtavmenu::features, after features_internal.hpp (what it shares with
// the custom-pack lane), so the statics here stay local to that one translation unit. It is not a
// standalone header.
#pragma once

// Nitro-on-horn tuning. INPUT_VEH_HORN is GTA V control id 86. The boost nudges
// forward speed up by STEP each worker tick (90 Hz) and clamps to MAX (~252 km/h),
// so it ramps in ~0.2s then holds at the cap instead of accelerating without bound.
static const int GTAV_NITRO_HORN_CONTROL = 86;

// joaat("gadget_parachute") -- the parachute gadget hash given to the player by Infinite
// Parachutes. A weapon-hash argument to GIVE_WEAPON_TO_PED, not a native handler, so it stays a
// plain constant here (host-verified in test_stat_hashes.py).
static const uint32_t GTAV_GADGET_PARACHUTE_HASH = 0xFBAB5776u;

// Super-brake tuning. INPUT_VEH_BRAKE is GTA V control id 72. While the brake is held the
// worker tick drives forward speed toward a fraction of its current value each tick, so the
// car sheds speed hard but smoothly instead of snapping to a dead stop.
static const int GTAV_SUPER_BRAKE_CONTROL = 72;
static const float GTAV_SUPER_BRAKE_RETAIN = 0.30f;  // keep 30% of speed per tick while braking
// Per-frame forward displacement (metres) below which the car is treated as stopped/reversing
// rather than braking-forward, so the bleed stands down and lets reverse build. ~0.15 m/s at
// 60 fps -- small enough not to mask real forward braking, large enough to ignore jitter.
static const float GTAV_SUPER_BRAKE_FWD_EPS = 0.0025f;

struct NitroProfile {
  char label[16];  // inline (no relocation; see feature_catalog.h)
  float step_mps;
  float max_mps;
};

static const NitroProfile kNitroProfiles[] = {
    {"LOW", 3.0f, 50.0f},
    {"MED", 5.0f, 70.0f},
    {"HIGH", 8.0f, 90.0f},
};

static int g_last_spawned_vehicle;
// Most-recently-spawned object handle (the interactive move mode's edit target). Like
// g_last_spawned_vehicle this can go stale, so validate with roster_handle_alive before use.
static int g_last_spawned_object;
// New toggle/cycle state kept OUT of GtavFeatureState so the status-block ABI the
// client decodes stays unchanged; surfaced only via gtav_features_toggle_mask().
// Every default is stated explicitly here and re-applied authoritatively in
// gtav_features_init(); keep the two in sync when adding state.
static int g_super_jump_enabled = 0;
static int g_invisible_enabled = 0;
static int g_never_wanted_enabled = 0;
static int g_vehicle_god_enabled = 0;
static int g_nitro_enabled = 0;
static int g_engine_on_enabled = 0;
static int g_fast_move_enabled = 0;
static int g_no_ragdoll_enabled = 0;
static int g_seatbelt_enabled = 0;
static int g_keep_clean_enabled = 0;
static int g_super_proofs_enabled = 0;
static int g_no_crit_enabled = 0;
static int g_inf_stamina_enabled = 0;
static int g_inf_special_enabled = 0;
static int g_low_gravity_enabled = 0;
static int g_slow_motion_enabled = 0;
static int g_freeze_time_enabled = 0;
static int g_saved_location_valid = 0;
static int g_auto_heal_enabled = 0;
static int g_wanted_lock_enabled = 0;
static int g_keep_repaired_enabled = 0;
static int g_stick_to_ground_enabled = 0;
static int g_drift_mode_enabled = 0;
// Slippery Roads: constant reduced grip (ice physics), distinct from Drift's speed-gated grip.
static int g_slippery_enabled = 0;
static int g_super_brake_enabled = 0;
// Super Brake direction tracking. The brake control (72) is ALSO reverse, and GET_ENTITY_SPEED
// is unsigned, so the bleed must only fire while the car is actually moving forward (otherwise it
// force-sets a positive forward speed every frame and the car can never reverse). We recover the
// signed travel direction from the per-frame position delta projected onto the car's facing.
static int g_super_brake_have_prev = 0;
static float g_super_brake_prev_x = 0.0f;
static float g_super_brake_prev_y = 0.0f;
static int g_cruise_control_enabled = 0;
static uint32_t g_cruise_speed_index = 2u;  // index into kCruiseSpeeds; default 60 km/h
static int g_night_vision_enabled = 0;
static int g_seethrough_enabled = 0;
// Menyoo-gap wave 1 toggles. Infinite Parachutes re-grants GADGET_PARACHUTE on the game-thread
// tick; Spawn Maxed/Invincible are pure display flags read at vehicle create-time; Thin
// Population re-asserts the population budgets to 0 on the game-thread tick.
static int g_inf_parachute_enabled = 0;
static int g_spawn_maxed_enabled = 0;
static int g_spawn_invincible_enabled = 0;
// Spawn Upgraded: Spawn Maxed's performance + every visual part of the new car's kit (lsc.inc).
static int g_spawn_upgraded_enabled = 0;
static int g_thin_population_enabled = 0;
static uint32_t g_population_density_index = 1;
// Population is pick then apply (list_kinds.def CHOICE): Left/Right stage g_population_pick and
// Cross makes it the live g_population_density_index the game-thread tick enforces. The pick
// follows any other change to the live index (profile load, Disable All). Worker-only.
static uint32_t g_population_pick = 1;
static uint32_t g_population_seen = 1;
static uint32_t population_pick(void) {
  if (g_population_seen != g_population_density_index) {
    g_population_seen = g_population_density_index;
    g_population_pick = g_population_density_index;
  }
  return g_population_pick;
}
static int g_spawn_preserve_speed = 1;
static int g_spawn_replace_previous = 1;
static int g_spawn_aircraft_in_flight = 1;
// Menyoo-gap wave 2: police + peds + gangs ignore the player (game-thread re-assert).
static int g_ignored_by_all_enabled = 0;
static int g_bodyguard_invincible_enabled = 0;
static uint32_t g_bodyguard_health_index = 1u;      // 200 HP
static uint32_t g_bodyguard_armor_index = 1u;       // 100 armor
static uint32_t g_bodyguard_formation_index = 0u;   // default group formation
static uint32_t g_bodyguard_aggression_index = 0u;  // 0 = DEFENSIVE (react & protect)
static uint32_t g_bodyguard_weapon_index = 0u;      // 0 = CARBINE (armed so guards can defend)
static uint32_t g_bodyguard_accuracy_index = 2u;    // 2 = HIGH (effective return fire)
static int g_bodyguard_blips_enabled = 0;           // tag tracked guards on the minimap
// Combat config (driven by the aggression preset) is applied at spawn and re-applied on the
// game-thread bodyguard tick whenever the preset changes -- this flag marks that pending work.
static int g_bodyguard_combat_dirty = 0;
static uint32_t g_timecycle_index = 0;
static uint32_t g_animpostfx_index = 0;
static int g_xenon_enabled = 0;
static int g_hud_enabled = 0;
static int g_hud_speedo_enabled = 1;
static int g_hud_coords_enabled = 1;
static int g_hud_fps_enabled = 1;
static int g_hud_distance_enabled = 0;
static uint32_t g_weather_index = 0;
static uint32_t g_time_index = 0;
static uint32_t g_wanted_index = 0;
static uint32_t g_nitro_power_index = 1u;
static uint32_t g_timescale_index = 0;
static uint32_t g_gravity_index = 0;
static uint32_t g_clock_hour = 12u;
static uint32_t g_move_rate_index = 1u;       // index into kMoveRates; default MED (1.4x)
static uint32_t g_paint_primary_index = 0;    // index into kPaintColors
static uint32_t g_paint_secondary_index = 0;  // index into kPaintColors
static uint32_t g_window_tint_index = 0;      // index into kWindowTints
static uint32_t g_neon_index = 0;             // index into kColorPresets (0 = Off)
static uint32_t g_tyre_smoke_index = 0;       // index into kColorPresets (0 = Off)
// LSC expansion 2 cycler state.
static uint32_t g_wheel_type_index = 0;        // index into kWheelTypes
static int32_t g_livery_stage = -1;            // -1 = none, else texture then kit livery (lsc.inc)
static int g_livery_vehicle = 0;               // vehicle g_livery_stage was read from
static uint32_t g_plate_style_index = 0;       // number-plate style id (0..5)
static uint32_t g_plate_text_index = 0;        // index into kPlatePresets
static uint32_t g_pearl_color_index = 0;       // index into kPaintColors (pearlescent)
static uint32_t g_wheel_color_index = 0;       // index into kPaintColors (wheel tint)
static uint32_t g_custom_primary_index = 0;    // index into kCustomColors
static uint32_t g_custom_secondary_index = 0;  // index into kCustomColors
static int g_rainbow_neon_enabled = 0;         // per-tick neon hue cycle
static uint32_t g_rainbow_neon_phase = 0;      // 0..359 hue, advanced each tick
// Weapon-effect flags: written by the worker (toggle handler), read by the game/script
// thread (the frame-hook tick). volatile gives single-writer/single-reader visibility;
// relaxed ordering is fine for a 0/1 toggle (no dependent data is published with it).
static volatile int g_explosive_ammo_enabled = 0;
static volatile int g_fire_ammo_enabled = 0;
// Explosive Melee: like explosive ammo, but the game-thread tick only fires on a melee impact.
static volatile int g_explosive_melee_enabled = 0;
// No-Reload / Infinite Clip: flag flip on the worker; re-asserted on the game-thread player tick.
static int g_no_reload_enabled = 0;
// Weapon-damage multiplier: index into kWeaponDamageMults (0 = x1 / off). Re-asserted
// each worker tick because the engine resets the modifier on weapon switch.
static uint32_t g_weapon_damage_index = 0;
// Rainbow body-paint: per-tick custom-primary hue sweep (same shape as rainbow neon).
static int g_rainbow_paint_enabled = 0;
static uint32_t g_rainbow_paint_phase = 0;
// Noclip / free-move: while enabled the chosen player entity is frozen and re-placed
// each frame along the look vector. The per-frame driver runs on the GAME thread (the
// frame-hook tick), while the toggle + disable_all run on the scePad worker thread, so
// these two are touched from both threads -> volatile. g_noclip_entity is the frozen
// handle so the driver can unfreeze the previous entity if the player swaps
// ped<->vehicle, and the disable path can release whatever is currently frozen.
static volatile int g_noclip_enabled = 0;
static volatile int g_noclip_entity = 0;
// Menu-visible state mirrored from the worker tick so the game-thread noclip driver can
// stand down while the menu is open (else it would steal the movement stick from nav).
static volatile int g_menu_open = 0;
// Fly modes (fly.inc): velocity-driven flight, run on the GAME thread from
// gtav_features_game_thread_tick(). Volatile mode state (NOT saved toggle bits, conserving the
// scarce toggle mask): g_fly_mode = on-foot player fly (Off/On/Fast), g_vehicle_fly_mode = current
// vehicle fly (Off/On/Fast). Touched from both threads (the cycler runs on the worker, the driver
// on the game thread), like g_noclip_enabled.
static volatile int g_fly_mode = 0;
static volatile int g_vehicle_fly_mode = 0;
// Gun toolkit (gun_toolkit.inc): the active gun (0 Off / 1 Gravity / 2 Teleport / 3 Kaboom). The
// cycler runs on the worker; the raycast driver runs on the game thread -> volatile, like the fly
// modes. Not a saved toggle bit.
static volatile int g_active_gun = 0;
// World spectacle (spectacle.inc). g_wind_index is worker-only (cycler + value label), runtime-only
// (not persisted). g_cam_shake_index is the camera-shake mode: the worker cycler writes it and the
// game-thread tick re-asserts the shake -> volatile.
static uint32_t g_wind_index = 0;
static volatile int g_cam_shake_index = 0;
// Free / cinematic camera (free_cam.inc). g_free_cam_active is the transient master flag (NOT a
// saved toggle): set on enter by the worker (FREE_CAM action), cleared by the game-thread driver
// when the user exits (Circle) -- so it is touched from both threads, like
// g_object_move_mode_enabled. g_free_cam_speed_index selects the fly speed (worker cycler + value
// label). g_free_cam_vis_request is the worker-consumed menu-visibility request (0 none / 1 hide /
// 2 show), exactly like the object move mode: the game-thread driver cannot call
// gtav_menu_set_visible itself.
static volatile int g_free_cam_active = 0;
static uint32_t g_free_cam_speed_index = 1u;  // index into kFreeCamSpeeds; default Normal
static volatile int g_free_cam_vis_request = 0;
// Wardrobe full-player camera (wardrobe.inc). Worker sets this true while the Wardrobe submenu is
// open (visible, not parked); the game-thread driver creates a scripted cam in front of the ped so
// the user sees outfit changes "in store" style, and tears it down when the flag clears. Outside
// the frame-hook gate so the worker setter + a no-hook build both compile.
static volatile int g_wardrobe_cam_active = 0;
// Interactive object placement. g_object_move_mode_enabled is the transient master flag
// (NOT a saved toggle): set on enter (worker, via Move Last Object, or game thread, via
// auto-edit-on-spawn), read + cleared by the game-thread driver (object_move.inc). It runs
// while the menu is CLOSED -- the inverse of noclip's stand-down. g_object_move_entity is the
// driver's currently-acquired (frozen) object handle (0 = re-acquire next tick); shared here so
// the auto-edit hook in spawn_entity.inc can force a re-acquire by zeroing it. g_auto_edit_object
// is the saved display toggle. g_object_move_vis_request is the worker-consumed menu-visibility
// request (0 none / 1 hide / 2 show): the driver cannot call gtav_menu_set_visible itself (it
// does worker-thread-only logging), so the worker applies it from gtav_menu_worker_tick.
static volatile int g_object_move_mode_enabled = 0;
static int g_object_move_entity = 0;
static int g_auto_edit_object_enabled = 0;
static volatile int g_object_move_vis_request = 0;
// Move-mode sub-state (driven by the game-thread driver; read by the worker readout for the HUD).
// g_object_move_aim_mode: 0 = free-move (stick translate), 1 = aim-follow (prop tracks the camera
// look at g_object_move_aim_dist metres). g_object_move_surface_snap: aim sub-layer that raycasts
// the prop onto the first surface under the camera forward. g_object_move_sel_index: edit-target
// cursor into the live object roster (-1 = the last-spawned default, back-compatible).
static volatile int g_object_move_aim_mode = 0;
static volatile int g_object_move_surface_snap = 0;
static int g_object_move_sel_index = -1;
// Free-move ground-lock: when on, the prop's Z snaps to the terrain under its XY every frame
// (D-pad Down toggles it in free-move). Transient per session.
static volatile int g_object_move_ground_lock = 0;
// Set at every entry (manual or auto-edit-on-spawn) so the driver seeds the button latches from the
// live pad state on its first tick -- a button still held from the spawn/entry press is then NOT
// misread as a fresh press (which used to instant-commit/place the prop). Declared here, before the
// .inc includes, so spawn_entity.inc's auto-edit path can set it too.
static volatile int g_object_move_consume_entry = 0;
// When set, Circle in move mode CANCELS THE SPAWN -- it deletes the prop instead of reverting it to
// the entry pose. Set only on auto-edit-on-spawn entry (the prop didn't exist before, so "cancel"
// means "undo the spawn"); cleared on manual Move-Last entry and whenever the edit target changes
// (select/duplicate/delete) so Circle can never delete an unrelated or pre-existing prop.
static volatile int g_object_move_cancel_deletes = 0;
static float g_object_move_aim_dist = 3.0f;
// Skip-Prologue: once armed (by the Skip Prologue action), the WORKER tick continuously
// stamps the prologue1 mission-complete script global. The worker runs during a story load
// (the game-thread hook does not), so re-stamping every tick wins the flow-controller's
// prologue-launch read after the corrupt save re-zeros the global. Plain global store, no
// native, no cloud sync -- cannot trigger the profile-setting crash. Idempotent (value=1).
// Only meaningful when the script-globals write path is compiled in.
#if defined(GTAV_MENU_ENABLE_SCRIPT_GLOBALS) && GTAV_MENU_ENABLE_SCRIPT_GLOBALS
static volatile int g_prologue_skip_armed = 0;
#endif
// Debug overlay: read-only on-screen diagnostics panel (render-only, worker-safe).
static int g_debug_overlay_enabled = 0;

// Minigame "fun modes". Internal dense ids (0 = none); distinct from the action enum.
// Keep the order in sync with the GTAV_NATIVE_SHELL_ACTION_TOGGLE_MINIGAME_* mapping in
// minigame.inc and the kMinigamesItems[] menu rows.
enum {
  GTAV_MINIGAME_NONE = 0,
  GTAV_MINIGAME_RIOT,
  GTAV_MINIGAME_METEOR,
  GTAV_MINIGAME_STORM,
  GTAV_MINIGAME_INFERNO,
  GTAV_MINIGAME_RAGDOLL,
  GTAV_MINIGAME_BLACKOUT,  // Phase B
  GTAV_MINIGAME_ZOMBIES,   // Phase B
  GTAV_MINIGAME_FLOOD,     // Phase B
  GTAV_MINIGAME_COUNT,
};
// Mutually-exclusive display flags: at most one element is 1. One array (not N scalars) so a
// feature_toggles.def row can name an lvalue (g_minigame_on[GTAV_MINIGAME_X]) for the mask /
// init / restore / checkmark expansions. g_active_minigame is the authoritative active id the
// game-thread driver reads. volatile: written on the scePad worker (toggle handler /
// disable_all), read on the game thread (the frame-hook driver).
static volatile int g_minigame_on[GTAV_MINIGAME_COUNT];
static volatile int g_active_minigame = GTAV_MINIGAME_NONE;

// Streaming-aware teleport state, advanced from the worker tick. While active the
// chosen entity is frozen at the destination so it can't fault on unstreamed void;
// we keep requesting collision and release it once the area streams in (or times
// out), letting it settle onto the now-loaded ground.
static int g_tp_active;
static int g_tp_entity;
static float g_tp_x;
static float g_tp_y;
static float g_tp_z;
static int g_tp_ticks_left;
// How to resolve the destination Z when the freeze is released (set per teleport kind by
// start_teleport). Waypoint/objective blips carry only X/Y, so they SNAP onto the streamed
// ground -- the fix for arriving in the sky or under the terrain. Curated presets and the
// saved location keep their stored Z but get a FLOOR safety net: raised onto the ground only
// when they would otherwise sit below it, which can never lower an intentional rooftop /
// mountain height. NONE keeps the exact Z (legacy escape hatch). Resolved in the poll once
// collision has streamed in -- GET_GROUND_Z reads false on an unloaded cell. INTERIOR (a pack
// interior's place) is exact too, without the 2 m lift (it put the player inside a 4 m room's
// ceiling on hardware), and holds the freeze until the interior's own collision is resident.
enum GtavTeleportClamp {
  GTAV_TP_CLAMP_NONE = 0,
  GTAV_TP_CLAMP_FLOOR = 1,
  GTAV_TP_CLAMP_SNAP = 2,
  GTAV_TP_CLAMP_INTERIOR = 3,
};
static int g_tp_clamp;       // GtavTeleportClamp for the in-flight teleport
static int g_tp_is_vehicle;  // destination entity is a vehicle (seat it ON_GROUND_PROPERLY)
// ~3s at the 90 Hz worker cadence: long enough to stream a far cell, bounded so a
// failed stream still releases the freeze instead of stranding the player.
static const int GTAV_TELEPORT_TIMEOUT_TICKS = 270;
// Lift applied above the resolved ground when a teleport settles: small for a ped (just clear
// the mesh), a touch more for a vehicle so it drops onto its wheels (then squared up by
// SET_VEHICLE_ON_GROUND_PROPERLY). HW-tunable, like Stick-to-Ground's airborne band.
static const float GTAV_TP_GROUND_OFFSET_PED = 1.0f;
static const float GTAV_TP_GROUND_OFFSET_VEHICLE = 1.5f;
// Full vehicle health for engine/body/petrol-tank setters (GTA's stock maximum).
static const float GTAV_VEHICLE_FULL_HEALTH = 1000.0f;

static Vec3 g_saved_location;

// Drift Mode speed gate. SET_VEHICLE_REDUCE_GRIP is binary at the native level and GTA
// documents it as reducing grip "so it's hard to go anywhere" -- held on at a standstill
// the wheels spin without traction and the car can never launch. So we only assert the
// grip cut once the car is already rolling and restore full grip below the threshold,
// letting it accelerate away normally and only break loose when there is speed to slide.
// SET_VEHICLE_REDUCE_GRIP is a hard on/off (there is no graded grip native bound), so the
// only control we have over feel is WHEN it engages. Engaging at a low speed made the car
// slip under throttle almost from launch -- the reported "accelerating is a serious
// challenge". Raise the engage point to ~40 km/h so low/mid-speed driving and launches keep
// full grip, and use a hysteresis band (engage high, release lower) so the grip doesn't
// chatter on/off around a single threshold, which felt twitchy and inconsistent.
static const float GTAV_DRIFT_ENGAGE_MPS = 11.0f;  // ~40 km/h: only slide once moving fast
static const float GTAV_DRIFT_RELEASE_MPS = 8.0f;  // ~29 km/h: restore grip below this

// Whether drift grip-reduction should be asserted on vehicle `v` right now. Stateful so the
// engage/release thresholds form a hysteresis band. Falls back to 1 (the old always-on
// behaviour) if the speed getter is unavailable.
static int drift_reduce_grip_now(int v) {
  if (!g_n.get_entity_speed) return 1;
  static int s_drift_engaged = 0;
  const float spd = invoke_return<float>(g_n.get_entity_speed, v);
  if (s_drift_engaged) {
    if (spd < GTAV_DRIFT_RELEASE_MPS) s_drift_engaged = 0;
  } else if (spd >= GTAV_DRIFT_ENGAGE_MPS) {
    s_drift_engaged = 1;
  }
  return s_drift_engaged;
}

// GET_BLIP_COORDS(blip) returns a rage scrVector the same way GET_ENTITY_COORDS
// does, but takes a single blip-id arg. (Waypoint blips populate x/y; z is 0.)
static Vec3 invoke_vector_blip(uint64_t address, int blip) {
  Vec3 zero = {0.0f, 0.0f, 0.0f};
  if (!address) return zero;  // unresolved native slot: zeroed vec, never a null jump
  gtavmenu::NativeCallContext ctx;
  ctx.reset();
  ctx.push(blip);
  gtavmenu::note_native_call(address);
  ((void (*)(gtavmenu::NativeArg*))(uintptr_t)address)(&ctx.native_arg);
  Vec3 v;
  v.x = *reinterpret_cast<const float*>(&ctx.returns[0]);
  v.y = *reinterpret_cast<const float*>(&ctx.returns[1]);
  v.z = *reinterpret_cast<const float*>(&ctx.returns[2]);
  return v;
}

static int native_player_id() {
  return invoke_return<int>(g_n.player_id);
}

// Validated handle accessors for the per-tick re-assertions. PLAYER_PED_ID returns 0
// when there is no usable player ped (loading screen, dead, cutscene), so passing it
// to a ped native faults the same way the spawn path guards against (ped <= 0).
// PLAYER_ID is different: index 0 is the VALID local player and -1 means invalid, so
// callers must treat >= 0 as valid -- never > 0, which would reject the local player.
static int valid_player_ped() {
  int ped = native_player_ped_id();
  return ped > 0 ? ped : 0;
}
static int valid_player_id() {
  int player = native_player_id();
  return player >= 0 ? player : -1;
}

static int has_core_player_natives() {
  return g_n.player_id && g_n.player_ped_id;
}

#if GTAV_MENU_ENABLE_FRAME_HOOK
// Defined in noclip.inc / minigame.inc / autopilot.inc (all included after weapon_fx.inc,
// whose game-thread tick calls them).
static void noclip_game_thread_tick(void);
static void minigame_game_thread_tick(void);
static void autopilot_game_thread_tick(void);
static void object_move_game_thread_tick(void);
static void emote_game_thread_tick(void);
static void fly_game_thread_tick(void);
static void gun_toolkit_game_thread_tick(void);
static void free_cam_game_thread_tick(void);
static void spectacle_game_thread_tick(void);
#if defined(GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM) && \
    GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM && GTAV_MENU_ENABLE_NATIVE_FEATURES
// Native instructional-button bar (instructional_buttons.inc): requests/builds/draws the Scaleform
// on the game thread. Forward-declared here so weapon_fx.inc's game-thread tick can call it.
static void instructional_game_thread_tick(void);
#endif
#endif
// Clear every minigame mode (and the active id). Defined in minigame.inc; called from
// disable_all_features (teleport.inc, included later). Flag-clear only -- no native call --
// so it is safe to run at init via import_profile().
static void minigame_stop_all(void);

// Apply the spawner-default toggles (Spawn Maxed / Spawn Invincible) to a freshly created
// vehicle. Defined in lsc.inc (where the vehicle-mod slot ids live) but called from
// spawn_vehicle_model_hash in spawn_skin.inc, which is included earlier -- hence the forward
// declaration. The `worker` arg is the spawn job's context flag (= allow_block), so the body
// uses invoke_*_ctx to run on the correct (game) thread.
static void apply_spawn_vehicle_defaults(int worker, int vehicle);

// Minimal libm-free sine/cosine (the payload ELF and host tests do not link -lm; only
// builtin-lowered sqrtf is safe). Bhaskara-style parabola + one refinement pass, accurate to
// ~0.001 -- ample for a placement-direction vector. Input in radians. (noclip.inc keeps its
// own copy because those are gated behind the frame-hook build; these stay always-available so
// the object spawner can place props in any build.)
static const float GTAV_FEAT_PI = 3.14159265358979323846f;
static const float GTAV_FEAT_DEG2RAD = 0.017453292519943295f;
static float feat_sinf(float x) {
  const float two_pi = 2.0f * GTAV_FEAT_PI;
  while (x > GTAV_FEAT_PI) x -= two_pi;
  while (x < -GTAV_FEAT_PI) x += two_pi;
  const float b = 4.0f / GTAV_FEAT_PI;
  const float c = -4.0f / (GTAV_FEAT_PI * GTAV_FEAT_PI);
  float y = b * x + c * x * (x < 0.0f ? -x : x);
  y = 0.225f * (y * (y < 0.0f ? -y : y) - y) + y;  // refinement (P = 0.225)
  return y;
}
static float feat_cosf(float x) {
  return feat_sinf(x + 0.5f * GTAV_FEAT_PI);
}

// weapon_components.inc (included after the pack lane, below): the pack-weapon notes the earlier
// weapon rows (Weapon Tint, Give Max Ammo, the browser give) call.
static int weapon_tint_note(uint32_t weapon, uint32_t index);
static void give_max_ammo_extra(int ped);
#if GTAV_MENU_ENABLE_CUSTOM_PACKS && GTAV_MENU_CUSTOM_PACK_ENGINE
static const char* weapon_given_note(uint32_t weapon);
#endif
