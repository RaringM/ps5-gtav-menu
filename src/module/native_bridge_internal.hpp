// What the render bridge's three translation units share: native_bridge.cpp (the menu model: the
// tree, selection and navigation, list values, the snapshot and the C API that drives them),
// native_bridge_render.cpp (drawing: rows, bars, overlays, the HUD and toasts) and
// native_bridge_settings.cpp (the render park flag, the view settings, the themes and their C API).
// The build configuration and the shell menu types come first; then the state and functions one
// unit uses from another, grouped by the unit that defines them.
#pragma once

// Tag this translation unit's GTAV_LOG*/NB_TRACE lines as the native subsystem. Must precede
// the first include, since features.h pulls in log.h (which else defaults the category).
#define GTAV_LOG_DEFAULT_CATEGORY GTAV_LOG_CAT_NATIVE

#include "gtavmenu/native_bridge.h"

#include "gtavmenu/abi.h"
#include "gtavmenu/command_mailbox.h"
#include "gtavmenu/custom_assets.h"
#include "gtavmenu/custom_pack_runtime.h"
#include "gtavmenu/feature_catalog.h"
#include "gtavmenu/feature_profile.h"
#include "gtavmenu/features.h"
#include "gtavmenu/frame_hook.h"
#include "gtavmenu/localization.h"
#include "gtavmenu/log.h"
#include "gtavmenu/menu_draw_list.h"
#include "gtavmenu/status.h"

#include "gtavmenu/menu_timing.h"
#include "gtavmenu/native_invoke.hpp"
#include "gtavmenu/target_capabilities.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Every worker row of the Custom Packs pages (gtav_features_pack_menu): the load row, a header per
// active pack, every spawn, map and place row of the merged set, the installed-list row, every
// installed pack (GTAV_PACK_TOGGLE_ROWS, custom_pack_select.inc GTAV_PACK_INSTALLED_MAX), the
// uninstall row and the revert-overrides row. The browsers' "Custom" rows read the spawn rows
// from the same buffer.
#define GTAV_PACK_TOGGLE_ROWS 128u
#define GTAV_PACK_WORKER_ROWS                                                                 \
  (1u + GTAV_CUSTOM_PACK_ACTIVE_MAX + GTAV_CUSTOM_PACK_SPAWN_CAP + GTAV_CUSTOM_PACK_MAP_CAP + \
   GTAV_CUSTOM_PACK_PLACE_CAP + 1u + GTAV_PACK_TOGGLE_ROWS + 2u)

static inline const char* localized(const char* text) {
  if (!text) return "";
  return gtav_locale_translate(text);
}

// Breadcrumb trace into the worker log ring at DEBUG, so it surfaces only when Telemetry
// raises the threshold. Cheap when below threshold: gtav_vlogf drops it before formatting.
#define NB_TRACE(...) GTAV_LOGD(__VA_ARGS__)

#ifndef GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY
#define GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY 0
#endif

#ifndef GTAV_MENU_WORKER_TEXT_OVERLAY_INTERVAL
#define GTAV_MENU_WORKER_TEXT_OVERLAY_INTERVAL 1
#endif

#ifndef GTAV_MENU_ENABLE_HUD
#define GTAV_MENU_ENABLE_HUD 1
#endif

// Vehicle-spawner image preview (default off; GTAV_MENU_ENABLE_VEHICLE_PREVIEW=1). The texture dict
// is streamed on the game thread by the feature layer. Legacy builds draw the highlighted image on
// the worker; phase-list builds copy the sprite command for render-callback submission.
#ifndef GTAV_MENU_ENABLE_VEHICLE_PREVIEW
#define GTAV_MENU_ENABLE_VEHICLE_PREVIEW 0
#endif

// Gate worker-thread native calls (render + getters) on the frame hook having fired
// in valid script context, i.e. single-player gameplay is live. Worker natives are
// unsafe before that: injected before SP finishes loading, the per-tick render/getter
// natives run on the scePad worker with no script context and crash the load
// (hardware-confirmed when the watch lane injected at the landing page). With this on,
// the worker stays render-inert until the hook reports gameplay, so injection timing
// no longer matters. 0 = legacy (render unconditionally once the native table resolves).
#ifndef GTAV_MENU_WORKER_REQUIRE_CONTEXT
#define GTAV_MENU_WORKER_REQUIRE_CONTEXT 0
#endif

#ifndef GTAV_MENU_ENABLE_TOASTS
#define GTAV_MENU_ENABLE_TOASTS 0
#endif

namespace gtavmenu {
namespace bridge {

#include "shell_menu_defs.hpp"

struct NativeTextStyle {
  int font;
  float scale_x;
  float scale_y;
  int r;
  int g;
  int b;
  int a;
  int centre;
  float wrap_start;
  float wrap_end;
  // Appended so the many {12-field} brace initializers below zero-init these (0 =
  // left-justified, no drop shadow, no outline). justification: 0 left, 2 right (pairs with
  // wrap_start/wrap_end as the alignment bounds). drop_shadow: non-zero enables the
  // engine's default text drop shadow for legibility over the game. outline: non-zero enables
  // the engine's text outline (the strongest legibility lever over bright scenes); both are
  // no-ops unless their natives are baked into the live build (see make/flags.mk).
  int justification;
  int drop_shadow;
  // Default member initializer so the existing {…} brace lists (which stop at drop_shadow) stay
  // valid without a -Wmissing-field-initializers warning; outline is opt-in per element.
  int outline = 0;
};

struct MenuTheme {
  char name[12];            // inline (no relocation; see feature_catalog.h)
  uint8_t panel[4];         // main panel fill
  uint8_t accent[4];        // header bar
  uint8_t selection[4];     // selected-row highlight
  uint8_t footer[4];        // footer strip
  uint8_t scroll_thumb[4];  // scrollbar thumb
  uint8_t sel_label[3];     // selected-row label text
  // Semantic value colours. These were inline literals in draw_menu_row; promoting them into the
  // theme lets a palette tune the most readable elements (status text), not just the chrome. The
  // four shipping themes fill these with the original literals so their look is byte-identical;
  // only the High-Contrast theme overrides them. The submenu "OPEN" colour still derives from
  // accent, and the neutral ACT/STOP default + off-white label stay constant for consistency.
  uint8_t toggle_on[3];     // toggle value text when ON
  uint8_t toggle_off[3];    // toggle value text when OFF
  uint8_t value_list[3];    // list "< value >" text
  uint8_t value_locked[3];  // locked / unavailable value text
};

// native_bridge.cpp: the native table, the snapshot, the menu position and the per-menu selection,
// the selection glide and value flash the renderer animates, the worker text overlay's counters,
// the phase draw list being built, and the vehicle preview's model.
extern GtavNativeAddressTable g_table;
extern GtavNativeShellSnapshot g_snapshot;
extern uint32_t g_current_menu;
extern uint32_t g_selected_by_menu[SHELL_MENU_COUNT];
extern uint32_t g_menu_stack[kShellMaxMenuDepth];
extern uint32_t g_menu_depth;
extern uint64_t g_menu_visible_since;
extern float g_sel_anim_y;
extern float g_sel_anim_from;
extern float g_sel_anim_target;
extern uint64_t g_sel_anim_start_tick;
extern uint32_t g_sel_anim_menu;
extern uint64_t g_activate_flash_tick;
extern uint64_t g_value_flash_tick;
extern uint32_t g_worker_text_overlay_draws;
extern int g_reported_worker_text_overlay;
extern uint64_t g_draw_rect_call_override;
#if GTAV_MENU_PHASE_DRAW_LIST
extern GtavMenuDrawList* g_phase_draw_builder;
extern int g_phase_draw_build_failed;
#endif
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
extern char g_preview_model[24];
extern const GtavVehiclePreviewEntry* g_preview_entry;
#endif
// The rows of the current menu, its selection and their values and states.
const ShellMenu* shell_menu(uint32_t menu_id);
uint32_t shell_item_count();
uint32_t shell_window_start();
uint32_t shell_visible_count();
const ShellItem* selected_item();
const char* selected_label();
const char* selected_value_label(const ShellItem* item);
int shell_list_pending(uint32_t action);
int shell_item_is_hook_gated(const ShellItem* item);
int shell_item_is_target_unavailable(const ShellItem* item);
int shell_item_is_unavailable(const ShellItem* item);
// Rebuilding the menus a setting changes, and republishing the snapshot.
void build_quick_items();
void build_find_items();
void republish_snapshot(void);
// The draw primitives: text through the table's text natives, rectangles and sprites into the
// phase draw list or straight to the natives.
int text_native_ready();
void draw_native_text_line(const char* text, float x, float y, const NativeTextStyle& style);
void draw_native_text_shadowed(const char* text, float x, float y, const NativeTextStyle& style);
void draw_shell_rect(uint64_t draw_rect_address, float x, float y, float w, float h, int r, int g,
                     int b, int a);
void draw_shell_sprite(uint64_t draw_sprite_address, const char* dict, const char* texture, float x,
                       float y, float w, float h, float heading, int r, int g, int b, int a,
                       int p11, int p12);

// native_bridge_render.cpp: the worker tick the toasts and the flash decay are timed against, and
// what the worker and phase ticks draw.
extern uint64_t g_last_worker_tick;
void worker_text_overlay(uint64_t worker_tick, int visible);
void publish_active_instructional_bar(int visible);
int render_custom_texture_card(void);
void render_hud_overlay(uint64_t worker_tick);
void render_zombie_hud(uint64_t worker_tick);
void render_debug_overlay(uint64_t worker_tick);
void render_object_move_overlay(uint64_t worker_tick);
void render_free_cam_overlay(uint64_t worker_tick);
void render_toasts(uint64_t worker_tick);

// native_bridge_settings.cpp: the park flag, the render cadence, the view settings the renderer
// reads, and the active theme and panel geometry.
int render_is_parked(void);
extern uint32_t g_render_interval;
extern uint32_t g_toast_ticks;
extern uint32_t g_reduce_motion;
extern uint32_t g_speedometer_layout;
const MenuTheme& active_theme();
uint8_t* custom_color_channel(uint32_t channel);
float menu_panel_text_x();
float menu_panel_width();

}  // namespace bridge
}  // namespace gtavmenu
