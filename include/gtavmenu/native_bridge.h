#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GTAV_NATIVE_BRIDGE_ABI_VERSION 1u
#define GTAV_NATIVE_SHELL_LABEL_LEN 32u
#define GTAV_NATIVE_SHELL_MODE_LEN 32u
#define GTAV_NATIVE_SHELL_STATE_MAGIC 0x4C45485356415447ull
#define GTAV_NATIVE_SHELL_STATE_SIZE 128u

enum {
  GTAV_NATIVE_BRIDGE_FLAG_NO_NATIVE_TABLE = 1u << 0,
  GTAV_NATIVE_BRIDGE_FLAG_FRAME_READY = 1u << 1,
  GTAV_NATIVE_BRIDGE_FLAG_INPUT_READY = 1u << 2,
  GTAV_NATIVE_BRIDGE_FLAG_DRAW_READY = 1u << 3,
  GTAV_NATIVE_BRIDGE_FLAG_DRAW_CANARY_READY = 1u << 4,
  GTAV_NATIVE_BRIDGE_FLAG_TIMER_READY = 1u << 5,
  GTAV_NATIVE_BRIDGE_FLAG_TEXT_READY = 1u << 6,
  GTAV_NATIVE_BRIDGE_FLAG_TEXT_OVERLAY_READY = 1u << 7,
};

// Shell action ids: a STABLE wire + save ABI. These integer values are persisted (saved
// profiles, mailbox / ps5debug commands) and crossed over the C boundary, so they are
// fixed and never renumbered. Each id is written once, on its row in feature_actions.def,
// and this enum is built from those rows. Retired ids stay reserved and are never reused:
// 18, 19 were SET_TIME_NOON / SET_TIME_NIGHT, replaced by CYCLE_TIME (21). The values
// stay retired (never reused) so any old saved state referring to them is inert.
// 251 was PROBE_CUSTOM_MOUNT (retired in-game custom-root probe); reserved, never reuse.
// 252 was MOUNT_CUSTOM_DEVICE (retired P1 gtavmenu:/ device mount); reserved, never reuse.
// 261-263 were the retired P1 stock-texture admission/inspection/request; reserved, never reuse.
// 264-265 were the retired DLC-route census and effective dlclist capture; reserved, never reuse.
// 268-269 were the retired P1 loose stream-entry and read probes; reserved, never reuse.

// Sizes GTAV_NATIVE_SHELL_ACTION_COUNT: each row adds a char[id + 1] member, so the union is
// exactly one byte past the highest id, wherever that row sits in feature_actions.def.
union GtavNativeShellActionSpan {
#define GTAV_ACTION_NAME(suffix, id, name) char gtav_action_##suffix[(id) + 1];
#define GTAV_MOD_SLOT_NAME(suffix, id, name) char gtav_action_##suffix[(id) + 1];
#include "gtavmenu/feature_actions.def"
};

enum {
  GTAV_NATIVE_SHELL_ACTION_NONE = 0,
#define GTAV_ACTION_NAME(suffix, id, name) GTAV_NATIVE_SHELL_ACTION_##suffix = (id),
#define GTAV_MOD_SLOT_NAME(suffix, id, name) GTAV_NATIVE_SHELL_ACTION_##suffix = (id),
#include "gtavmenu/feature_actions.def"
  // The mod-slot pickers' contiguous range (see feature_actions.def).
  GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_FIRST = GTAV_NATIVE_SHELL_ACTION_MOD_SPOILER,
  GTAV_NATIVE_SHELL_ACTION_MOD_SLOT_LAST = GTAV_NATIVE_SHELL_ACTION_MOD_HORN,
  // Sentinel: one past the highest action id, for iterating the action space (e.g. the
  // list-value push loop in menu.c). Not a dispatchable action.
  GTAV_NATIVE_SHELL_ACTION_COUNT = (int)sizeof(union GtavNativeShellActionSpan),
};

void gtav_native_bridge_set_speedometer_layout(uint32_t layout);
uint32_t gtav_native_bridge_speedometer_layout(void);
void gtav_native_bridge_set_language(uint32_t id);

enum {
  GTAV_NATIVE_CANARY_DRAW_RECT = 1u << 0,
  GTAV_NATIVE_CANARY_GET_GAME_TIMER = 1u << 1,
};

typedef struct GtavNativeAddressTable {
  uint32_t abi_version;
  uint32_t reserved;
  uint64_t get_frame_count;
  uint64_t is_control_pressed;
  uint64_t is_control_just_pressed;
  uint64_t draw_rect;
  uint64_t begin_text_command_display_text;
  uint64_t add_text_component_substring_player_name;
  uint64_t end_text_command_display_text;
  uint64_t set_text_scale;
  uint64_t set_text_colour;
  uint64_t set_text_font;
  uint64_t set_text_centre;
  uint64_t set_text_wrap;
  uint64_t set_text_justification;
  uint64_t set_text_drop_shadow;
  uint64_t set_text_dropshadow;
  uint64_t set_text_outline;
  uint64_t is_disabled_control_pressed;
  uint64_t is_disabled_control_just_pressed;
  uint64_t is_disabled_control_just_released;
  uint64_t disable_control_action;
  uint64_t set_input_exclusive;
  uint64_t get_game_timer;
  uint64_t draw_sprite;
  uint64_t has_streamed_texture_dict_loaded;
  uint64_t request_streamed_texture_dict;
  uint64_t player_id;
  uint64_t player_ped_id;
  uint64_t set_player_invincible;
  uint64_t set_entity_invincible;
  uint64_t set_entity_health;
  uint64_t set_ped_armour;
  uint64_t set_player_wanted_level;
  uint64_t set_player_wanted_level_now;
} GtavNativeAddressTable;

typedef struct GtavNativeShellSnapshot {
  uint32_t abi_version;
  uint32_t flags;
  uint32_t visible;
  uint32_t selected_index;
  uint32_t item_count;
  uint32_t telemetry_enabled;
  uint32_t last_action;
  uint32_t reserved;
  uint64_t frame_count;
  uint64_t worker_tick;
  char selected_label[GTAV_NATIVE_SHELL_LABEL_LEN];
  char mode[GTAV_NATIVE_SHELL_MODE_LEN];
} GtavNativeShellSnapshot;

typedef struct GtavNativeShellState {
  uint64_t magic;
  uint32_t abi_version;
  uint32_t struct_size;
  GtavNativeShellSnapshot snapshot;
} GtavNativeShellState;

extern GtavNativeShellState gtav_native_shell_state;
extern const char gtav_native_shell_state_marker[];

void gtav_native_bridge_init(const GtavNativeAddressTable* table);
/* 1 when this build's target can run the shell action (target_capabilities.h). */
int gtav_native_bridge_action_supported(uint32_t action);
/* Bind GET_FRAME_COUNT / GET_GAME_TIMER after init (on the thread allowed to call them). */
void gtav_native_bridge_bind_frame_getters(uint64_t get_frame_count, uint64_t get_game_timer);
/* Phase draw-list submissions so far (GTAV_MENU_PHASE_DRAW_COUNTERS builds only). */
void gtav_native_bridge_phase_draw_counts(uint64_t* rects, uint64_t* texts, uint64_t* sprites,
                                          uint64_t* lists);
void gtav_native_bridge_set_canary(uint32_t flags, uint32_t interval, uint32_t max_frames);
void gtav_native_bridge_set_draw_rect_call_override(uint64_t address);
void gtav_native_bridge_set_visible(int visible);
uint32_t gtav_native_bridge_poll_input_command(uint64_t worker_tick, int visible);
void gtav_native_bridge_worker_tick(uint64_t worker_tick, int visible);
// Render park: while parked, the worker tick refreshes its status snapshot but issues NO
// drawing/getter natives, so the menu stops feeding GTA's draw lists. The teardown/suspend guard
// (quit_guard.c) parks the renderer alongside the scePad input path on a force-close / rest-mode
// suspend: a worker that keeps calling DRAW_* keeps the GPU graphics pipe non-idle, which stalls
// the OS app-suspend handshake and trips the SYSTEM_SUSPEND_BLOCK_TIMEOUT crash (0xa0024301).
// Reversible: unpark re-arms rendering if the game thread comes back (e.g. a long load finished).
void gtav_native_bridge_park(void);
void gtav_native_bridge_unpark(void);
int gtav_native_bridge_is_parked(void);
// Runtime-tunable worker text-render cadence (ticks between renders); 0 ignored. Lets us
// sweep the smooth-game vs flicker-free-menu trade-off without a rebuild.
void gtav_native_bridge_set_render_interval(uint32_t interval);
uint32_t gtav_native_bridge_render_interval(void);
// On-screen toast confirmation. result_code: GTAV_FEATURE_RESULT_OK/FAILED/UNAVAILABLE
// (1/2/3) -> green/red/amber; other -> off-white. text is copied into a fixed slot
// (<=79 chars, truncated). No-op when toasts are built out, so the ABI is stable in every
// build. Same worker thread as the renderer; no locking.
void gtav_native_bridge_push_toast(const char* text, uint32_t result_code);
// Toast display duration in worker ticks (clamped 30..1800; out-of-range ignored).
void gtav_native_bridge_set_toast_ticks(uint32_t ticks);
uint32_t gtav_native_bridge_toast_ticks(void);
// Persisted selection index for the Worker Hz / Toast Time cyclers (stored as plain data; the
// choice tables + apply live in menu.c). Round-tripped through the feature profile (v11).
void gtav_native_bridge_set_worker_hz_index(uint32_t index);
uint32_t gtav_native_bridge_worker_hz_index(void);
void gtav_native_bridge_set_toast_time_index(uint32_t index);
uint32_t gtav_native_bridge_toast_time_index(void);
// v13 accessibility/feel tuners (round-tripped through the feature profile). Reduce Motion (0/1) is
// read by the draw path's animation helpers; the Nav Delay / Nav Speed indices are plain data (the
// choice tables + apply, which actuate the pad mapper, live in menu.c).
void gtav_native_bridge_set_reduce_motion(int on);
int gtav_native_bridge_reduce_motion(void);
void gtav_native_bridge_set_nav_delay_index(uint32_t index);
uint32_t gtav_native_bridge_nav_delay_index(void);
void gtav_native_bridge_set_nav_speed_index(uint32_t index);
uint32_t gtav_native_bridge_nav_speed_index(void);
// v14: optional touchpad gesture input (default off). Read by the live pad poll path.
void gtav_native_bridge_set_touchpad_enabled(int on);
int gtav_native_bridge_touchpad_enabled(void);
void gtav_native_bridge_frame_tick(uint64_t frame_tick, int visible);
int gtav_native_bridge_phase_tick(uint64_t epoch, int visible);
void gtav_native_bridge_tick(uint64_t worker_tick, int visible);
void gtav_native_bridge_next(void);
void gtav_native_bridge_prev(void);
// Page the cursor by one visible window (kShellVisibleRows), clamped at the ends with no
// wrap. page(dir<0)=up, dir>=0=down. Reached from the touchpad flick and the mailbox.
void gtav_native_bridge_page(int dir);
void gtav_native_bridge_page_prev(void);
void gtav_native_bridge_page_next(void);
// Page, but roll into the previous/next sibling submenu when already at the list edge on a child
// screen (the "page to the edge, then flip tabs" idiom). dir<0 = prev, dir>=0 = next. The
// PAGE_PREV/PAGE_NEXT command (touchpad flick, mailbox).
void gtav_native_bridge_page_or_sibling(int dir);
// Seek the cursor to the previous/next first-letter boundary in the list (mailbox letter_prev /
// letter_next; no controller button). dir<0 = prev.
void gtav_native_bridge_letter_jump(int dir);
// Jump the cursor to the first / last selectable row of the page (L1 / R1 while the menu is open),
// skipping heading/info rows like next/prev; an all-info page falls back to its first / last row.
void gtav_native_bridge_home(void);
void gtav_native_bridge_end(void);
uint32_t gtav_native_bridge_activate(void);
// D-pad Left/Right: adjust the selected list-row value (returns its action with the
// direction encoded in last_action_param: 2 = left/prev, 1 = right/next) without moving
// the cursor. On a toggle row Left sets OFF and Right sets ON: the row action (param = the row's
// param, like Cross) is returned only when the state has to flip, NONE otherwise. On action and
// submenu rows Left is Back. adjust(dir<0)=left, dir>=0=right.
uint32_t gtav_native_bridge_adjust(int dir);
uint32_t gtav_native_bridge_left(void);
uint32_t gtav_native_bridge_right(void);
// Pin/unpin the selected row to the global Quick menu (or toggle a browser favorite on a spawn/skin
// row). Bound to R3 (right-stick click); also reachable via the "pin" mailbox command.
void gtav_native_bridge_pin_selected(void);
// 1 when the currently-selected row is a value cycler (SHELL_ROW_LIST). The pad layer uses
// this to allow Left/Right auto-repeat only on cyclers -- on other rows Left is a one-shot
// Back, so repeating it would walk the user out of the menu.
int gtav_native_bridge_selected_is_cycler(void);
// 1 when the currently-selected row is a toggle (SHELL_ROW_TOGGLE): its Left/Right Off/On step
// confirms with a toast like Cross does.
int gtav_native_bridge_selected_is_toggle(void);
// Action owned by the selected row, without activating it.
uint32_t gtav_native_bridge_selected_action(void);
/* SHELL_MENU_* id of the menu the cursor is in (host telemetry). */
uint32_t gtav_native_bridge_current_menu(void);
// Parameter of the item that produced the last activate/adjust. Vehicle spawn rows emit
// model joaat hashes; list rows emit direction (2 = left/prev, 1 = right/next).
uint32_t gtav_native_bridge_last_action_param(void);
// Update the menu's display state for a feature toggle bitmask.
void gtav_native_bridge_set_feature_toggles(uint64_t mask);
// Push the current display value for a SHELL_ROW_LIST cycler (e.g. weather/time).
void gtav_native_bridge_set_list_value(uint32_t action, const char* value);
// Synchronize feature-owned display state and publish the latest action result.
void gtav_native_bridge_sync_feature_action_state(uint32_t action);
void gtav_native_bridge_sync_feature_state(void);
void gtav_native_bridge_push_feature_toast(void);
// A pick-then-apply row whose staged value was not applied reverts when the cursor leaves it
// (another row or menu, Back, menu closed). Returns 1 once that happened, with the action, the
// step direction to replay (2 = prev, 1 = next) and the step count that undo the pick; 0 otherwise.
int gtav_native_bridge_take_staged_revert(uint32_t* action, uint32_t* param, uint32_t* steps);
// How a list row behaves (include/gtavmenu/list_kinds.def): CHOICE rows stage on Left/Right and
// apply on Cross; SETTING rows apply on Left/Right and ignore Cross; SETTING_TOAST rows are
// SETTING rows whose step also shows the feature's toast; SETTING_APPLY rows apply on Left/Right
// and Cross applies the shown value again (it can differ from the game's). Unlisted actions read
// as CHOICE.
enum {
  GTAV_LIST_KIND_CHOICE = 0,
  GTAV_LIST_KIND_SETTING = 1,
  GTAV_LIST_KIND_SETTING_TOAST = 2,
  GTAV_LIST_KIND_SETTING_APPLY = 3,
};
uint32_t gtav_native_bridge_list_kind(uint32_t action);
// List-value store diagnostics. capacity() is the compile-time slot count; saturated()
// returns 1 once set_list_value() has had to drop a write (distinct cyclers > capacity) --
// a health signal that should stay 0 in a correctly-sized build.
uint32_t gtav_native_bridge_list_values_capacity(void);
int gtav_native_bridge_list_values_saturated(void);
// Menu customisation: colour theme + draw region (left/right). Setters clamp into range
// (so a value restored from /data is always valid); the render path reads them each
// frame. The *_label getters back the Theme / Draw Side cyclers and the *_count getters
// bound them.
void gtav_native_bridge_set_theme(uint32_t index);
uint32_t gtav_native_bridge_theme(void);
uint32_t gtav_native_bridge_theme_count(void);
const char* gtav_native_bridge_theme_label(uint32_t index);
// In-menu custom-theme editor. 30 RGB channels across 10 colour groups (3 each): 0-8
// accent/selection/panel, 9-29 footer/scrollbar/sel-label/toggle-on/toggle-off/list/locked.
// Stepping a channel selects the Custom slot so the recolour previews live; values clamp 0-255.
// The channels round-trip through the feature profile (v15) via get/set_custom_theme.
#define GTAV_CUSTOM_THEME_CHANNELS 30u
void gtav_native_bridge_adjust_custom_color(uint32_t channel, int dir);
uint32_t gtav_native_bridge_custom_color(uint32_t channel);
void gtav_native_bridge_reset_custom_theme(void);
void gtav_native_bridge_get_custom_theme(uint32_t* channels);  // GTAV_CUSTOM_THEME_CHANNELS values
void gtav_native_bridge_set_custom_theme(const uint32_t* channels);
// Apply only the first `count` channels (the rest keep the seeded default-palette value). Used by
// the profile import to upgrade an older file that stored fewer channels without blacking out the
// groups it never had.
void gtav_native_bridge_set_custom_theme_count(const uint32_t* channels, uint32_t count);
void gtav_native_bridge_set_region(uint32_t index);
uint32_t gtav_native_bridge_region(void);
uint32_t gtav_native_bridge_region_count(void);
const char* gtav_native_bridge_region_label(uint32_t index);
// Menu panel width (Narrow/Normal/Wide). Pure render state, set immediately like the region cycler.
void gtav_native_bridge_set_panel_width_index(uint32_t index);
uint32_t gtav_native_bridge_panel_width_index(void);
uint32_t gtav_native_bridge_panel_width_count(void);
const char* gtav_native_bridge_panel_width_label(uint32_t index);
uint32_t gtav_native_bridge_toggle_telemetry(void);

// Browser favorites/recents persistence bridge. The bridge owns the live hash lists (the
// Favorites/Recents filter categories in the vehicle/ped browsers); features.cpp copies them
// in/out of the saved profile like theme/region. The `veh`/`ped` buffers are the profile's
// fixed-capacity arrays (GTAV_FAVORITE_*_MAX / GTAV_RECENT_*_MAX hashes, 0 == empty slot).
void gtav_native_bridge_get_favorites(uint32_t* veh, uint32_t* ped);
void gtav_native_bridge_set_favorites(const uint32_t* veh, const uint32_t* ped);
void gtav_native_bridge_get_recents(uint32_t* veh, uint32_t* ped);
void gtav_native_bridge_set_recents(const uint32_t* veh, const uint32_t* ped);

// Global Quick pins persistence bridge. The bridge owns the live (action, param) pin arrays (the
// top-level Quick menu); features.cpp copies them in/out of the saved profile like the browser
// favorites. The `action`/`param` buffers are the profile's GTAV_QUICK_PINS_MAX arrays (action
// 0 == empty slot).
void gtav_native_bridge_get_quick(uint32_t* action, uint32_t* param);
void gtav_native_bridge_set_quick(const uint32_t* action, const uint32_t* param);

// Return the shell action produced by back navigation, without performing it.
uint32_t gtav_native_bridge_back_action(void);
void gtav_native_bridge_back(void);
// Collapse straight to the root menu (Circle held past the hold threshold). Pops every level in
// one gesture; no-op at the root. Returns GTAV_NATIVE_SHELL_ACTION_NONE.
uint32_t gtav_native_bridge_back_to_root(void);
void gtav_native_bridge_snapshot(GtavNativeShellSnapshot* out);
const char* gtav_native_bridge_action_name(uint32_t action);

#ifdef __cplusplus
}
#endif
