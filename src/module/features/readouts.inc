// What the menu shows of the feature state: list values, the HUD, zombie, object-move and debug
// readouts, and a refused job's message.
//
// Source fragment of features.cpp.

// Index a label table by a wraparound index: LABEL_OF(kFoo, idx) is the element
// kFoo[idx % count]. Collapses the repeated kFoo[idx % (sizeof(kFoo)/sizeof(kFoo[0]))]
// spelling in the value-label switch below to one readable call (#undef'd after it).
#define LABEL_OF(table, idx) ((table)[(idx) % (sizeof(table) / sizeof((table)[0]))])

// Current display value for a list-cycler action (weather/time), pushed to the menu
// so it can render "< VALUE >". Empty string for non-list actions.
extern "C" const char* gtav_features_value_label(uint32_t action) {
  switch (action) {
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_POPULATION_DENSITY:
      return kPopulationLabels[population_pick() % 4u];
    case GTAV_NATIVE_SHELL_ACTION_UNINSTALL_PACK:
      return pack_uninstall_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEATHER:
      return LABEL_OF(kWeatherTypes, g_weather_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TIME:
      return LABEL_OF(kTimesOfDay, g_time_index).name;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WANTED:
      return LABEL_OF(kWantedLevels, g_wanted_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_NITRO_POWER:
      return current_nitro_profile().label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CRUISE_SPEED:
      return LABEL_OF(kCruiseSpeeds, g_cruise_speed_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_DOOR:
      return LABEL_OF(kVehicleDoorNames, g_vehicle_door_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_HEADLIGHTS:
      return LABEL_OF(kHeadlightNames, g_headlight_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_LOCK:
      return LABEL_OF(kVehicleLockNames, g_vehicle_lock_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_TINT:
      return LABEL_OF(kWeaponTintNames, g_weapon_tint_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_COMPONENT:
      return weapon_component_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_SUPP:
      return g_wattach_on[GTAV_WATTACH_SUPP] ? "On" : "Off";
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_SCOPE:
      return g_wattach_on[GTAV_WATTACH_SCOPE] ? "On" : "Off";
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_GRIP:
      return g_wattach_on[GTAV_WATTACH_GRIP] ? "On" : "Off";
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_CLIP:
      return g_wattach_on[GTAV_WATTACH_CLIP] ? "On" : "Off";
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_FLASH:
      return g_wattach_on[GTAV_WATTACH_FLASH] ? "On" : "Off";
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WARDROBE_SLOT:
      return kPedSlots[g_wardrobe_slot_index % GTAV_WARDROBE_SLOTS].name;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WARDROBE_STYLE:
      snprintf(g_wardrobe_style_label, sizeof(g_wardrobe_style_label), "%u",
               g_wardrobe_drawable[g_wardrobe_slot_index % GTAV_WARDROBE_SLOTS]);
      return g_wardrobe_style_label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WARDROBE_TEXTURE:
      snprintf(g_wardrobe_texture_label, sizeof(g_wardrobe_texture_label), "%u",
               g_wardrobe_texture[g_wardrobe_slot_index % GTAV_WARDROBE_SLOTS]);
      return g_wardrobe_texture_label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_SAVED_VEHICLE_SLOT:
      return saved_vehicle_slot_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OUTFIT_SLOT:
      return outfit_slot_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_AUTOPILOT_MODE:
      return LABEL_OF(kApModes, mode_pick_sync(&g_autopilot_pick, g_autopilot_mode)).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_AUTOPILOT_AGGRESSION:
      return LABEL_OF(kAp, g_autopilot_aggression_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_AUTOPILOT_SPEED:
      return LABEL_OF(kApSpd, g_autopilot_speed_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_FLY_MODE:
      return LABEL_OF(kFlyModes, mode_pick_sync(&g_fly_pick, g_fly_mode)).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_FLY:
      return LABEL_OF(kFlyModes, mode_pick_sync(&g_vehicle_fly_pick, g_vehicle_fly_mode)).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ACTIVE_GUN:
      return LABEL_OF(kGunModes, mode_pick_sync(&g_gun_pick, g_active_gun)).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WIND:
      return LABEL_OF(kWindLevels, g_wind_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CAM_SHAKE:
      return LABEL_OF(kCamShakeLevels, (uint32_t)g_cam_shake_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_FREE_CAM_SPEED:
      return LABEL_OF(kFreeCamSpeeds, g_free_cam_speed_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ENTITY_ALPHA:
      return LABEL_OF(kEntityAlphaLevels, g_entity_alpha_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TIME_SCALE:
      return LABEL_OF(kTimeScales, g_timescale_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_GRAVITY:
      return LABEL_OF(kGravityLevels, g_gravity_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_MOVE_RATE:
      return LABEL_OF(kMoveRates, g_move_rate_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_SPAWN_AT:
      return LABEL_OF(kObjSpawnAtLabels, g_obj_spawn_at_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_DISTANCE:
      return LABEL_OF(kObjDistances, g_obj_distance_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_HEADING:
      return LABEL_OF(kObjHeadings, g_obj_heading_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_ON_GROUND:
      return LABEL_OF(kObjOnGroundLabels, g_obj_on_ground_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_0:
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_1:
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_2:
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_3:
      return keybind_value_label(action - GTAV_NATIVE_SHELL_ACTION_CYCLE_KEYBIND_0);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TIMECYCLE:
      return timecycle_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_ANIMPOSTFX:
      return animpostfx_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PAINT_PRIMARY:
      return LABEL_OF(kPaintColors, g_paint_primary_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PAINT_SECONDARY:
      return LABEL_OF(kPaintColors, g_paint_secondary_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WINDOW_TINT:
      return LABEL_OF(kWindowTints, g_window_tint_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_NEON:
      return LABEL_OF(kColorPresets, g_neon_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_TYRE_SMOKE:
      return LABEL_OF(kColorPresets, g_tyre_smoke_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WHEEL_TYPE:
      return LABEL_OF(kWheelTypes, g_wheel_type_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KIT_SLOT:
      return kit_slot_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_KIT_PART:
      return kit_part_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_LIVERY:
      return livery_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PLATE_STYLE:
      return LABEL_OF(kPlateStyles, g_plate_style_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PLATE_TEXT:
      return LABEL_OF(kPlatePresets, g_plate_text_index);
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_PEARLESCENT:
      return LABEL_OF(kPaintColors, g_pearl_color_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WHEEL_COLOR:
      return LABEL_OF(kPaintColors, g_wheel_color_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CUSTOM_PRIMARY:
      return LABEL_OF(kCustomColors, g_custom_primary_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CUSTOM_SECONDARY:
      return LABEL_OF(kCustomColors, g_custom_secondary_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CLOCK_HOUR: {
      static char s_clock_label[8];
      snprintf(s_clock_label, sizeof(s_clock_label), "%02u:00", g_clock_hour % 24u);
      return s_clock_label;
    }
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_DAMAGE:
      return LABEL_OF(kWeaponDamageMults, g_weapon_damage_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_CASH:
      return cash_value_label();
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_HEALTH:
      return LABEL_OF(kBodyguardHealthPresets, g_bodyguard_health_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_ARMOR:
      return LABEL_OF(kBodyguardArmorPresets, g_bodyguard_armor_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_FORMATION:
      return LABEL_OF(kBodyguardFormationPresets, g_bodyguard_formation_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_AGGRESSION:
      return LABEL_OF(kBodyguardAggression, g_bodyguard_aggression_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_WEAPON:
      return LABEL_OF(kBodyguardWeapons, g_bodyguard_weapon_index).label;
    case GTAV_NATIVE_SHELL_ACTION_CYCLE_BODYGUARD_ACCURACY:
      return LABEL_OF(kBodyguardAccuracy, g_bodyguard_accuracy_index).label;
    default:
      break;
  }
  // Per-slot mod pickers share one range handler (contiguous action block). The "/M"
  // tracks the live vehicle, so recompute the count here rather than caching it.
  if (action >= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST &&
      action <= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_LAST) {
    sync_mod_stage_to_vehicle();  // reflect the car's actual installed tiers
    const uint32_t idx = action - GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST;
    const int count = live_mod_count(kVehicleModSlots[idx].slot);
    if (count == 0 && current_vehicle()) return "None";  // the car's kit has no parts here
    int lvl = g_mod_stage[idx];
    if (lvl > count - 1) lvl = count - 1;
    if (lvl < -1) lvl = -1;
    return mod_level_label(kVehicleModSlots[idx].slot, lvl, count);
  }
  return "";
}
#undef LABEL_OF

// Defined further down; import_profile resets state through it before re-applying.
static uint32_t disable_all_features();

// Fill the HUD readout from worker-safe getter natives. Speed is converted m/s ->
// km/h. Coords/heading come from the player entity (the vehicle when driving, so the
// readout tracks the car). Each field is guarded on its getter so a partial table
// still yields a usable (if sparser) overlay. Returns whether the overlay should draw.
extern "C" int gtav_features_hud_readout(GtavHudReadout* out) {
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
  out->hud_enabled = g_hud_enabled ? 1u : 0u;
  out->show_speedo = g_hud_speedo_enabled ? 1u : 0u;
  out->show_coords = g_hud_coords_enabled ? 1u : 0u;
  out->show_fps = g_hud_fps_enabled ? 1u : 0u;
  out->show_distance = g_hud_distance_enabled ? 1u : 0u;
  if (!g_hud_enabled || !g_n.player_ped_id) return g_hud_enabled ? 1 : 0;

  int ped = native_player_ped_id();
  if (!ped) return 1;
  int in_vehicle = 0;
  int v = 0;
  if (g_n.is_ped_in_any_vehicle && g_n.get_vehicle_ped_is_in &&
      invoke_return<int>(g_n.is_ped_in_any_vehicle, ped, 0)) {
    v = invoke_return<int>(g_n.get_vehicle_ped_is_in, ped, 0);
    in_vehicle = v ? 1 : 0;
  }
  out->in_vehicle = in_vehicle ? 1u : 0u;
  int entity = in_vehicle ? v : ped;
  if (g_n.get_entity_speed) {
    out->speed_kmh = invoke_return<float>(g_n.get_entity_speed, entity) * 3.6f;
  }
  if (g_n.get_entity_coords) {
    Vec3 c = invoke_vector(g_n.get_entity_coords, entity, 1);
    out->x = c.x;
    out->y = c.y;
    out->z = c.z;
  }
  if (g_n.get_entity_heading) {
    out->heading = invoke_return<float>(g_n.get_entity_heading, entity);
  }
  // Distance to the active waypoint blip (planar X/Y), reusing the same blip natives as
  // teleport-to-waypoint. Player position comes from the ped, not the vehicle, so the
  // readout tracks the player. has_waypoint stays 0 when no waypoint is set.
  if (g_hud_distance_enabled && g_n.get_first_blip_info_id && g_n.get_blip_coords &&
      g_n.get_entity_coords) {
    int blip = invoke_return<int>(g_n.get_first_blip_info_id, 8);
    if (blip != 0 &&
        !(g_n.get_blip_info_id_type && invoke_return<int>(g_n.get_blip_info_id_type, blip) == 0)) {
      Vec3 wp = invoke_vector_blip(g_n.get_blip_coords, blip);
      Vec3 cur = invoke_vector(g_n.get_entity_coords, ped, 1);
      float dx = wp.x - cur.x;
      float dy = wp.y - cur.y;
      out->distance_m = sqrtf(dx * dx + dy * dy);
      out->has_waypoint = 1u;
    }
  }
  return 1;
}

// Fill the Zombie Outbreak survival HUD snapshot for the worker render path. Worker-safe: plain
// reads of the game-thread-owned survival state (defined in minigame.inc, under the frame-hook
// gate) -- never a native call. out->active is 1 only while Zombie Outbreak is the active
// minigame, which is the HUD's draw gate; the survival state is inert without the frame hook.
extern "C" int gtav_features_zombie_readout(GtavZombieReadout* out) {
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
#if GTAV_MENU_ENABLE_FRAME_HOOK
  if (g_active_minigame != GTAV_MINIGAME_ZOMBIES) return 1;
  out->active = 1u;
  out->wave = (uint32_t)(g_zombie_wave < 0 ? 0 : g_zombie_wave);
  out->kills = g_zombie_kills;
  const int remaining = g_zombie_roster_n + g_zombie_to_spawn;
  out->remaining = (uint32_t)(remaining < 0 ? 0 : remaining);
  out->state = (uint32_t)g_zombie_state;
#endif
  return 1;
}

// Fill the interactive object-move readout for the worker render path. Worker-safe: plain
// reads of the game-thread-owned latch (object_move.inc), never a getter native. out->active
// gates the placement HUD; it is set only while move mode is engaged and an object is
// acquired (the latch holds a real pose).
extern "C" int gtav_features_object_move_readout(GtavObjectMoveReadout* out) {
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
#if GTAV_MENU_ENABLE_FRAME_HOOK
  if (!g_object_move_mode_enabled || !g_object_move_entity) return 1;
  out->active = 1u;
  out->can_rotate3 = object_move_can_rotate3() ? 1u : 0u;
  out->coarse = g_object_move_coarse ? 1u : 0u;
  out->x = g_object_move_pos.x;
  out->y = g_object_move_pos.y;
  out->z = g_object_move_pos.z;
  out->heading = g_object_move_heading;
  out->pitch = g_object_move_pitch;
  out->roll = g_object_move_roll;
  out->aim_mode = g_object_move_aim_mode ? 1u : 0u;
  out->aim_avail = g_n.get_gameplay_cam_coord ? 1u : 0u;
  out->snap_mode = g_object_move_surface_snap ? 1u : 0u;
  out->snap_avail = (g_n.start_shape_test_probe && g_n.get_shape_test_result) ? 1u : 0u;
  out->ground_lock = g_object_move_ground_lock ? 1u : 0u;
  out->aim_dist = g_object_move_aim_dist;
  {
    const int cnt = object_move_live_count();
    const int idx = object_move_index_of(g_object_move_entity);
    out->sel_count = (uint32_t)(cnt < 0 ? 0 : cnt);
    out->sel_index = (uint32_t)(idx < 0 ? 0 : idx + 1);
  }
#endif
  return 1;
}

// A game-thread job's refusal/failure, handed to the worker (gtav_features_take_job_refusal).
static char g_job_refusal[GTAV_FEATURE_MESSAGE_LEN];
static uint32_t g_job_refusal_result;
static uint32_t g_job_refusal_ready;
// The last action the menu queued for the game thread (enqueue_game_thread_action); NONE once run.
[[maybe_unused]] static uint32_t g_job_menu_action;

extern "C" int gtav_features_take_job_refusal(char* out, uint32_t cap, uint32_t* result) {
  if (!out || !cap || !__atomic_load_n(&g_job_refusal_ready, __ATOMIC_ACQUIRE)) return 0;
  snprintf(out, cap, "%s", g_job_refusal);
  if (result) *result = g_job_refusal_result;
  __atomic_store_n(&g_job_refusal_ready, 0u, __ATOMIC_RELEASE);
  return 1;
}

// Consume the game-thread move driver's pending menu-visibility request (0 none / 1 hide /
// 2 show), clearing it. Applied by the worker (gtav_menu_worker_tick) because the driver
// cannot safely call gtav_menu_set_visible from the game thread.
extern "C" int gtav_features_take_menu_visibility_request(void) {
  int r = g_object_move_vis_request;
  if (r) {
    g_object_move_vis_request = 0;
    return r;
  }
  // Free Camera shares the same worker-applied hide/show channel (the two modes are mutually
  // exclusive -- you cannot be placing an object and flying the free cam at once).
  r = g_free_cam_vis_request;
  if (r) g_free_cam_vis_request = 0;
  return r;
}

// Fill the read-only diagnostics snapshot for the debug overlay. Returns whether the
// overlay toggle is on. Pulls frame-hook telemetry (under the frame-hook gate), the
// resolved-native count, and the weapon-fx diagnostic counters (same TU statics).
extern "C" int gtav_features_debug_stats(GtavDebugStats* out) {
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
  out->overlay_enabled = g_debug_overlay_enabled ? 1u : 0u;
  out->native_ready = g_state.native_ready;
  out->last_action = g_state.last_action;
  out->last_result = g_state.last_result;
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  out->native_count = GTAV_NATIVE_ADDR_COUNT;
#endif
#if GTAV_MENU_ENABLE_FRAME_HOOK
  out->hook_active = gtav_frame_hook_is_active() ? 1u : 0u;
  out->hook_calls = gtav_frame_hook_call_count();
  out->jobs_run = gtav_frame_hook_jobs_run();
  out->jobs_dropped = gtav_frame_hook_jobs_dropped();
#endif
  out->wfx_tick_fired = g_wfx_tick_fired;
  out->wfx_impact_hit = g_wfx_impact_hit;
  out->wfx_effect_requested = g_wfx_effect_requested;
  out->wfx_last_x = g_wfx_last_x;
  out->wfx_last_y = g_wfx_last_y;
  out->wfx_last_z = g_wfx_last_z;
  out->gun_tick_fired = g_gun_tick_fired;
  out->gun_fire_detected = g_gun_fire_detected;
  out->gun_raycast_hit = g_gun_raycast_hit;
  out->gun_effect_applied = g_gun_effect_applied;
  out->gun_last_x = g_gun_last_x;
  out->gun_last_y = g_gun_last_y;
  out->gun_last_z = g_gun_last_z;
#if defined(GTAV_MENU_ENABLE_SCRIPT_GLOBALS) && GTAV_MENU_ENABLE_SCRIPT_GLOBALS
  // Global watch: sample the globals the subsystem manages so the overlay shows them flip
  // live (e.g. the despawn flag go 0->1 after the fix lands). Read-only plain slot reads via
  // the baked base -- safe from the render path. Only indices that are actually baked
  // (non-zero) are listed, so an un-baked feature contributes no row.
  if ((uintptr_t)GTAV_GLOBALS_BASE_ADDR != 0) {
    const uint32_t kWatch[] = {
        (uint32_t)GTAV_DESPAWN_GLOBAL_INDEX,
        (uint32_t)GTAV_PROLOGUE_GLOBAL_INDEX,
    };
    uint32_t n = 0;
    for (uint32_t i = 0; i < sizeof(kWatch) / sizeof(kWatch[0]) && n < GTAV_DEBUG_GLOBAL_WATCH_MAX;
         ++i) {
      if (kWatch[i] == 0u) continue;  // index not baked -> nothing to watch
      int32_t v = 0;
      out->sg_watch_valid[n] =
          gtav_script_read_global((uintptr_t)GTAV_GLOBALS_BASE_ADDR, kWatch[i], &v) == 0 ? 1u : 0u;
      out->sg_watch_index[n] = kWatch[i];
      out->sg_watch_value[n] = out->sg_watch_valid[n] ? v : 0;
      ++n;
    }
    out->sg_watch_count = n;
  }
#endif
  return g_debug_overlay_enabled ? 1 : 0;
}
