// The saved settings: copy the feature state to a profile and back, save it and load it.
//
// Source fragment of features.cpp.

// Capture the current menu state (toggles + cycler indices) into a profile struct.
extern "C" void gtav_features_export_profile(GtavFeatureProfile* out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->version = GTAV_FEATURE_PROFILE_VERSION;
  out->toggle_mask = gtav_features_toggle_mask();
  out->weather_index = g_weather_index;
  out->time_index = g_time_index;
  out->wanted_index = g_wanted_index;
  out->nitro_power_index = g_nitro_power_index;
  out->timescale_index = g_timescale_index;
  out->gravity_index = g_gravity_index;
  out->clock_hour = g_clock_hour;
  out->move_rate_index = g_move_rate_index;
  out->bodyguard_health_index = g_bodyguard_health_index;
  out->bodyguard_armor_index = g_bodyguard_armor_index;
  out->bodyguard_formation_index = g_bodyguard_formation_index;
  out->bodyguard_aggression_index = g_bodyguard_aggression_index;
  out->bodyguard_weapon_index = g_bodyguard_weapon_index;
  out->bodyguard_accuracy_index = g_bodyguard_accuracy_index;
  out->cruise_speed_index = g_cruise_speed_index;
  // Menu customisation lives in the bridge (render state), not features.cpp's globals.
  out->theme_index = gtav_native_bridge_theme();
  out->region_index = gtav_native_bridge_region();
  // v11: Worker Hz / Toast Time cycler indices (bridge-held render state, applied by menu.c).
  out->worker_hz_index = gtav_native_bridge_worker_hz_index();
  out->toast_time_index = gtav_native_bridge_toast_time_index();
  // v12: Theme Editor custom-theme channels (accent/selection/panel RGB).
  static_assert(GTAV_CUSTOM_THEME_CHANNELS == GTAV_PROFILE_CUSTOM_THEME_CHANNELS,
                "custom-theme channel count must match between the bridge and the profile");
  gtav_native_bridge_get_custom_theme(out->custom_theme);
  // v13: feel/accessibility tuners (bridge-held; Nav Delay/Speed are applied to the pad by menu.c).
  out->reduce_motion = (uint32_t)gtav_native_bridge_reduce_motion();
  out->nav_delay_index = gtav_native_bridge_nav_delay_index();
  out->nav_speed_index = gtav_native_bridge_nav_speed_index();
  out->touchpad_enabled = (uint32_t)gtav_native_bridge_touchpad_enabled();
  out->panel_width_index = gtav_native_bridge_panel_width_index();
  out->spawn_preserve_speed = g_spawn_preserve_speed;
  out->spawn_replace_previous = g_spawn_replace_previous;
  out->spawn_aircraft_in_flight = g_spawn_aircraft_in_flight;
  out->population_density_index = g_population_density_index;
  out->speedometer_layout = gtav_native_bridge_speedometer_layout();
  out->language_id = gtav_locale_id();
  // Browser favorites/recents also live in the bridge; copy them out for persistence.
  gtav_native_bridge_get_favorites(out->favorite_vehicles, out->favorite_peds);
  gtav_native_bridge_get_recents(out->recent_vehicles, out->recent_peds);
  // Global Quick pins (the top-level Quick menu) also live in the bridge.
  gtav_native_bridge_get_quick(out->quick_action, out->quick_param);
  // Live wardrobe editor working set (features.cpp-local) + the saved outfit slots.
  memcpy(out->wardrobe_drawable, g_wardrobe_drawable, sizeof(out->wardrobe_drawable));
  memcpy(out->wardrobe_texture, g_wardrobe_texture, sizeof(out->wardrobe_texture));
  memcpy(out->saved_outfit_drawable, g_saved_outfit_drawable, sizeof(out->saved_outfit_drawable));
  memcpy(out->saved_outfit_texture, g_saved_outfit_texture, sizeof(out->saved_outfit_texture));
  // Saved vehicle builds (per garage slot: model hash + indexed mod loadout).
  memcpy(out->saved_vehicle_model, g_saved_vehicle_model, sizeof(out->saved_vehicle_model));
  memcpy(out->saved_vehicle_mods, g_saved_vehicle_mods, sizeof(out->saved_vehicle_mods));
  // Keybinds: store each slot's resolved combo mask + its fixed feature action.
  for (uint32_t i = 0; i < GTAV_KEYBIND_SLOTS; ++i) {
    out->keybind_mask[i] = kKeybindCombos[g_keybind_combo[i] % kKeybindComboCount].mask;
    out->keybind_action[i] = kBindableActions[i].action;
  }
}

// Restore a profile: reset everything to defaults, set the cycler indices, then
// re-activate each toggle present in the mask so both live game state and the menu's
// displayed state match what was saved. Reaching activate() here is worker-safe -- the
// restored toggles are exactly the per-tick/modify-existing features.
extern "C" void gtav_features_import_profile(const GtavFeatureProfile* in) {
  if (!in) return;
  disable_all_features();
  // The profile comes off /data and may be hand-edited or corrupt, so clamp every
  // cycler index to its table at this trust boundary. Read sites already guard with
  // `% count`, but normalising here keeps the stored/displayed index honest.
  g_weather_index =
      in->weather_index % (uint32_t)(sizeof(kWeatherTypes) / sizeof(kWeatherTypes[0]));
  g_time_index = in->time_index % (uint32_t)(sizeof(kTimesOfDay) / sizeof(kTimesOfDay[0]));
  g_wanted_index = in->wanted_index % (uint32_t)(sizeof(kWantedLevels) / sizeof(kWantedLevels[0]));
  g_nitro_power_index =
      in->nitro_power_index % (uint32_t)(sizeof(kNitroProfiles) / sizeof(kNitroProfiles[0]));
  g_timescale_index =
      in->timescale_index % (uint32_t)(sizeof(kTimeScales) / sizeof(kTimeScales[0]));
  g_gravity_index =
      in->gravity_index % (uint32_t)(sizeof(kGravityLevels) / sizeof(kGravityLevels[0]));
  g_clock_hour = in->clock_hour % 24u;
  // HUD element flags are restored directly (their toggles flip state); start from the
  // saved bits so the master toggle below shows the intended elements.
  g_hud_speedo_enabled = (in->toggle_mask & GTAV_FEATURE_TOGGLE_HUD_SPEEDO) ? 1 : 0;
  g_hud_coords_enabled = (in->toggle_mask & GTAV_FEATURE_TOGGLE_HUD_COORDS) ? 1 : 0;
  g_hud_fps_enabled = (in->toggle_mask & GTAV_FEATURE_TOGGLE_HUD_FPS) ? 1 : 0;
  g_hud_distance_enabled = (in->toggle_mask & GTAV_FEATURE_TOGGLE_HUD_DISTANCE) ? 1 : 0;
  g_move_rate_index = in->move_rate_index % (uint32_t)(sizeof(kMoveRates) / sizeof(kMoveRates[0]));
  if (in->version >= 3u) {
    g_bodyguard_health_index =
        in->bodyguard_health_index %
        (uint32_t)(sizeof(kBodyguardHealthPresets) / sizeof(kBodyguardHealthPresets[0]));
    g_bodyguard_armor_index =
        in->bodyguard_armor_index %
        (uint32_t)(sizeof(kBodyguardArmorPresets) / sizeof(kBodyguardArmorPresets[0]));
    g_bodyguard_formation_index =
        in->bodyguard_formation_index %
        (uint32_t)(sizeof(kBodyguardFormationPresets) / sizeof(kBodyguardFormationPresets[0]));
    g_cruise_speed_index =
        in->cruise_speed_index % (uint32_t)(sizeof(kCruiseSpeeds) / sizeof(kCruiseSpeeds[0]));
  } else {
    g_bodyguard_health_index = 1u;
    g_bodyguard_armor_index = 1u;
    g_bodyguard_formation_index = 0u;
    g_cruise_speed_index = 2u;
  }
  // v4 field: pre-v4 profiles were memset to 0 by the loader, so they restore as index 0
  // (DEFENSIVE) -- the sensible default. Clamp unconditionally at this trust boundary.
  g_bodyguard_aggression_index =
      in->bodyguard_aggression_index %
      (uint32_t)(sizeof(kBodyguardAggression) / sizeof(kBodyguardAggression[0]));
  // v5 field: same trust-boundary clamp; pre-v5 profiles restore index 0 (CARBINE).
  g_bodyguard_weapon_index = in->bodyguard_weapon_index %
                             (uint32_t)(sizeof(kBodyguardWeapons) / sizeof(kBodyguardWeapons[0]));
  // v6 field: pre-v6 profiles memset this to 0 (LOW), which is weaker than the intended
  // default, so restore HIGH (index 2) for them instead; clamp at this trust boundary.
  const uint32_t accuracy_count =
      (uint32_t)(sizeof(kBodyguardAccuracy) / sizeof(kBodyguardAccuracy[0]));
  g_bodyguard_accuracy_index =
      (in->version >= 6u) ? (in->bodyguard_accuracy_index % accuracy_count) : 2u;
  g_bodyguard_combat_dirty = 1;
  // Menu customisation: the bridge setters clamp the index into range, so a corrupt
  // /data value can never select an out-of-bounds theme/region.
  gtav_native_bridge_set_theme(in->theme_index);
  gtav_native_bridge_set_region(in->region_index);
  // v11: Worker Hz / Toast Time cycler indices. Version-gated like the other late additions so a
  // pre-v11 file (memset-0 -> index 0) keeps the historical toast default (index 2 == 4.5 s)
  // rather than silently dropping to 2.0 s. menu.c clamps + applies these after features_init.
  gtav_native_bridge_set_worker_hz_index((in->version >= 11u) ? in->worker_hz_index : 0u);
  gtav_native_bridge_set_toast_time_index((in->version >= 11u) ? in->toast_time_index : 2u);
  // v12: custom-theme channels. Pre-v12 files have them zeroed by the memset-0 loader, which would
  // be an all-black custom theme; leave the bridge's default-palette seed in place for those.
  if (in->version >= 15u) {
    gtav_native_bridge_set_custom_theme(in->custom_theme);  // all 30 channels
  } else if (in->version >= 12u) {
    // v12-v14 stored only the 9 chrome channels (accent/selection/panel); apply those and keep the
    // default-palette seed for the colour groups added in v15 (else they'd load as black).
    gtav_native_bridge_set_custom_theme_count(in->custom_theme,
                                              GTAV_PROFILE_CUSTOM_THEME_CHANNELS_V12);
  }
  // v13: Reduce Motion + Nav Delay/Speed. Pre-v13 files (memset-0) version-gate to the historical
  // defaults -- full motion + Normal delay/speed (index 1) -- rather than the memset-0 values
  // (which would be index 0 == Short delay / Slow speed). menu.c clamps + applies after init.
  gtav_native_bridge_set_reduce_motion((in->version >= 13u) ? (int)in->reduce_motion : 0);
  gtav_native_bridge_set_nav_delay_index((in->version >= 13u) ? in->nav_delay_index : 1u);
  gtav_native_bridge_set_nav_speed_index((in->version >= 13u) ? in->nav_speed_index : 1u);
  // v14: optional touchpad input. Pre-v14 (memset-0) loads as off, matching the default-off policy.
  gtav_native_bridge_set_touchpad_enabled((in->version >= 14u) ? (int)in->touchpad_enabled : 0);
  // v16: menu panel width. v18 made Wide (index 2) the default: pre-v16 files and pre-v18 files
  // holding the old Normal default (index 1) load as Wide; an explicit Narrow/Wide is kept.
  uint32_t panel_width = 2u;
  if (in->version >= 18u || (in->version >= 16u && in->panel_width_index != 1u))
    panel_width = in->panel_width_index;
  gtav_native_bridge_set_panel_width_index(panel_width);
  // Browser favorites/recents: restore into the bridge (it rebuilds the browsers so the markers
  // and synthetic filter views reflect the loaded lists). Pre-v7 files have these zeroed by the
  // memset-0 loader, so older profiles simply load with empty favorites/recents.
  gtav_native_bridge_set_favorites(in->favorite_vehicles, in->favorite_peds);
  gtav_native_bridge_set_recents(in->recent_vehicles, in->recent_peds);
  // Global Quick pins: restore into the bridge (it rebuilds the Quick menu). Pre-v10 files have
  // these zeroed by the memset-0 loader, so older profiles simply load with no pins.
  gtav_native_bridge_set_quick(in->quick_action, in->quick_param);
  // Wardrobe: load the live editor working set + the saved outfit slots. NOT auto-applied here
  // (this runs at init via disable_all -> import_profile, and dressing the ped needs a valid player
  // ped); the user presses Apply Outfit. The arrays are bounds-safe -- each value is clamped
  // against the live slot's variation count when applied. Pre-v16 files have no saved_outfit_*
  // keys, so the memset-0 loader leaves the slots empty and the single pre-v16 outfit stays in the
  // live editor.
  memcpy(g_wardrobe_drawable, in->wardrobe_drawable, sizeof(g_wardrobe_drawable));
  memcpy(g_wardrobe_texture, in->wardrobe_texture, sizeof(g_wardrobe_texture));
  memcpy(g_saved_outfit_drawable, in->saved_outfit_drawable, sizeof(g_saved_outfit_drawable));
  memcpy(g_saved_outfit_texture, in->saved_outfit_texture, sizeof(g_saved_outfit_texture));
  // Saved vehicle builds: restore so Spawn Saved Vehicle works after a restart. Pre-v16 single
  // vehicle migrates into garage slot 0 (handled in feature_profile.c's key parser).
  memcpy(g_saved_vehicle_model, in->saved_vehicle_model, sizeof(g_saved_vehicle_model));
  memcpy(g_saved_vehicle_mods, in->saved_vehicle_mods, sizeof(g_saved_vehicle_mods));
  // Keybinds: accept a slot's combo only if its mask exactly matches a curated combo AND the
  // stored action matches the slot's fixed feature; anything else (corrupt/hand-edited) falls
  // back to Off. This clamps the /data trust boundary the same way the cycler indices are.
  for (uint32_t i = 0; i < GTAV_KEYBIND_SLOTS; ++i) {
    uint32_t idx = 0u;  // Off
    for (uint32_t c = 1u; c < kKeybindComboCount; ++c) {
      if (kKeybindCombos[c].mask == in->keybind_mask[i] &&
          in->keybind_action[i] == kBindableActions[i].action) {
        idx = c;
        break;
      }
    }
    g_keybind_combo[i] = idx;
  }
  apply_keybinds();

  // Re-activate every saved toggle so live state and the menu's displayed state both match
  // what was saved. Generated from the shared toggle list (feature_toggles.def) so the
  // restore set can never fall out of sync with gtav_features_toggle_mask() -- every bit
  // that can be saved is restored here. The HUD sub-elements carry reactivate = 0: they are
  // already written directly from the saved mask above (re-activating would flip them).
  static const struct {
    uint64_t bit;
    uint32_t action;
    int reactivate;
  } kRestoreToggles[] = {
#define GTAV_TOGGLE(name, state, reactivate, default_on) \
  {GTAV_FEATURE_TOGGLE_##name, GTAV_NATIVE_SHELL_ACTION_TOGGLE_##name, reactivate},
#include "gtavmenu/feature_toggles.def"
  };
  for (uint32_t i = 0; i < (uint32_t)(sizeof(kRestoreToggles) / sizeof(kRestoreToggles[0])); ++i) {
    if (kRestoreToggles[i].reactivate && (in->toggle_mask & kRestoreToggles[i].bit)) {
      gtav_features_activate(kRestoreToggles[i].action);
    }
  }
  g_spawn_preserve_speed = in->version < 17u || in->spawn_preserve_speed != 0;
  g_spawn_replace_previous = in->version < 17u || in->spawn_replace_previous != 0;
  g_spawn_aircraft_in_flight = in->version < 17u || in->spawn_aircraft_in_flight != 0;
  g_population_density_index =
      in->version < 17u ? ((in->toggle_mask & GTAV_FEATURE_TOGGLE_THIN_POPULATION) ? 0u : 1u)
                        : (in->population_density_index < 4u ? in->population_density_index : 1u);
  g_thin_population_enabled = g_population_density_index == 0u;
  gtav_native_bridge_set_speedometer_layout(in->version < 17u ? 0u : in->speedometer_layout);
  gtav_native_bridge_set_language(in->version < 17u ? 0u : in->language_id);
}

extern "C" int gtav_features_profile_save_default(void) {
  GtavFeatureProfile profile;
  gtav_features_export_profile(&profile);
  return gtav_feature_profile_save(GTAV_FEATURE_PROFILE_DEFAULT_PATH, &profile);
}

extern "C" int gtav_features_profile_load_default(void) {
  GtavFeatureProfile profile;
  if (gtav_feature_profile_load(GTAV_FEATURE_PROFILE_DEFAULT_PATH, &profile) != 0) {
    return -1;
  }
  gtav_features_import_profile(&profile);
  return 0;
}
