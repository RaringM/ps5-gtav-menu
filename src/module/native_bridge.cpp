#define GTAV_SHELL_MENU_TABLES 1  // the menu tables of shell_menu_defs.hpp live in this unit
#include "native_bridge_internal.hpp"

// True once worker-thread natives are safe to call. When the context gate is on, that
// means the frame hook has fired in valid script context at least once (calls_with_context
// > 0) -- a monotonic "gameplay has started" latch. Without the frame hook (bare build)
// there is no such signal, so fall back to the legacy "always ready".
static int worker_natives_ready(void) {
#if GTAV_MENU_WORKER_REQUIRE_CONTEXT && defined(GTAV_MENU_ENABLE_FRAME_HOOK) && \
    GTAV_MENU_ENABLE_FRAME_HOOK
  GtavFrameHookProbeSnapshot snap;
  gtav_frame_hook_probe_snapshot(&snap);
  return snap.calls_with_context > 0 ? 1 : 0;
#else
  return 1;
#endif
}

static_assert(sizeof(GtavNativeShellSnapshot) == 112, "GtavNativeShellSnapshot size changed");
static_assert(sizeof(GtavNativeShellState) == GTAV_NATIVE_SHELL_STATE_SIZE,
              "GtavNativeShellState size changed");

extern "C" {
GtavNativeShellState gtav_native_shell_state __attribute__((used, visibility("default"))) = {
    GTAV_NATIVE_SHELL_STATE_MAGIC,
    GTAV_NATIVE_BRIDGE_ABI_VERSION,
    sizeof(GtavNativeShellState),
    {},
};

const char gtav_native_shell_state_marker[] __attribute__((used)) = "GTAV_NATIVE_SHELL_STATE_V1";
}

namespace gtavmenu {
namespace bridge {

#include "native_bridge/browsers.inc"

#include "native_bridge/pages.inc"

static void build_menus() {
  NB_TRACE("bm: enter; vehicle_items...");
  build_browser_filters();
  build_vehicle_items();
  NB_TRACE("bm: vehicle_items done; rebuild_spawner...");
  rebuild_spawner_items();
  build_weapon_picker_items();
  build_emote_picker_items();
  build_skin_picker_items();
  build_ped_spawner_items();
  build_bodyguard_spawner_items();
  build_object_spawner_items();
  rebuild_scenario_picker();
  NB_TRACE("bm: rebuild_spawner done; menus...");

  // Collapse the {title, items, sizeof(items)/sizeof(items[0])} boilerplate. The
  // runtime-built browsers register inside their build_*()/rebuild_*() helpers;
  // SHELL_MENU_VEHICLES holds g_vehicle_items with an explicit used-row count.
#define MENU_DEF(id, title, items) \
  g_menus[id] = {title, items, (uint32_t)(sizeof(items) / sizeof((items)[0]))}
  MENU_DEF(SHELL_MENU_MAIN, "Main", kMainItems);
  MENU_DEF(SHELL_MENU_SETTINGS, "Settings", kSettingsItems);
  MENU_DEF(SHELL_MENU_SPAWN, "Spawn", kSpawnItems);
  MENU_DEF(SHELL_MENU_WORLD_POPULATION, "Population", kWorldPopulationItems);
  MENU_DEF(SHELL_MENU_SELF, "Self", kSelfItems);
  MENU_DEF(SHELL_MENU_SELF_DEFENSE, "Invincibility", kSelfDefenseItems);
  MENU_DEF(SHELL_MENU_SELF_MOVEMENT, "Movement", kSelfMovementItems);
  MENU_DEF(SHELL_MENU_SELF_METERS, "Meters", kSelfMetersItems);
  MENU_DEF(SHELL_MENU_SELF_PRESETS, "Presets", kSelfPresetItems);
  MENU_DEF(SHELL_MENU_SELF_APPEARANCE, "Appearance", kSelfAppearanceItems);
  MENU_DEF(SHELL_MENU_SELF_MONEY, "Money", kSelfMoneyItems);
  MENU_DEF(SHELL_MENU_SELF_WANTED, "Wanted", kSelfWantedItems);
  MENU_DEF(SHELL_MENU_SELF_TELEPORT, "Teleport", kSelfTeleportItems);
  MENU_DEF(SHELL_MENU_SELF_SCENARIOS, "Scenarios", kSelfScenariosItems);
  MENU_DEF(SHELL_MENU_SELF_TELEPORT_CITY, "City Landmarks", kSelfTeleportCityItems);
  MENU_DEF(SHELL_MENU_SELF_TELEPORT_COUNTRY, "North Landmarks", kSelfTeleportCountryItems);
  MENU_DEF(SHELL_MENU_SELF_TELEPORT_AIRFIELDS, "Airfields", kSelfTeleportAirfieldItems);
  g_menus[SHELL_MENU_VEHICLES] = {"Vehicles", g_vehicle_items, kVehicleRootRows};
  MENU_DEF(SHELL_MENU_WEAPONS, "Weapons", kWeaponItems);
  MENU_DEF(SHELL_MENU_VEHICLE_GARAGE, "Garage", kVehicleGarageItems);
  MENU_DEF(SHELL_MENU_VEHICLE_SPAWN_OPTIONS, "Spawn Options", kVehicleSpawnOptionsItems);
  MENU_DEF(SHELL_MENU_VEHICLE_HANDLING, "Handling", kVehicleHandlingItems);
  MENU_DEF(SHELL_MENU_VEHICLE_CUSTOMS, "LS Customs", kVehicleCustomsItems);
  MENU_DEF(SHELL_MENU_LSC_PERFORMANCE, "Performance", kLscPerformanceItems);
  MENU_DEF(SHELL_MENU_LSC_PAINT, "Paint & Color", kLscPaintItems);
  MENU_DEF(SHELL_MENU_LSC_COSMETICS, "Cosmetics", kLscCosmeticsItems);
  MENU_DEF(SHELL_MENU_LSC_BODYWORK, "Bodywork", kLscBodyworkItems);
  MENU_DEF(SHELL_MENU_LSC_PLATES, "Plates & Livery", kLscPlatesItems);
  MENU_DEF(SHELL_MENU_WEAPON_FX, "Combat Effects", kWeaponFxItems);
  MENU_DEF(SHELL_MENU_WEAPON_ATTACH, "Attachments", kWeaponAttachItems);
  MENU_DEF(SHELL_MENU_WEAPON_ATTACH_SLOTS, "Quick Slots (retail)", kWeaponAttachSlotItems);
  MENU_DEF(SHELL_MENU_WORLD, "World", kWorldItems);
  MENU_DEF(SHELL_MENU_WORLD_ENVIRONMENT, "Environment", kWorldEnvironmentItems);
  MENU_DEF(SHELL_MENU_HUD, "HUD", kHudItems);
  MENU_DEF(SHELL_MENU_RUNTIME, "Runtime", kRuntimeItems);
  MENU_DEF(SHELL_MENU_MENU_SETTINGS, "Menu Settings", kMenuSettingsItems);
  MENU_DEF(SHELL_MENU_KEYBINDS, "Keybinds", kKeybindsItems);
  MENU_DEF(SHELL_MENU_CONTROLS, "Controls", kControlsItems);
  MENU_DEF(SHELL_MENU_THEME_EDITOR, "Theme Editor", kThemeEditorItems);
  MENU_DEF(SHELL_MENU_THEME_EDITOR_MORE, "More Colours", kThemeEditorMoreItems);
  MENU_DEF(SHELL_MENU_EFFECTS, "Effects", kEffectsItems);
  MENU_DEF(SHELL_MENU_PED_CONTROL, "Ped Control", kPedControlItems);
  MENU_DEF(SHELL_MENU_SPAWNED_ENTITIES, "Spawned Entities", kSpawnedEntitiesItems);
  MENU_DEF(SHELL_MENU_OBJECT_PLACEMENT, "Placement", kObjectPlacementItems);
  build_custom_pack_items();
  MENU_DEF(SHELL_MENU_COMPANIONS, "Companions", kCompanionItems);
  MENU_DEF(SHELL_MENU_MINIGAMES, "Minigames", kMinigamesItems);
  MENU_DEF(SHELL_MENU_AUTOPILOT, "Autopilot", kAutopilotItems);
  MENU_DEF(SHELL_MENU_VEHICLE_CONTROLS, "Vehicle Controls", kVehicleControlsItems);
  MENU_DEF(SHELL_MENU_WARDROBE, "Wardrobe", kWardrobeItems);
  MENU_DEF(SHELL_MENU_WORLD_SPECTACLE, "Spectacle", kWorldSpectacleItems);
  MENU_DEF(SHELL_MENU_FREE_CAM, "Free Camera", kFreeCamItems);
#undef MENU_DEF
  // Built last: Find + Quick copy rows from the source menus above, so those must exist first.
  build_find_items();
  build_quick_items();
}

GtavNativeAddressTable g_table;
GtavNativeShellSnapshot g_snapshot;
static uint64_t g_feature_toggle_mask;
// Display values for SHELL_ROW_LIST cyclers (weather, time, ...), pushed from the
// features module via gtav_native_bridge_set_list_value() -- the same push pattern
// as g_feature_toggle_mask. Kept here so the renderer stays self-contained.
struct ShellListValue {
  uint32_t action;
  char value[24];
  // Pick-then-apply rows (GTAV_LIST_KIND_CHOICE): the value last applied, and whether a Left/Right
  // step has staged a different one since. The renderer marks the row pending ("*") while
  // `staging` is set and `value` differs from `applied`.
  char applied[24];
  uint8_t staging;
  // Net Left/Right steps since the pick started (Right +1, Left -1). Leaving the row replays the
  // opposite steps through the feature layer so the staged index returns to the applied one.
  int32_t steps;
};
// Capacity must be >= the number of distinct list cyclers ever pushed via
// set_list_value(): everything in push_list_values() (menu.c) -- weather/time/wanted/
// nitro/move/clock/timescale/gravity/paint x2/tint/neon/tyre-smoke (14), the 17 per-slot
// LS Customs mod pickers, the 8 LSC-expansion cyclers, weapon damage, cash, 4 keybinds,
// timecycle, animpostfx, 6 bodyguard cyclers, 4 object-placement cyclers, 3 autopilot
// cyclers -- plus the init-only theme/region/worker-hz/toast-time rows (~65 total). Past
// capacity, set_list_value() silently drops writes (rows read "..."), so keep headroom.
static ShellListValue g_list_values[112];
// Latches the first time gtav_native_bridge_set_list_value() runs out of slots and drops a
// write. A health signal, not an error: a correct build keeps this 0 (the array is sized with
// headroom over the distinct cycler count), so a 1 means a cycler was added past capacity and is
// silently rendering "..." instead of its value. Surfaced via
// gtav_native_bridge_list_values_saturated(); tests/runtime/test_native_bridge_list_capacity.py
// asserts the real menu never trips it.
static int g_list_values_saturated;
// The row holding an unapplied pick (GTAV_LIST_KIND_CHOICE): its action and where it sits. When the
// cursor leaves it (another row, another menu, Back, menu closed) the pick is reverted, see
// gtav_native_bridge_take_staged_revert. NONE = no pick open.
static uint32_t g_staged_action = GTAV_NATIVE_SHELL_ACTION_NONE;
static uint32_t g_staged_menu;
static uint32_t g_staged_index;
static uint32_t g_last_action_param;
static uint64_t g_last_frame_tick;
uint32_t g_current_menu;
uint32_t g_selected_by_menu[SHELL_MENU_COUNT];
static uint32_t g_scroll_by_menu[SHELL_MENU_COUNT];
uint32_t g_menu_stack[kShellMaxMenuDepth];
uint32_t g_menu_depth;
// Motion polish: the selection highlight glides toward the target row instead of
// jumping, and the panel fades/slides in when first shown. The glide is TICK-ANCHORED
// (eased from g_sel_anim_from to g_sel_anim_target over a fixed number of WORKER ticks
// starting at g_sel_anim_start_tick) so its speed depends only on worker_hz, not on
// render_interval -- the old per-render relaxation sped up whenever the render cadence
// did. g_sel_anim_y caches the last displayed (fractional) row; g_sel_anim_menu tracks
// which menu it belongs to so entering a submenu snaps instead of sweeping.
// g_menu_visible_since is the worker tick the panel last became visible (0->1), keyed
// for the open fade.
float g_sel_anim_y;
float g_sel_anim_from;
float g_sel_anim_target;
uint64_t g_sel_anim_start_tick;
uint32_t g_sel_anim_menu = 0xffffffffu;
// (Reduce Motion state g_reduce_motion lives with the other persisted view indices near the top of
// this file, so its extern "C" accessors can reach it; the draw-path animation helpers read it.)
// Motion feedback: the worker tick at which the last activation / value-change happened. The draw
// path decays a brief flash from these so input is visibly acknowledged (a press/flip feels
// responsive instead of waiting on the toast). 0 = no pending flash. Pure tick math, over-render
// safe; if never set they have zero visual effect.
uint64_t g_activate_flash_tick;
uint64_t g_value_flash_tick;
uint64_t g_menu_visible_since;
static int g_has_table;
static int g_reported_mode;
static int g_seen_frame_tick;
static uint32_t g_canary_flags;
static uint32_t g_canary_interval;
static uint32_t g_canary_max_frames;
static uint32_t g_canary_drawn_frames;
uint32_t g_worker_text_overlay_draws;
static uint32_t g_canary_timer_reads;
static uint32_t g_last_game_timer;
uint64_t g_draw_rect_call_override;
static int g_reported_canary;
int g_reported_worker_text_overlay;
static int g_reported_timer_canary;
#if GTAV_MENU_PHASE_DRAW_LIST
// Worker-owned only while one immutable generation is being assembled. Draw helpers emit into this
// slot instead of invoking rendering natives; the phase callback sees it only after publication.
GtavMenuDrawList* g_phase_draw_builder;
int g_phase_draw_build_failed;
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
static char g_phase_draw_preview_dict[GTAV_MENU_DRAW_SPRITE_DICT_CAPACITY];
#endif
#endif
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
// Model name of the vehicle under the cursor (for the status breadcrumb + placeholder caption),
// "" when not hovering a spawn row. Plus the vehicle's verified preview-registry entry, or NULL
// when it has no mapping -- in which case the render path shows a placeholder and NEVER draws a
// guessed model/model sprite (the white-card bug). Both resolved from the catalogs on hover-change
// and read on the worker thread only.
char g_preview_model[24];
const GtavVehiclePreviewEntry* g_preview_entry;
#endif

const ShellMenu* shell_menu(uint32_t menu_id) {
  if (menu_id >= SHELL_MENU_COUNT) {
    menu_id = SHELL_MENU_MAIN;
  }
  return &g_menus[menu_id];
}

uint32_t shell_item_count() {
  return shell_menu(g_current_menu)->item_count;
}

uint32_t shell_window_start() {
  uint32_t count;
  uint32_t start;

  if (g_current_menu >= SHELL_MENU_COUNT) return 0;
  count = shell_item_count();
  if (count <= kShellVisibleRows) return 0;
  start = g_scroll_by_menu[g_current_menu];
  if (start > count - kShellVisibleRows) {
    start = count - kShellVisibleRows;
  }
  return start;
}

[[maybe_unused]] uint32_t shell_visible_count() {
  const uint32_t count = shell_item_count();
  const uint32_t start = shell_window_start();
  const uint32_t remaining = start < count ? count - start : 0;
  return remaining < kShellVisibleRows ? remaining : kShellVisibleRows;
}

static void ensure_selection_visible() {
  uint32_t count;
  uint32_t selected;
  uint32_t start;

  if (g_current_menu >= SHELL_MENU_COUNT) return;
  count = shell_item_count();
  if (count <= kShellVisibleRows) {
    g_scroll_by_menu[g_current_menu] = 0;
    return;
  }
  selected = g_selected_by_menu[g_current_menu];
  start = g_scroll_by_menu[g_current_menu];
  if (start > count - kShellVisibleRows) {
    start = count - kShellVisibleRows;
  }
  if (selected < start) {
    start = selected;
  } else if (selected >= start + kShellVisibleRows) {
    start = selected - kShellVisibleRows + 1u;
  }
  g_scroll_by_menu[g_current_menu] = start;
}

static void clamp_current_selection() {
  uint32_t count = shell_item_count();
  if (!count) {
    g_snapshot.selected_index = 0;
    return;
  }
  if (g_current_menu >= SHELL_MENU_COUNT) {
    g_current_menu = SHELL_MENU_MAIN;
  }
  if (g_selected_by_menu[g_current_menu] >= count) {
    g_selected_by_menu[g_current_menu] = 0;
  }
  ensure_selection_visible();
  g_snapshot.selected_index = g_selected_by_menu[g_current_menu];
}

const ShellItem* selected_item() {
  const ShellMenu* menu = shell_menu(g_current_menu);
  clamp_current_selection();
  if (!menu->item_count) return NULL;
  return &menu->items[g_snapshot.selected_index];
}

// Short call-site spellings shared with features.cpp (native_invoke.hpp).
using gtavmenu::invoke_return;
using gtavmenu::invoke_void;

int text_native_ready() {
  return g_has_table && g_table.begin_text_command_display_text &&
         g_table.add_text_component_substring_player_name &&
         g_table.end_text_command_display_text && g_table.set_text_scale &&
         g_table.set_text_colour && g_table.set_text_font;
}

[[maybe_unused]] void draw_native_text_line(const char* text, float x, float y,
                                            const NativeTextStyle& style) {
  if (!text || !text[0] || !text_native_ready()) return;
  text = localized(text);

#if GTAV_MENU_PHASE_DRAW_LIST
  if (g_phase_draw_builder &&
      gtav_menu_draw_list_add_text(g_phase_draw_builder, text, x, y, style.scale_x, style.scale_y,
                                   style.font, style.r, style.g, style.b, style.a, style.centre,
                                   style.wrap_start, style.wrap_end, style.justification,
                                   style.drop_shadow, style.outline) != 0)
    g_phase_draw_build_failed = 1;
  // A phase-list build has exactly one rectangle/text native producer: the verified callback.
  // Outside an active worker publication, fail closed instead of falling back off-phase.
  return;
#endif

  invoke_void(g_table.set_text_font, style.font);
  invoke_void(g_table.set_text_scale, style.scale_x, style.scale_y);
  invoke_void(g_table.set_text_colour, style.r, style.g, style.b, style.a);
  if (style.drop_shadow && g_table.set_text_drop_shadow) {
    invoke_void(g_table.set_text_drop_shadow);
  }
  if (style.outline && g_table.set_text_outline) {
    invoke_void(g_table.set_text_outline);
  }
  if (g_table.set_text_centre) {
    invoke_void(g_table.set_text_centre, style.centre);
  }
  // Always set justification per line so each one resets it (this native shares the
  // engine justify state with SET_TEXT_CENTRE). GTA's enum is 0=CENTRE, 1=LEFT,
  // 2=RIGHT -- our style uses 0 for left and 2 for right, so map 0 -> 1 (engine left).
  if (g_table.set_text_justification) {
    const int engine_just = (style.justification == 2) ? 2 : 1;
    invoke_void(g_table.set_text_justification, engine_just);
  }
  if (g_table.set_text_wrap) {
    invoke_void(g_table.set_text_wrap, style.wrap_start, style.wrap_end);
  }
  invoke_void(g_table.begin_text_command_display_text, "STRING");
  invoke_void(g_table.add_text_component_substring_player_name, text);
  invoke_void(g_table.end_text_command_display_text, x, y);
}

// Legibility shadow. When the engine's SET_TEXT_DROP_SHADOW native is baked into the live build
// (make/flags.mk), use it: one text pass instead of two, which halves this element's native-call
// volume on the over-render budget AND looks crisper than the hand-rolled copy. When it is NOT
// resolved (bare worker build, or an address miss), fall back to the manual two-pass: draw a
// near-black copy a hair down/right, then the real glyphs on top. The caller passes a style whose
// alpha is already faded, so either path inherits the same fade.
[[maybe_unused]] void draw_native_text_shadowed(const char* text, float x, float y,
                                                const NativeTextStyle& style) {
  if (g_table.set_text_drop_shadow) {
    NativeTextStyle s = style;
    s.drop_shadow = 1;  // engine shadow; outline (if requested in the style) is applied too
    draw_native_text_line(text, x, y, s);
    return;
  }
  const float off = 0.0015f;
  NativeTextStyle sh = style;
  sh.r = 0;
  sh.g = 0;
  sh.b = 0;
  sh.a = (style.a * 3) / 5;  // ~60% of the glyph alpha
  sh.drop_shadow = 0;
  if (sh.justification == 2) {
    sh.wrap_start += off;
    sh.wrap_end += off;
  }
  draw_native_text_line(text, x + off, y + off, sh);
  draw_native_text_line(text, x, y, style);
}

static uint32_t bridge_flags() {
  uint32_t flags = 0;
  if (!g_has_table) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_NO_NATIVE_TABLE;
    return flags;
  }
  if (g_table.get_frame_count) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_FRAME_READY;
  }
  if ((g_table.is_control_pressed && g_table.is_control_just_pressed) ||
      (g_table.is_disabled_control_pressed && g_table.is_disabled_control_just_pressed)) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_INPUT_READY;
  }
  if (g_table.draw_rect && g_table.begin_text_command_display_text &&
      g_table.add_text_component_substring_player_name && g_table.end_text_command_display_text) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_DRAW_READY;
  }
  if (text_native_ready()) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_TEXT_READY;
  }
#if GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY
  if (text_native_ready()) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_TEXT_OVERLAY_READY;
  }
#endif
  if ((g_canary_flags & GTAV_NATIVE_CANARY_DRAW_RECT) && g_table.draw_rect) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_DRAW_CANARY_READY;
  }
  if (g_table.get_game_timer) {
    flags |= GTAV_NATIVE_BRIDGE_FLAG_TIMER_READY;
  }
  return flags;
}

const char* selected_label() {
  const ShellItem* item = selected_item();
  return item ? item->label : "";
}

int shell_item_is_unavailable(const ShellItem* item);

[[maybe_unused]] static int shell_toggle_is_on(const ShellItem* item) {
  if (!item) return 0;
  // Telemetry lives in the snapshot rather than the feature mask; every other toggle reads
  // its bit straight from the pushed mask. The bit cases are generated from the shared
  // toggle list so they cannot fall out of sync with gtav_features_toggle_mask().
  if (item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_TELEMETRY) {
    return g_snapshot.telemetry_enabled ? 1 : 0;
  }
  // Custom Packs: an installed pack's selection, captured when the page was built.
  if (item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_ACTIVE) {
    return item->param < GTAV_PACK_TOGGLE_ROWS && g_pack_toggle_on[item->param] ? 1 : 0;
  }
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_PRESERVE_SPEED ||
      item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_REPLACE_PREVIOUS ||
      item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_SPAWN_AIRCRAFT_IN_FLIGHT ||
      item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_MAINTAIN_CROWD) {
    return gtav_features_setting_enabled(item->action);
  }
#endif
  switch (item->action) {
#define GTAV_TOGGLE(name, state, reactivate, default_on) \
  case GTAV_NATIVE_SHELL_ACTION_TOGGLE_##name:           \
    return (g_feature_toggle_mask & GTAV_FEATURE_TOGGLE_##name) ? 1 : 0;
#include "gtavmenu/feature_toggles.def"
    default:
      return 0;
  }
}

// List row behaviour, from the single-source table include/gtavmenu/list_kinds.def.
extern "C" uint32_t gtav_native_bridge_list_kind(uint32_t action) {
  switch (action) {
#define GTAV_LIST_KIND(suffix, kind)      \
  case GTAV_NATIVE_SHELL_ACTION_##suffix: \
    return GTAV_LIST_KIND_##kind;
#include "gtavmenu/list_kinds.def"
#undef GTAV_LIST_KIND
    default:
      return GTAV_LIST_KIND_CHOICE;
  }
}

static ShellListValue* list_value_slot(uint32_t action) {
  for (size_t i = 0; i < sizeof(g_list_values) / sizeof(g_list_values[0]); ++i) {
    if (g_list_values[i].action == action) return &g_list_values[i];
  }
  return nullptr;
}

// 1 while a pick-then-apply row shows a staged value that has not been applied yet.
[[maybe_unused]] int shell_list_pending(uint32_t action) {
  const ShellListValue* slot = list_value_slot(action);
  return slot && slot->staging && strcmp(slot->value, slot->applied) != 0;
}

// Current pushed display value for a SHELL_ROW_LIST row (e.g. "EXTRASUNNY").
static const char* shell_list_value(uint32_t action) {
  if (action == GTAV_NATIVE_SHELL_ACTION_NONE) return "";
  // The browser "Category" selectors are owned here (they re-filter the rows below them), not
  // pushed from the feature layer like weather/time.
  if (const BrowserFilter* f = browser_filter(action)) return f->names[*f->index % f->count];
  for (size_t i = 0; i < sizeof(g_list_values) / sizeof(g_list_values[0]); ++i) {
    if (g_list_values[i].action == action) return g_list_values[i].value;
  }
  return "";
}

[[maybe_unused]] const char* selected_value_label(const ShellItem* item) {
  if (!item) return "";
  if (item->type == SHELL_ROW_TOGGLE) {
    return shell_toggle_is_on(item) ? "ON" : "OFF";
  }
  // Pure info / placeholder rows (the Controls reference page, numeric stubs, the empty-Quick
  // hint) carry no value -- a "LOCK" badge on them reads as an error. Genuinely locked rows
  // (hook-gated actions, locked lists) still fall through to "LOCK" below.
  if (item->type == SHELL_ROW_DISABLED || item->type == SHELL_ROW_NUMERIC_PLACEHOLDER) {
    return "";
  }
  if (shell_item_is_unavailable(item)) {
    return "LOCK";
  }
  if (item->type == SHELL_ROW_LIST) {
    // Theme Editor channels show their live 0-255 value (computed, not a g_list_values slot, so
    // one CYCLE_CUSTOM_COLOR action drives every channel row via its param).
    if (item->action == GTAV_NATIVE_SHELL_ACTION_CYCLE_CUSTOM_COLOR) {
      static char buf[8];
      const uint8_t* c = custom_color_channel(item->param);
      snprintf(buf, sizeof(buf), "%u", c ? (unsigned)*c : 0u);
      return buf;
    }
    const char* v = shell_list_value(item->action);
    return v[0] ? v : "...";
  }
  if (item->type == SHELL_ROW_SUBMENU) {
    // Item-count badge for submenus large enough to SCROLL (e.g. the vehicle browser reads "815"):
    // shows list size before drilling in, where it actually helps. Small menus that fit on one
    // screen keep the clean "OPEN" -- a count there is just noise. draw_menu_row appends " >".
    if (item->submenu < SHELL_MENU_COUNT) {
      const ShellMenu* sub = shell_menu(item->submenu);
      if (sub && sub->item_count > kShellVisibleRows) {
        static char cbuf[8];
        snprintf(cbuf, sizeof(cbuf), "%u", (unsigned)sub->item_count);
        return cbuf;
      }
    }
    return "OPEN";
  }
  if (item->action == GTAV_NATIVE_SHELL_ACTION_STOP) {
    return "STOP";
  }
  if (item->action == GTAV_NATIVE_SHELL_ACTION_HIDE) {
    return "HIDE";
  }
  if (item->type == SHELL_ROW_ACTION) {
    return "ACT";
  }
  return "";
}

static const char* shell_row_type_name(uint32_t type) {
  switch (type) {
    case SHELL_ROW_SUBMENU:
      return "submenu";
    case SHELL_ROW_ACTION:
      return "action";
    case SHELL_ROW_TOGGLE:
      return "toggle";
    case SHELL_ROW_DISABLED:
      return "disabled";
    case SHELL_ROW_NUMERIC_PLACEHOLDER:
      return "numeric";
    case SHELL_ROW_LIST:
      return "list";
    default:
      return "unknown";
  }
}

// 1 while an ACTION or TOGGLE row waits for the frame hook: the live gate unlocks it the moment
// the hook is up (spawn rows, Clear Spawned, Maintain Crowd, ...).
int shell_item_is_hook_gated(const ShellItem* item) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  return item && (item->type == SHELL_ROW_ACTION || item->type == SHELL_ROW_TOGGLE) &&
         gtav_features_action_is_gated(item->action);
#else
  (void)item;
  return 0;
#endif
}

int shell_item_is_target_unavailable(const ShellItem* item) {
#if GTAV_MENU_TARGET_CAPABILITIES
  return item && !gtav_target_action_supported(item->action);
#else
  (void)item;
  return 0;
#endif
}

extern "C" int gtav_native_bridge_action_supported(uint32_t action) {
  return gtav_target_action_supported(action);
}

int shell_item_is_unavailable(const ShellItem* item) {
  if (!item) return 0;
  if (shell_item_is_target_unavailable(item)) return 1;
  // A toggle/list row may name a hard, static prerequisite via unavailable_reason (e.g. "Load the
  // pack in Custom Packs first"); render it LOCKed with that reason until the row clears the
  // field. Rows that only wait for the main-thread hook use the live gate below instead, so they
  // unlock when the hook lands.
  if (item->unavailable_reason &&
      (item->type == SHELL_ROW_TOGGLE || item->type == SHELL_ROW_LIST)) {
    return 1;
  }
  if (shell_item_is_hook_gated(item)) return 1;
  return item->type == SHELL_ROW_DISABLED || item->type == SHELL_ROW_NUMERIC_PLACEHOLDER;
}

static void refresh_strings() {
  const uint32_t flags = bridge_flags();
  const char* mode = (flags & GTAV_NATIVE_BRIDGE_FLAG_DRAW_READY) ? "native-draw" : "manual";
  if (flags & GTAV_NATIVE_BRIDGE_FLAG_NO_NATIVE_TABLE) {
    mode = "manual-no-native-table";
  } else if (flags & GTAV_NATIVE_BRIDGE_FLAG_DRAW_CANARY_READY) {
    mode = "native-draw-canary";
#if GTAV_MENU_PHASE_DRAW_LIST
  } else if (flags & GTAV_NATIVE_BRIDGE_FLAG_TEXT_OVERLAY_READY) {
    mode = "native-phase-draw-list";
#else
#if GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY
  } else if (flags & GTAV_NATIVE_BRIDGE_FLAG_TEXT_OVERLAY_READY) {
    mode = "native-worker-text-menu";
#endif
#endif
  } else if ((g_canary_flags & GTAV_NATIVE_CANARY_GET_GAME_TIMER) && g_table.get_game_timer) {
    mode = "native-timer-canary";
  }
  snprintf(g_snapshot.selected_label, sizeof(g_snapshot.selected_label), "%s", selected_label());
  snprintf(g_snapshot.mode, sizeof(g_snapshot.mode), "%s", mode);
}

// Late binding for a platform that validates the getters on the game thread first (PS4 one-shot
// worker): gtav_native_bridge_init refreshes its snapshot through GET_FRAME_COUNT, which must not
// run on the loader thread that calls init there.
extern "C" void gtav_native_bridge_bind_frame_getters(uint64_t get_frame_count,
                                                      uint64_t get_game_timer) {
  g_table.get_frame_count = get_frame_count;
  g_table.get_game_timer = get_game_timer;
}

static uint64_t resolved_frame_count(uint64_t fallback) {
  if (g_has_table && g_table.get_frame_count) {
    return invoke_return<uint32_t>(g_table.get_frame_count);
  }
  return fallback;
}

static void refresh_snapshot(uint64_t worker_tick, uint64_t frame_tick, int visible) {
  gtav_native_shell_state.magic = GTAV_NATIVE_SHELL_STATE_MAGIC;
  gtav_native_shell_state.abi_version = GTAV_NATIVE_BRIDGE_ABI_VERSION;
  gtav_native_shell_state.struct_size = sizeof(GtavNativeShellState);
  g_snapshot.abi_version = GTAV_NATIVE_BRIDGE_ABI_VERSION;
  g_snapshot.flags = bridge_flags();
  g_snapshot.visible = visible ? 1u : 0u;
  g_snapshot.item_count = shell_item_count();
  g_snapshot.worker_tick = worker_tick;
  g_snapshot.frame_count = resolved_frame_count(frame_tick);
  clamp_current_selection();
  refresh_strings();
  memcpy(&gtav_native_shell_state.snapshot, &g_snapshot, sizeof(g_snapshot));
  __sync_synchronize();
}

// Re-publish the snapshot after a cursor/scroll change, from the current bridge state: refresh
// from the last known worker tick / frame / visibility. The change draws promptly because the
// visible panel re-renders every eligible tick (the over-render lane). The nav + adjust sites
// all repeat this.
void republish_snapshot(void) {
  refresh_snapshot(g_snapshot.worker_tick, g_snapshot.frame_count, (int)g_snapshot.visible);
}

static void refresh_worker_snapshot(uint64_t worker_tick, int visible) {
  uint64_t frame_tick = g_seen_frame_tick ? g_last_frame_tick : worker_tick;
  refresh_snapshot(worker_tick, frame_tick, visible);
}

static void refresh_frame_snapshot(uint64_t frame_tick, int visible) {
  g_last_frame_tick = frame_tick;
  g_seen_frame_tick = 1;
  refresh_snapshot(g_snapshot.worker_tick, frame_tick, visible);
}

static void draw_rect_canary(uint64_t frame_tick, int visible) {
  uint64_t draw_rect_address =
      g_draw_rect_call_override ? g_draw_rect_call_override : g_table.draw_rect;

  if (!visible) return;
  if (!(g_canary_flags & GTAV_NATIVE_CANARY_DRAW_RECT)) return;
  if (!g_has_table || !draw_rect_address) return;
  if (g_canary_max_frames && g_canary_drawn_frames >= g_canary_max_frames) return;
  if (g_canary_interval && (frame_tick % g_canary_interval) != 0) return;

  if (!g_reported_canary) {
    g_reported_canary = 1;
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "native draw canary first frame addr=0x%llx",
                       (unsigned long long)draw_rect_address);
  }

  invoke_void(draw_rect_address, 0.50f, 0.50f, 0.32f, 0.12f, 30, 144, 255, 180);
  ++g_canary_drawn_frames;
}

[[maybe_unused]] void draw_shell_rect(uint64_t draw_rect_address, float x, float y, float w,
                                      float h, int r, int g, int b, int a) {
#if GTAV_MENU_PHASE_DRAW_LIST
  (void)draw_rect_address;
  if (g_phase_draw_builder &&
      gtav_menu_draw_list_add_rect(g_phase_draw_builder, x, y, w, h, r, g, b, a) != 0)
    g_phase_draw_build_failed = 1;
#else
  invoke_void(draw_rect_address, x, y, w, h, r, g, b, a);
#endif
}

[[maybe_unused]] void draw_shell_sprite(uint64_t draw_sprite_address, const char* dict,
                                        const char* texture, float x, float y, float w, float h,
                                        float heading, int r, int g, int b, int a, int p11,
                                        int p12) {
#if GTAV_MENU_PHASE_DRAW_LIST
  (void)draw_sprite_address;
  if (!g_phase_draw_builder ||
      gtav_menu_draw_list_add_sprite(g_phase_draw_builder, dict, texture, x, y, w, h, heading, r, g,
                                     b, a, p11, p12) != 0) {
    g_phase_draw_build_failed = 1;
    return;
  }
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
  snprintf(g_phase_draw_preview_dict, sizeof(g_phase_draw_preview_dict), "%s", dict);
#endif
#else
  invoke_void(draw_sprite_address, dict, texture, x, y, w, h, heading, r, g, b, a, p11, p12);
#endif
}

static void get_game_timer_canary(uint64_t worker_tick) {
  uint32_t value;

  if (!(g_canary_flags & GTAV_NATIVE_CANARY_GET_GAME_TIMER)) return;
  if (!g_has_table || !g_table.get_game_timer) return;
  if (g_canary_max_frames && g_canary_timer_reads >= g_canary_max_frames) return;
  if (g_canary_interval && (worker_tick % g_canary_interval) != 0) return;

  if (!g_reported_timer_canary) {
    g_reported_timer_canary = 1;
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "native timer canary first call addr=0x%llx",
                       (unsigned long long)g_table.get_game_timer);
  }

  value = invoke_return<uint32_t>(g_table.get_game_timer);
  g_last_game_timer = value;
  ++g_canary_timer_reads;

  if (g_canary_timer_reads <= 3 || (g_canary_timer_reads % 60u) == 0) {
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "native timer canary read=%u value=%u",
                       g_canary_timer_reads, g_last_game_timer);
  }
}

static void emit_shell_event(const char* message) {
  gtav_status_event(GTAV_MENU_EVENT_NATIVE_SHELL, message);
}

static void emit_unavailable_item(const ShellItem* item) {
  const char* reason = item && item->unavailable_reason ? item->unavailable_reason
                       : shell_item_is_hook_gated(item) ? "Needs main-thread hook"
                                                        : "unavailable";

  // Surface the reason on-screen so pressing a locked (game-thread-gated) row is not a dead
  // button -- it previously only wrote a telemetry line the player never sees. Debounce
  // identical consecutive presses (same action within a short window) so mashing Cross on a
  // locked row does not spam the toast stack.
  {
    static uint32_t s_last_toast_action = 0xffffffffu;
    static uint64_t s_last_toast_tick = 0u;
    const uint32_t action = item ? item->action : 0u;
    const uint64_t now = g_snapshot.worker_tick;
    if (action != s_last_toast_action || (now - s_last_toast_tick) >= GTAV_MENU_TICKS_60(30u)) {
      gtav_native_bridge_push_toast(reason, GTAV_FEATURE_RESULT_UNAVAILABLE);
      s_last_toast_action = action;
      s_last_toast_tick = now;
    }
  }

  if (item && item->action != GTAV_NATIVE_SHELL_ACTION_NONE) {
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL,
                       "feature unavailable item=%s action=%s reason=%s", item->label,
                       gtav_native_bridge_action_name(item->action), reason);
    return;
  }
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell unavailable item=%s type=%s reason=%s",
                     item ? item->label : "", item ? shell_row_type_name(item->type) : "unknown",
                     reason);
}

}  // namespace bridge
}  // namespace gtavmenu

// The C API below reaches the bridge state and helpers unqualified.
using namespace gtavmenu::bridge;

extern "C" void gtav_native_bridge_init(const GtavNativeAddressTable* table) {
  NB_TRACE("nb: enter; memsets...");
  memset(&g_table, 0, sizeof(g_table));
  memset(&g_snapshot, 0, sizeof(g_snapshot));
  memset(g_selected_by_menu, 0, sizeof(g_selected_by_menu));
  memset(g_scroll_by_menu, 0, sizeof(g_scroll_by_menu));
  memset(g_menu_stack, 0, sizeof(g_menu_stack));
  g_last_frame_tick = 0;
  g_current_menu = SHELL_MENU_MAIN;
  g_menu_depth = 0;
  g_has_table = 0;
  g_reported_mode = 0;
  g_seen_frame_tick = 0;
  g_canary_flags = 0;
  g_canary_interval = 0;
  g_canary_max_frames = 0;
  g_canary_drawn_frames = 0;
  g_worker_text_overlay_draws = 0;
  g_canary_timer_reads = 0;
  g_last_game_timer = 0;
  g_draw_rect_call_override = 0;
  g_reported_canary = 0;
  g_reported_worker_text_overlay = 0;
  g_reported_timer_canary = 0;
#if GTAV_MENU_PHASE_DRAW_LIST
  g_phase_draw_builder = nullptr;
  g_phase_draw_build_failed = 0;
#endif
  g_feature_toggle_mask = 0;
  g_vehicle_classes_seen = 0;
  g_last_action_param = 0;
  memset(g_list_values, 0, sizeof(g_list_values));
  NB_TRACE("nb: memsets done; build_menus...");
  build_menus();
  NB_TRACE("nb: build_menus done (spawner_count=%u)", g_spawner_item_count);

  if (table && table->abi_version == GTAV_NATIVE_BRIDGE_ABI_VERSION) {
    memcpy(&g_table, table, sizeof(g_table));
    g_has_table = 1;
  }

  NB_TRACE("nb: pre refresh_snapshot has_table=%d", g_has_table);
  refresh_snapshot(0, 0, 0);
  NB_TRACE("nb: refresh_snapshot done");
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE,
                     "native bridge initialized mode=%s flags=0x%08x", g_snapshot.mode,
                     g_snapshot.flags);
}

extern "C" void gtav_native_bridge_set_canary(uint32_t flags, uint32_t interval,
                                              uint32_t max_frames) {
  g_canary_flags = flags;
  g_canary_interval = interval ? interval : 1u;
  g_canary_max_frames = max_frames;
  g_canary_drawn_frames = 0;
  g_worker_text_overlay_draws = 0;
  g_canary_timer_reads = 0;
  g_last_game_timer = 0;
  g_reported_canary = 0;
  g_reported_worker_text_overlay = 0;
  g_reported_timer_canary = 0;
  refresh_snapshot(g_snapshot.worker_tick, g_snapshot.frame_count, (int)g_snapshot.visible);
  gtav_status_eventf(
      GTAV_MENU_EVENT_NATIVE_BRIDGE,
      "native canary flags=0x%08x interval=%u max_frames=%u draw_rect=0x%llx timer=0x%llx",
      g_canary_flags, g_canary_interval, g_canary_max_frames, (unsigned long long)g_table.draw_rect,
      (unsigned long long)g_table.get_game_timer);
}

extern "C" void gtav_native_bridge_set_draw_rect_call_override(uint64_t address) {
  g_draw_rect_call_override = address;
  refresh_snapshot(g_snapshot.worker_tick, g_snapshot.frame_count, (int)g_snapshot.visible);
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "native draw rect call override=0x%llx",
                     (unsigned long long)g_draw_rect_call_override);
}

extern "C" void gtav_native_bridge_set_visible(int visible) {
  // Stamp the open tick on the 0->1 transition so the panel fades/slides in (g_snapshot.visible
  // still holds the previous state here, before refresh_snapshot below updates it).
  if (visible && !g_snapshot.visible) {
    g_menu_visible_since = g_snapshot.worker_tick;
  }
  refresh_snapshot(g_snapshot.worker_tick, g_snapshot.frame_count, visible);
}

extern "C" uint32_t gtav_native_bridge_poll_input_command(uint64_t worker_tick, int visible) {
  (void)worker_tick;
  (void)visible;
  return GTAV_MENU_COMMAND_NONE;
}

// Menu-navigation input suppression (block GTA from reacting to D-pad/Cross/Circle
// while the panel is open) is done on the game thread in real script context -- see
// suppress_menu_input_controls() in src/module/features/weapon_fx.inc. The old
// worker-thread DISABLE_CONTROL_ACTION lane raced the game's per-frame control read
// and missed the radio/context controls, so it was removed from here.

#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
// On hover-change, resolve the hovered vehicle's model name (for the breadcrumb + placeholder
// caption) from the spawn catalog and its preview-registry entry (dict/texture/caption), if any.
// Then hand the target to the feature layer every tick so the game-thread streamer keeps the
// mapped dict resident (or releases it when there is no mapping / no hover). The O(n) catalog
// scans run only when the hovered hash changes; the per-tick setter call is cheap and drives the
// streamer's keep-alive cadence (the feature layer throttles the actual request).
static void preview_set_hovered_model(uint32_t model_hash) {
  static uint32_t s_last_hash = 0xffffffffu;
  if (model_hash != s_last_hash) {
    s_last_hash = model_hash;
    g_preview_model[0] = '\0';
    g_preview_entry = nullptr;
    if (model_hash) {
      for (uint32_t i = 0; i < gtav_vehicle_catalog_count; ++i) {
        if (gtav_vehicle_catalog[i].model_hash == model_hash) {
          snprintf(g_preview_model, sizeof(g_preview_model), "%s", gtav_vehicle_catalog[i].model);
          break;
        }
      }
      for (uint32_t i = 0; i < gtav_vehicle_preview_catalog_count; ++i) {
        if (gtav_vehicle_preview_catalog[i].model_hash == model_hash) {
          g_preview_entry = &gtav_vehicle_preview_catalog[i];
          break;
        }
      }
    }
  }
  // Mapped vehicle: stream its dict + draw its texture. Unmapped (or no hover): empty dict/texture
  // (no sprite -> placeholder) but keep the model label as the placeholder caption.
  if (g_preview_entry)
    gtav_features_preview_set_target(g_preview_entry->dict, g_preview_entry->texture,
                                     g_preview_entry->caption);
  else
    gtav_features_preview_set_target("", "", g_preview_model);
}
#endif

#if GTAV_MENU_PHASE_DRAW_LIST
// Phase-side consumer shared by the static certification gate and the real interactive renderer.
// It reads only one claimed immutable generation and performs no allocation, blocking, formatting,
// logging, file I/O, gameplay native, or mutable menu-state access.
// Optional per-kind submission counters for host telemetry (the PS4 control block mirrors them).
#ifndef GTAV_MENU_PHASE_DRAW_COUNTERS
#define GTAV_MENU_PHASE_DRAW_COUNTERS 0
#endif
// Legacy (PS4) handlers read a trailing zero argument for DRAW_RECT and
// END_TEXT_COMMAND_DISPLAY_TEXT that the Enhanced call sites omit; the slot is zero either way, but
// pass it explicitly there.
#ifndef GTAV_MENU_NATIVE_LEGACY_TRAILING_ARGS
#define GTAV_MENU_NATIVE_LEGACY_TRAILING_ARGS 0
#endif
#if GTAV_MENU_PHASE_DRAW_COUNTERS
static uint64_t g_phase_draw_counts[4];  // rects, texts, sprites, lists
extern "C" void gtav_native_bridge_phase_draw_counts(uint64_t* rects, uint64_t* texts,
                                                     uint64_t* sprites, uint64_t* lists) {
  if (rects) *rects = __atomic_load_n(&g_phase_draw_counts[0], __ATOMIC_RELAXED);
  if (texts) *texts = __atomic_load_n(&g_phase_draw_counts[1], __ATOMIC_RELAXED);
  if (sprites) *sprites = __atomic_load_n(&g_phase_draw_counts[2], __ATOMIC_RELAXED);
  if (lists) *lists = __atomic_load_n(&g_phase_draw_counts[3], __ATOMIC_RELAXED);
}
#define GTAV_PHASE_DRAW_COUNT(kind) (++g_phase_draw_counts[(kind)])
#else
#define GTAV_PHASE_DRAW_COUNT(kind) ((void)0)
#endif

static int consume_phase_draw_list(void) {
  if (render_is_parked() || !g_has_table || !g_table.draw_rect || !text_native_ready()) return 0;
  const GtavMenuDrawList* list = gtav_menu_draw_list_acquire();
  if (!list) return 0;
  // Refuse the whole generation before issuing its first native if a command has no available
  // submission primitive. Partial menu frames are worse than reusing the last valid frame.
  for (uint32_t i = 0; i < list->count; ++i) {
    const uint32_t kind = list->commands[i].kind;
    if (kind != GTAV_MENU_DRAW_RECT && kind != GTAV_MENU_DRAW_TEXT &&
        kind != GTAV_MENU_DRAW_SPRITE) {
      gtav_menu_draw_list_release(list);
      return 0;
    }
    if (kind == GTAV_MENU_DRAW_SPRITE && !g_table.draw_sprite) {
      gtav_menu_draw_list_release(list);
      return 0;
    }
  }
  for (uint32_t i = 0; i < list->count; ++i) {
    const GtavMenuDrawCommand* command = &list->commands[i];
    if (command->kind == GTAV_MENU_DRAW_RECT) {
      const GtavMenuDrawRect* r = &command->payload.rect;
#if GTAV_MENU_NATIVE_LEGACY_TRAILING_ARGS
      invoke_void(g_table.draw_rect, r->x, r->y, r->width, r->height, r->r, r->g, r->b, r->a, 0);
#else
      invoke_void(g_table.draw_rect, r->x, r->y, r->width, r->height, r->r, r->g, r->b, r->a);
#endif
      GTAV_PHASE_DRAW_COUNT(0);
    } else if (command->kind == GTAV_MENU_DRAW_TEXT) {
      const GtavMenuDrawText* t = &command->payload.text;
      invoke_void(g_table.set_text_font, t->font);
      invoke_void(g_table.set_text_scale, t->scale_x, t->scale_y);
      invoke_void(g_table.set_text_colour, t->r, t->g, t->b, t->a);
      if (t->drop_shadow && g_table.set_text_drop_shadow) invoke_void(g_table.set_text_drop_shadow);
      if (t->outline && g_table.set_text_outline) invoke_void(g_table.set_text_outline);
      invoke_void(g_table.set_text_centre, t->centre);
      invoke_void(g_table.set_text_justification, t->justification == 2 ? 2 : 1);
      invoke_void(g_table.set_text_wrap, t->wrap_start, t->wrap_end);
      invoke_void(g_table.begin_text_command_display_text, "STRING");
      invoke_void(g_table.add_text_component_substring_player_name, t->text);
#if GTAV_MENU_NATIVE_LEGACY_TRAILING_ARGS
      invoke_void(g_table.end_text_command_display_text, t->x, t->y, 0);
#else
      invoke_void(g_table.end_text_command_display_text, t->x, t->y);
#endif
      GTAV_PHASE_DRAW_COUNT(1);
    } else if (command->kind == GTAV_MENU_DRAW_SPRITE) {
      const GtavMenuDrawSprite* s = &command->payload.sprite;
      invoke_void(g_table.draw_sprite, s->dict, s->texture, s->x, s->y, s->width, s->height,
                  s->heading, s->r, s->g, s->b, s->a, s->p11, s->p12);
      GTAV_PHASE_DRAW_COUNT(2);
    }
  }
  GTAV_PHASE_DRAW_COUNT(3);
  gtav_menu_draw_list_release(list);
#if GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM && GTAV_MENU_ENABLE_NATIVE_FEATURES
  (void)gtav_features_instructional_phase_draw();
#endif
  return 1;
}
#endif

extern "C" void gtav_native_bridge_worker_tick(uint64_t worker_tick, int visible) {
  g_last_worker_tick = worker_tick;  // base for toast expiry + motion-feedback flash decay
  if (menu_is_custom_pack(g_current_menu) && (worker_tick % GTAV_MENU_TICKS_60(30u)) == 0u) {
    build_custom_pack_items();
    clamp_current_selection();
    republish_snapshot();
  }
  // The browsers' "Custom" rows follow the pack load (rows unlock once the packs are loaded), in
  // the Custom view and in "All" while the active packs declare rows of that kind.
  if ((worker_tick % GTAV_MENU_TICKS_60(30u)) == 0u) {
    const int ped_custom =
        g_ped_category_index == kPedFilterCustom ||
        (g_ped_category_index == 0u &&
         (g_current_menu == SHELL_MENU_PED_SPAWNER || g_current_menu == SHELL_MENU_SKIN_PICKER ||
          g_current_menu == SHELL_MENU_BODYGUARD_SPAWNER) &&
         pack_row_count(GTAV_NATIVE_SHELL_ACTION_SPAWN_PED) > 0);
    int rebuilt = 1;
    if (g_current_menu == SHELL_MENU_VEHICLE_SPAWNER &&
        (g_spawner_class_index == kVehFilterCustom ||
         (g_spawner_class_index == 0u &&
          pack_row_count(GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE) > 0)))
      rebuild_spawner_items();
    else if (g_current_menu == SHELL_MENU_OBJECT_SPAWNER &&
             (g_object_category_index == kObjectFilterCustom ||
              (g_object_category_index == 0u &&
               pack_row_count(GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT) > 0)))
      build_object_spawner_items();
    else if (g_current_menu == SHELL_MENU_WEAPON_PICKER)
      build_weapon_picker_items();
    else if (ped_custom && g_current_menu == SHELL_MENU_PED_SPAWNER)
      build_ped_spawner_items();
    else if (ped_custom && g_current_menu == SHELL_MENU_SKIN_PICKER)
      build_skin_picker_items();
    else if (ped_custom && g_current_menu == SHELL_MENU_BODYGUARD_SPAWNER)
      build_bodyguard_spawner_items();
    else
      rebuilt = 0;
    if (rebuilt) {
      clamp_current_selection();
      republish_snapshot();
    }
  }
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (!g_vehicle_classes_seen && gtav_features_vehicle_classes_ready()) {
    g_vehicle_classes_seen = 1;
    rebuild_spawner_items();
  }
#endif
  refresh_worker_snapshot(worker_tick, visible);  // string/status only -- no natives
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  // Wardrobe full-player camera: engaged only while the Wardrobe submenu is open AND the menu is
  // actually rendering (not parked). Set BEFORE the park-return below so it clears to 0 when the
  // renderer parks for teardown/suspend, letting the game-thread driver tear the scripted cam down.
  gtav_features_set_wardrobe_cam_active(visible && !render_is_parked() &&
                                        g_current_menu == SHELL_MENU_WARDROBE);
#endif
  // Teardown/suspend park: stand down all draw/getter natives so the GPU graphics pipe can go
  // idle for the OS app-suspend handshake (a force-close that finds the worker still drawing trips
  // the SYSTEM_SUSPEND_BLOCK_TIMEOUT crash). The snapshot above already ran, so status stays live
  // and shows the parked state. Reversible: quit_guard unparks if the game thread comes back.
  if (render_is_parked()) {
    return;
  }
  // Until SP gameplay is live (the frame hook has fired in script context), worker-thread
  // natives crash the load. Skip ALL native work until then; the snapshot above keeps
  // status/commands responsive meanwhile. No-op (always ready) unless the gate is built in.
  if (!worker_natives_ready()) {
    return;
  }
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  // Warm the highlighted vehicle's model on the worker while the user browses, so the
  // streamer has it resident before they confirm the spawn. Pass 0 when the cursor is
  // not on a spawn row (the class cycler, another menu, or the panel hidden) so the
  // previously-warmed model is released and scrolling does not pin every model.
  {
    uint32_t hovered_vehicle_model = 0;
    if (visible) {
      const ShellItem* item = selected_item();
      if (item && item->action == GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE) {
        hovered_vehicle_model = item->param;
      }
    }
    gtav_features_preload_highlighted_vehicle(hovered_vehicle_model);
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
    // Same highlighted-vehicle signal drives the image preview: resolve its model name and keep
    // the website-thumbnail texture dict streamed (released when the cursor leaves spawn rows).
    preview_set_hovered_model(hovered_vehicle_model);
#endif
  }
#endif
  if (!g_reported_mode) {
    g_reported_mode = 1;
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "native shell mode=%s item=%s",
                       g_snapshot.mode, g_snapshot.selected_label);
  }
#if GTAV_MENU_PHASE_DRAW_LIST
  // Render interval now controls immutable snapshot publication cadence. The phase callback keeps
  // resubmitting the last complete generation on intervening frames; publishing an empty list on a
  // skipped worker tick would reintroduce visible blank frames.
  if (g_render_interval <= 1u || (worker_tick % g_render_interval) == 0u) {
    g_phase_draw_builder = gtav_menu_draw_list_begin(worker_tick);
    g_phase_draw_build_failed = 0;
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
    g_phase_draw_preview_dict[0] = '\0';
#endif
  }
#endif
  get_game_timer_canary(worker_tick);
  worker_text_overlay(worker_tick, visible);
#if GTAV_MENU_ENABLE_HUD
  // The HUD overlay is independent of the menu panel: it draws whether or not the
  // shell is visible (self-guards on the HUD master toggle + text natives).
  render_hud_overlay(worker_tick);
#endif
  // Zombie Outbreak survival HUD: visibility-independent like the info HUD; self-guards on the
  // active-minigame gate + text natives, so it is a no-op unless the survival mode is running.
  render_zombie_hud(worker_tick);
  // Toasts are likewise visibility-independent so a confirmation shows even after the
  // panel auto-hides; self-guards on the toast build gate + text natives.
  render_toasts(worker_tick);
  // Debug overlay: independent of the menu panel and its own toggle; lets the diagnostics
  // stay on screen with the menu closed (e.g. watching the weapon-fx counters while firing).
  render_debug_overlay(worker_tick);
  // Interactive object-placement HUD: visibility-independent (the menu is hidden during move
  // mode); self-guards on the move-mode gate + text natives, so it is a no-op otherwise.
  render_object_move_overlay(worker_tick);
  // Free Camera HUD: same visibility-independent pattern; no-op unless the free cam is flying.
  render_free_cam_overlay(worker_tick);
#if GTAV_MENU_ENABLE_CUSTOM_PACKS && GTAV_MENU_PHASE_DRAW_LIST
  const int custom_card_drawn = render_custom_texture_card();
#endif
#if GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM && GTAV_MENU_ENABLE_NATIVE_FEATURES
  // Feed GTA's native instructional-button Scaleform: an active menu-hiding mode (object move /
  // free cam) wins, else the focused menu row when the panel is open, else nothing. Drives the bar
  // even while the menu is hidden -- the inverse of the worker fallback bar, which only draws
  // menu-open.
  publish_active_instructional_bar(visible);
#endif
#if GTAV_MENU_PHASE_DRAW_LIST
  if (g_phase_draw_builder) {
    GtavMenuDrawList* completed = g_phase_draw_builder;
    g_phase_draw_builder = nullptr;
    if (g_phase_draw_build_failed) completed->flags |= GTAV_MENU_DRAW_LIST_OVERFLOW;
    const int publish_rc = gtav_menu_draw_list_publish(completed);
#if GTAV_MENU_ENABLE_CUSTOM_PACKS
    if (publish_rc == 0)
      gtav_features_custom_card_published(completed->generation, custom_card_drawn);
#endif
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
    gtav_features_preview_phase_published(completed->generation, publish_rc == 0 && completed->count
                                                                     ? g_phase_draw_preview_dict
                                                                     : "");
#else
    (void)publish_rc;
#endif
  }
#endif
}

extern "C" void gtav_native_bridge_frame_tick(uint64_t frame_tick, int visible) {
  refresh_frame_snapshot(frame_tick, visible);
  // Parked for teardown/suspend: skip the game-thread draw canary too. (When parked the .text
  // frame hook is normally un-hooked already, so this is belt-and-suspenders against a late fire.)
  if (render_is_parked()) return;
  draw_rect_canary(frame_tick, visible);
}

extern "C" int gtav_native_bridge_phase_tick(uint64_t epoch, int visible) {
#if GTAV_RENDER_PHASE_INTERCEPT && GTAV_MENU_PHASE_DRAW_LIST
  (void)epoch;
  (void)visible;  // Visibility and independent overlays are already encoded in the list.
  return consume_phase_draw_list();
#else
  (void)epoch;
  (void)visible;
  return 0;
#endif
}

extern "C" void gtav_native_bridge_tick(uint64_t worker_tick, int visible) {
  gtav_native_bridge_worker_tick(worker_tick, visible);
}

#include "native_bridge/navigation.inc"

extern "C" uint32_t gtav_native_bridge_last_action_param(void) {
  return g_last_action_param;
}

extern "C" void gtav_native_bridge_set_feature_toggles(uint64_t mask) {
  g_feature_toggle_mask = mask;
  refresh_snapshot(g_snapshot.worker_tick, g_snapshot.frame_count, (int)g_snapshot.visible);
}

// Browser favorites/recents persistence bridge (see native_bridge.h). The buffers are the
// profile's fixed-capacity arrays; sizes are single-sourced from feature_profile.h so a memcpy
// is exact. set_* rebuilds the browsers so imported lists show their "* " markers immediately.
extern "C" void gtav_native_bridge_get_favorites(uint32_t* veh, uint32_t* ped) {
  if (veh) memcpy(veh, g_fav_vehicles, sizeof(g_fav_vehicles));
  if (ped) memcpy(ped, g_fav_peds, sizeof(g_fav_peds));
}

extern "C" void gtav_native_bridge_set_favorites(const uint32_t* veh, const uint32_t* ped) {
  if (veh) memcpy(g_fav_vehicles, veh, sizeof(g_fav_vehicles));
  if (ped) memcpy(g_fav_peds, ped, sizeof(g_fav_peds));
  rebuild_spawner_items();
  rebuild_ped_pickers();
}

extern "C" void gtav_native_bridge_get_recents(uint32_t* veh, uint32_t* ped) {
  if (veh) memcpy(veh, g_recent_vehicles, sizeof(g_recent_vehicles));
  if (ped) memcpy(ped, g_recent_peds, sizeof(g_recent_peds));
}

extern "C" void gtav_native_bridge_set_recents(const uint32_t* veh, const uint32_t* ped) {
  if (veh) memcpy(g_recent_vehicles, veh, sizeof(g_recent_vehicles));
  if (ped) memcpy(g_recent_peds, ped, sizeof(g_recent_peds));
}

// Global Quick pins persistence bridge (see native_bridge.h). Buffers are the profile's
// fixed-capacity parallel arrays; sizes are single-sourced from feature_profile.h. set_* rebuilds
// the Quick menu so an imported pin list shows immediately.
extern "C" void gtav_native_bridge_get_quick(uint32_t* action, uint32_t* param) {
  if (action) memcpy(action, g_quick_action, sizeof(g_quick_action));
  if (param) memcpy(param, g_quick_param, sizeof(g_quick_param));
}

extern "C" void gtav_native_bridge_set_quick(const uint32_t* action, const uint32_t* param) {
  if (action) memcpy(g_quick_action, action, sizeof(g_quick_action));
  if (param) memcpy(g_quick_param, param, sizeof(g_quick_param));
  build_quick_items();
}

// Push the current display value for a SHELL_ROW_LIST cycler (e.g. weather/time),
// from the features module. Mirrors gtav_native_bridge_set_feature_toggles.
extern "C" void gtav_native_bridge_set_list_value(uint32_t action, const char* value) {
  if (action == GTAV_NATIVE_SHELL_ACTION_NONE) return;
  const char* v = value ? value : "";
  const size_t n = sizeof(g_list_values) / sizeof(g_list_values[0]);
  for (size_t i = 0; i < n; ++i) {
    ShellListValue* slot = &g_list_values[i];
    if (slot->action == action) {
      const int changed = strcmp(slot->value, v) != 0;
      snprintf(slot->value, sizeof(slot->value), "%s", v);
      // Outside a staged pick the pushed value IS the applied one; inside it, stepping back to the
      // applied value ends the pick.
      if (!slot->staging || strcmp(slot->value, slot->applied) == 0) {
        slot->staging = 0;
        slot->steps = 0;
        if (action == g_staged_action) g_staged_action = GTAV_NATIVE_SHELL_ACTION_NONE;
        snprintf(slot->applied, sizeof(slot->applied), "%s", v);
      }
      // Manage Packs "Uninstall: <id> < n/m >": the worker names the target in the row label, so a
      // new position (a step, or the list after an uninstall) rebuilds the page at once.
      if (changed && action == GTAV_NATIVE_SHELL_ACTION_UNINSTALL_PACK &&
          menu_is_custom_pack(g_current_menu)) {
        build_custom_pack_items();
        clamp_current_selection();
        republish_snapshot();
      }
      return;
    }
  }
  for (size_t i = 0; i < n; ++i) {
    ShellListValue* slot = &g_list_values[i];
    if (slot->action == GTAV_NATIVE_SHELL_ACTION_NONE) {
      slot->action = action;
      snprintf(slot->value, sizeof(slot->value), "%s", v);
      snprintf(slot->applied, sizeof(slot->applied), "%s", v);
      slot->staging = 0;
      slot->steps = 0;
      return;
    }
  }
  // Out of slots: every entry holds a different action. The write is dropped (this row will
  // render "..."), so latch + log the shortfall once instead of failing silently.
  if (!g_list_values_saturated) {
    g_list_values_saturated = 1;
    NB_TRACE("list-value store saturated (%u slots); cycler %u dropped -- raise g_list_values",
             (unsigned)n, action);
  }
}

#if GTAV_MENU_ENABLE_NATIVE_FEATURES
static void sync_feature_list_value(uint32_t action) {
  const char* value = gtav_features_value_label(action);
  if (value && value[0]) gtav_native_bridge_set_list_value(action, value);
  if (action == GTAV_NATIVE_SHELL_ACTION_CYCLE_SPEEDOMETER_LAYOUT) {
    gtav_native_bridge_set_list_value(
        action, gtav_native_bridge_speedometer_layout() ? "Compact" : "Classic");
  } else if (action == GTAV_NATIVE_SHELL_ACTION_CYCLE_LANGUAGE) {
    gtav_native_bridge_set_list_value(action, gtav_locale_display_name(gtav_locale_id()));
  }
}
#endif

extern "C" void gtav_native_bridge_sync_feature_action_state(uint32_t action) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  gtav_native_bridge_set_feature_toggles(gtav_features_toggle_mask());
  sync_feature_list_value(action);
#else
  (void)action;
#endif
}

extern "C" void gtav_native_bridge_sync_feature_state(void) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  gtav_native_bridge_set_feature_toggles(gtav_features_toggle_mask());
  for (uint32_t action = 3; action < GTAV_NATIVE_SHELL_ACTION_COUNT; ++action) {
    sync_feature_list_value(action);
  }
#endif
}

extern "C" void gtav_native_bridge_push_feature_toast(void) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  GtavFeatureState state;
  gtav_features_snapshot(&state);
  if (state.last_result != GTAV_FEATURE_RESULT_NONE) {
    gtav_native_bridge_push_toast(localized(state.last_message), state.last_result);
  }
#endif
}

// An unapplied pick is dropped when the cursor leaves its row: another row or menu, Back, or the
// menu closing. Returns 1 (and forgets the pick) once the selected row is no longer the staged one;
// the caller then replays `steps` single steps of `param` (2 = prev, 1 = next) through the feature
// layer, which walks the staged index back to the applied value. Worker thread only.
extern "C" int gtav_native_bridge_take_staged_revert(uint32_t* action, uint32_t* param,
                                                     uint32_t* steps) {
  if (g_staged_action == GTAV_NATIVE_SHELL_ACTION_NONE) return 0;
  ShellListValue* slot = list_value_slot(g_staged_action);
  if (!slot || !slot->staging || slot->steps == 0) {
    if (slot) slot->staging = 0;
    g_staged_action = GTAV_NATIVE_SHELL_ACTION_NONE;
    return 0;
  }
  if (g_snapshot.visible && g_current_menu == g_staged_menu && g_current_menu < SHELL_MENU_COUNT) {
    const ShellMenu* menu = shell_menu(g_current_menu);
    const uint32_t sel = g_selected_by_menu[g_current_menu];
    if (sel == g_staged_index && sel < menu->item_count &&
        menu->items[sel].action == g_staged_action)
      return 0;  // still on the row: keep the pick
  }
  const int32_t net = slot->steps;
  if (action) *action = g_staged_action;
  if (param) *param = net > 0 ? 2u : 1u;
  if (steps) *steps = (uint32_t)(net > 0 ? net : -net);
  slot->staging = 0;
  slot->steps = 0;
  g_staged_action = GTAV_NATIVE_SHELL_ACTION_NONE;
  return 1;
}

// Diagnostic accessors for the list-value store. Capacity is the compile-time slot count;
// saturated() latches if set_list_value() ever dropped a write (see g_list_values_saturated).
extern "C" uint32_t gtav_native_bridge_list_values_capacity(void) {
  return (uint32_t)(sizeof(g_list_values) / sizeof(g_list_values[0]));
}
extern "C" int gtav_native_bridge_list_values_saturated(void) {
  return g_list_values_saturated;
}

extern "C" uint32_t gtav_native_bridge_toggle_telemetry(void) {
  g_snapshot.telemetry_enabled = !g_snapshot.telemetry_enabled;
  gtav_log_set_level(g_snapshot.telemetry_enabled ? GTAV_LOG_DEBUG : GTAV_LOG_INFO);
  g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_TOGGLE_TELEMETRY;
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell direct action=%s enabled=%u",
                     gtav_native_bridge_action_name(GTAV_NATIVE_SHELL_ACTION_TOGGLE_TELEMETRY),
                     g_snapshot.telemetry_enabled);
  return GTAV_NATIVE_SHELL_ACTION_TOGGLE_TELEMETRY;
}

extern "C" uint32_t gtav_native_bridge_back_action(void) {
  if (g_menu_depth > 0) {
    // Persist the custom palette once, when leaving the Theme Editor (the per-step adjusts don't
    // save, to avoid thrashing profile.cfg during a held colour ramp).
    const int leaving_theme_editor = (g_current_menu == SHELL_MENU_THEME_EDITOR ||
                                      g_current_menu == SHELL_MENU_THEME_EDITOR_MORE);
    g_current_menu = g_menu_stack[--g_menu_depth];
    sync_ped_picker(g_current_menu);
    g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
    if (leaving_theme_editor) gtav_features_profile_save_default();
#else
    (void)leaving_theme_editor;
#endif
    republish_snapshot();
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell back submenu=%s item=%s",
                       shell_menu(g_current_menu)->label, g_snapshot.selected_label);
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }

  g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_HIDE;
  republish_snapshot();
  emit_shell_event("shell back action=hide");
  return GTAV_NATIVE_SHELL_ACTION_HIDE;
}

extern "C" void gtav_native_bridge_back(void) {
  (void)gtav_native_bridge_back_action();
}

// Collapse straight to the root menu (Circle held past the hold threshold). Pops every level at
// once instead of one Circle tap per level. Preserves the Theme-Editor save side-effect that a
// single Back performs when leaving that screen, so a held collapse out of the editor still
// persists the palette. No-op when already at the root.
extern "C" uint32_t gtav_native_bridge_back_to_root(void) {
  if (g_menu_depth == 0u) {
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }
  const int leaving_theme_editor =
      (g_current_menu == SHELL_MENU_THEME_EDITOR || g_current_menu == SHELL_MENU_THEME_EDITOR_MORE);
  g_menu_depth = 0u;
  g_current_menu = g_menu_stack[0];
  if (g_current_menu >= SHELL_MENU_COUNT) g_current_menu = SHELL_MENU_MAIN;
  sync_ped_picker(g_current_menu);
  g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (leaving_theme_editor) gtav_features_profile_save_default();
#else
  (void)leaving_theme_editor;
#endif
  clamp_current_selection();
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell back-root submenu=%s item=%s",
                     shell_menu(g_current_menu)->label, g_snapshot.selected_label);
  return GTAV_NATIVE_SHELL_ACTION_NONE;
}

extern "C" void gtav_native_bridge_snapshot(GtavNativeShellSnapshot* out) {
  if (!out) return;
  refresh_snapshot(g_snapshot.worker_tick, g_snapshot.frame_count, (int)g_snapshot.visible);
  memcpy(out, &g_snapshot, sizeof(*out));
}

extern "C" const char* gtav_native_bridge_action_name(uint32_t action) {
  // Generated from the shared action-name list so the bridge and the feature layer can
  // never disagree (see include/gtavmenu/feature_actions.def). The per-slot mod pickers
  // are a contiguous range indexed by (action - MOD_SLOT_FIRST).
  if (action >= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST &&
      action <= GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_LAST) {
    static const char* const kModNames[] = {
#define GTAV_MOD_SLOT_NAME(suffix, id, name) name,
#include "gtavmenu/feature_actions.def"
    };
    return kModNames[action - GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST];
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
