// The render bridge's settings: the render park flag the teardown guard drives, the render cadence,
// the persisted view settings (toast time, worker rate, motion, navigation repeat, touchpad), and
// the menu themes, draw region and panel width with their C API. The render path reads them each
// frame (native_bridge_internal.hpp).
#include "native_bridge_internal.hpp"

namespace gtavmenu {
namespace bridge {

// Render park flag. When set, gtav_native_bridge_worker_tick refreshes its status snapshot but
// issues NO drawing/getter natives -- see gtav_native_bridge_park() below. Driven by the
// teardown/suspend guard (quit_guard.c) so a force-close / rest-mode suspend does not find the
// worker still feeding GTA's draw lists (which keeps the GPU non-idle and trips the
// SYSTEM_SUSPEND_BLOCK_TIMEOUT crash). The phase consumer also reads this flag, so accesses must
// remain lock-free and atomic across the worker and callback threads.
static int g_render_parked = 0;
static_assert(__atomic_always_lock_free(sizeof(int), nullptr),
              "render park flag must be lock-free");

int render_is_parked(void) {
  return __atomic_load_n(&g_render_parked, __ATOMIC_ACQUIRE);
}

extern "C" void gtav_native_bridge_park(void) {
  if (__atomic_exchange_n(&g_render_parked, 1, __ATOMIC_ACQ_REL)) return;
  gtav_status_eventf(GTAV_MENU_EVENT_SHUTDOWN, "render PARKED: worker draw stood down (suspend)");
}
extern "C" void gtav_native_bridge_unpark(void) {
  if (!__atomic_exchange_n(&g_render_parked, 0, __ATOMIC_ACQ_REL)) return;
  gtav_status_eventf(GTAV_MENU_EVENT_SHUTDOWN, "render UNPARKED: worker draw re-armed");
}
extern "C" int gtav_native_bridge_is_parked(void) {
  return render_is_parked();
}

// Runtime-tunable render cadence, seeded from the compile-time default. Adjustable
// live via the SET_RENDER_INTERVAL mailbox command so the smooth-vs-flicker sweet
// spot can be found without rebuild/re-inject. 1 = render every worker tick.
uint32_t g_render_interval = (uint32_t)GTAV_MENU_WORKER_TEXT_OVERLAY_INTERVAL;

extern "C" void gtav_native_bridge_set_render_interval(uint32_t interval) {
  if (interval >= 1u && interval <= 240u) g_render_interval = interval;
}
extern "C" uint32_t gtav_native_bridge_render_interval(void) {
  return g_render_interval;
}

// Toast lifetime (the queue is in native_bridge_render.cpp). Default 270 ticks = ~4.5s at the 60 Hz
// worker rate. Tunable live via the Toast Time menu row / SET_TOAST_TICKS mailbox command,
// mirroring g_render_interval. Kept outside the build gate so the setter/getter ABI is stable in
// every build. (Lifetime is counted in worker ticks, so it scales inversely with worker_hz.)
uint32_t g_toast_ticks = GTAV_MENU_TICKS_60(270u);

extern "C" void gtav_native_bridge_set_toast_ticks(uint32_t ticks) {
  if (ticks >= GTAV_MENU_TICKS_60(30u) && ticks <= GTAV_MENU_TICKS_60(1800u)) g_toast_ticks = ticks;
}
extern "C" uint32_t gtav_native_bridge_toast_ticks(void) {
  return g_toast_ticks;
}

// Persisted selection index for the Worker Hz and Toast Time menu cyclers. These used to be
// function-static in menu.c, so a tuned value silently reverted on every re-inject. The bridge
// holds them as plain data (the choice tables + apply live in menu.c, which owns the worker
// period); features.cpp round-trips them through the profile like theme_index/region_index, and
// menu.c reads/writes them from the cyclers and applies them at init. Defaults match the
// historical function-static seeds (60 Hz / 4.5 s).
static uint32_t g_worker_hz_index = 0u;
static uint32_t g_toast_time_index = 2u;
// v13 accessibility/feel tuners. g_reduce_motion (0 = full motion, 1 = reduced) is read directly by
// the draw path's animation helpers; the Nav Delay / Nav Speed indices are plain persisted data
// (the choice tables + apply, which actuate the pad mapper, live in menu.c) -- defaults match the
// historical pad repeat cadence (Normal/Normal).
uint32_t g_reduce_motion = 0u;
static uint32_t g_nav_delay_index = 1u;
static uint32_t g_nav_speed_index = 1u;
// v14: optional touchpad gesture input (swipe to scroll/page, tap/click to select), layered on top
// of the d-pad. Default OFF -- the live touch coordinate range + finger encoding are unverified on
// hardware, so per the safety policy it stays opt-in until calibrated. Read by the live pad poll
// path (pad_input.c) through the accessor below.
static uint32_t g_touchpad_enabled = 0u;

extern "C" void gtav_native_bridge_set_worker_hz_index(uint32_t index) {
  g_worker_hz_index = index;
}
extern "C" uint32_t gtav_native_bridge_worker_hz_index(void) {
  return g_worker_hz_index;
}
extern "C" void gtav_native_bridge_set_toast_time_index(uint32_t index) {
  g_toast_time_index = index;
}
extern "C" uint32_t gtav_native_bridge_toast_time_index(void) {
  return g_toast_time_index;
}
extern "C" void gtav_native_bridge_set_reduce_motion(int on) {
  g_reduce_motion = on ? 1u : 0u;
}
extern "C" int gtav_native_bridge_reduce_motion(void) {
  return (int)g_reduce_motion;
}
extern "C" void gtav_native_bridge_set_nav_delay_index(uint32_t index) {
  g_nav_delay_index = index;
}
extern "C" uint32_t gtav_native_bridge_nav_delay_index(void) {
  return g_nav_delay_index;
}
extern "C" void gtav_native_bridge_set_nav_speed_index(uint32_t index) {
  g_nav_speed_index = index;
}
extern "C" uint32_t gtav_native_bridge_nav_speed_index(void) {
  return g_nav_speed_index;
}
extern "C" void gtav_native_bridge_set_touchpad_enabled(int on) {
  g_touchpad_enabled = on ? 1u : 0u;
}
extern "C" int gtav_native_bridge_touchpad_enabled(void) {
  return (int)g_touchpad_enabled;
}

// Menu colour theme + draw region. Defined at file scope (not in the anon namespace below)
// so the extern "C" customisation accessors after that namespace can reach this state too.
// The chrome/accent colours were inline literals in the draw path; they are now pulled from
// the active theme so the user can recolour the menu. Theme 0 reproduces the original
// "Default Blue" values byte-for-byte, so the out-of-box look is unchanged. Only the chrome +
// accent + selected-label colour vary by theme; the semantic value colours (toggle ON=green /
// OFF=red, locked=red, list=cyan) and the title/default-label text stay constant for
// readability.

// Semantic value colours shared by the four original themes (the exact literals draw_menu_row
// used inline before they were promoted into the theme): toggle ON green, OFF red, list cyan,
// locked red. Kept in named macros so the four themes stay byte-identical and obviously so.
#define GTAV_THEME_VALUE_COLORS {120, 205, 95}, {205, 95, 95}, {120, 210, 240}, {210, 80, 80}
const MenuTheme kThemes[] = {
    {"Blue",
     {12, 14, 20, 220},
     {28, 86, 150, 235},
     {60, 120, 200, 150},
     {20, 40, 66, 225},
     {210, 225, 255, 240},
     {255, 238, 150},
     GTAV_THEME_VALUE_COLORS},
    {"Crimson",
     {20, 12, 14, 220},
     {150, 40, 52, 235},
     {200, 70, 80, 150},
     {66, 22, 28, 225},
     {255, 210, 215, 240},
     {255, 200, 150},
     GTAV_THEME_VALUE_COLORS},
    {"Emerald",
     {12, 20, 14, 220},
     {36, 130, 72, 235},
     {70, 190, 110, 150},
     {22, 60, 38, 225},
     {215, 255, 225, 240},
     {220, 255, 180},
     GTAV_THEME_VALUE_COLORS},
    {"Mono",
     {16, 16, 18, 225},
     {90, 94, 104, 235},
     {130, 134, 144, 150},
     {44, 46, 52, 225},
     {225, 228, 235, 240},
     {240, 240, 245},
     GTAV_THEME_VALUE_COLORS},
    // High-Contrast: a near-opaque black panel, bright amber chrome and white labels for
    // legibility over bright scenes / for low-vision use. Brightened semantic colours too.
    // Demonstrates the now-themeable status colours; the Theme cycler picks it up by count.
    {"Contrast",
     {0, 0, 0, 240},
     {255, 200, 0, 255},
     {255, 200, 0, 170},
     {18, 18, 18, 245},
     {255, 255, 255, 245},
     {255, 255, 255},
     {90, 255, 120},
     {255, 95, 95},
     {120, 235, 255},
     {255, 110, 110}},
    // Colourblind-safe: the stock themes encode toggle ON/OFF as green/red, which deuteran/protan
    // vision cannot separate. This palette swaps the semantic colours to a blue/orange pair (safe
    // across the common types) so ON vs OFF differs by hue AND brightness; the bracketed "[ ON ]"/
    // "[ OFF ]" word and the locked [L] token (draw_menu_row) add shape redundancy on top. Neutral
    // blue chrome.
    {"CB-Safe",
     {12, 14, 20, 224},
     {40, 110, 190, 235},
     {70, 130, 210, 150},
     {20, 38, 62, 225},
     {220, 232, 255, 240},
     {255, 235, 150},
     {90, 165, 240},
     {240, 150, 40},
     {120, 210, 240},
     {240, 150, 40}},
};
#undef GTAV_THEME_VALUE_COLORS
const uint32_t kThemeCount = (uint32_t)(sizeof(kThemes) / sizeof(kThemes[0]));

// Draw region: the whole panel anchors off one x. RIGHT (default) keeps the original 0.75;
// LEFT mirrors it to the screen's left edge. Everything downstream derives from text_x.
enum { GTAV_MENU_REGION_RIGHT = 0, GTAV_MENU_REGION_LEFT = 1 };
const char* const kRegionNames[] = {"Right", "Left"};
const uint32_t kRegionCount = 2u;
const float GTAV_MENU_REGION_LEFT_X = 0.045f;  // left-side panel anchor
const float GTAV_MENU_REGION_RIGHT_X =
    0.64f;  // right-side panel anchor (nudged left so the wider panel keeps its right-edge margin)

uint32_t g_theme_index = 0u;
uint32_t g_region_index = GTAV_MENU_REGION_RIGHT;

// Menu panel width (Narrow/Normal/Wide). Bounded so the right-anchored panel keeps its on-screen
// right margin (widest right edge ~= REGION_RIGHT_X 0.64 + 0.345 < 1.0). Normal (index 1) = 0.305
// reproduces today's look exactly; the default GTAV_MENU_PANEL_W stays as documentation of it.
const float kPanelWidths[] = {0.265f, 0.305f, 0.345f};
const char* const kPanelWidthNames[] = {"Narrow", "Normal", "Wide"};
const uint32_t kPanelWidthCount = 3u;
uint32_t g_panel_width_index = 2u;  // default Wide (on hardware Normal truncated too many rows)
uint32_t g_speedometer_layout;

// Mutable "Custom" theme slot, appended after the const kThemes[] as the synthetic index
// kThemeCount. Seeded from the default (Blue) palette on first use so it starts looking like the
// stock menu; the in-menu Theme Editor (CYCLE_CUSTOM_COLOR rows) edits its accent/selection/panel
// RGB. Only those three chrome colours are user-editable + persisted; the rest stay at the seed.
MenuTheme g_custom_theme;
int g_custom_theme_seeded = 0;
const uint32_t kThemeSelectableCount = kThemeCount + 1u;  // const presets + the one Custom slot

void ensure_custom_theme_seeded() {
  if (!g_custom_theme_seeded) {
    g_custom_theme = kThemes[0];
    g_custom_theme_seeded = 1;
  }
}

[[maybe_unused]] const MenuTheme& active_theme() {
  if (g_theme_index >= kThemeCount) {
    ensure_custom_theme_seeded();
    return g_custom_theme;
  }
  return kThemes[g_theme_index % kThemeCount];
}

// Map a Theme-Editor channel to a writable RGB byte in g_custom_theme. Each group is one MenuTheme
// colour and contributes 3 channels (R,G,B); the editable groups, in channel order, are:
//   0-2 accent, 3-5 selection, 6-8 panel  (the original chrome groups, on the Theme Editor page)
//   9-11 footer, 12-14 scrollbar, 15-17 selected-label, 18-20 toggle-ON, 21-23 toggle-OFF,
//   24-26 list-value, 27-29 locked-value  (the rest, on the "More Colours" sub-page)
// Alphas are never editable so the panel can't be made invisible. comp 0-2 indexes R/G/B (the [4]
// groups carry alpha at [3], left untouched).
uint8_t* custom_color_channel(uint32_t channel) {
  ensure_custom_theme_seeded();
  const uint32_t group = channel / 3u;
  const uint32_t comp = channel % 3u;
  uint8_t* base = nullptr;
  switch (group) {
    case 0u:
      base = g_custom_theme.accent;
      break;
    case 1u:
      base = g_custom_theme.selection;
      break;
    case 2u:
      base = g_custom_theme.panel;
      break;
    case 3u:
      base = g_custom_theme.footer;
      break;
    case 4u:
      base = g_custom_theme.scroll_thumb;
      break;
    case 5u:
      base = g_custom_theme.sel_label;
      break;
    case 6u:
      base = g_custom_theme.toggle_on;
      break;
    case 7u:
      base = g_custom_theme.toggle_off;
      break;
    case 8u:
      base = g_custom_theme.value_list;
      break;
    case 9u:
      base = g_custom_theme.value_locked;
      break;
    default:
      return nullptr;
  }
  return base + comp;
}
[[maybe_unused]] float menu_panel_text_x() {
  return g_region_index == GTAV_MENU_REGION_LEFT ? GTAV_MENU_REGION_LEFT_X
                                                 : GTAV_MENU_REGION_RIGHT_X;
}
[[maybe_unused]] float menu_panel_width() {
  return kPanelWidths[g_panel_width_index % kPanelWidthCount];
}

// Menu customisation: theme + draw-region selectors. State lives above (read by the render path
// each frame); these accessors clamp into range so a value
// restored from /data can never index out of bounds. Pure state writes, thread-agnostic.
extern "C" void gtav_native_bridge_set_theme(uint32_t index) {
  g_theme_index = index % kThemeSelectableCount;  // includes the synthetic Custom slot
}
extern "C" uint32_t gtav_native_bridge_theme(void) {
  return g_theme_index;
}
extern "C" uint32_t gtav_native_bridge_theme_count(void) {
  return kThemeSelectableCount;
}
extern "C" const char* gtav_native_bridge_theme_label(uint32_t index) {
  if (index >= kThemeCount) return "Custom";
  return kThemes[index].name;
}

// Theme Editor accessors. Stepping a channel auto-selects the Custom slot so the recolour previews
// live in the running menu; values clamp 0-255 (step 5). Reset re-seeds the default palette.
extern "C" void gtav_native_bridge_adjust_custom_color(uint32_t channel, int dir) {
  uint8_t* c = custom_color_channel(channel);
  if (!c) return;
  const int step = 5;
  int v = (int)*c + (dir < 0 ? -step : step);
  if (v < 0) v = 0;
  if (v > 255) v = 255;
  *c = (uint8_t)v;
  g_theme_index = kThemeCount;  // editing selects Custom so the change is visible immediately
}
extern "C" uint32_t gtav_native_bridge_custom_color(uint32_t channel) {
  const uint8_t* c = custom_color_channel(channel);
  return c ? (uint32_t)*c : 0u;
}
extern "C" void gtav_native_bridge_reset_custom_theme(void) {
  g_custom_theme = kThemes[0];
  g_custom_theme_seeded = 1;
}
// Profile bridge: the 9 editable channels (accent/selection/panel RGB) as plain 0-255 values.
extern "C" void gtav_native_bridge_get_custom_theme(uint32_t* channels) {
  if (!channels) return;
  for (uint32_t i = 0; i < GTAV_CUSTOM_THEME_CHANNELS; ++i) {
    const uint8_t* c = custom_color_channel(i);
    channels[i] = c ? (uint32_t)*c : 0u;
  }
}
// Apply the first `count` editable channels, leaving the rest at the current (seeded) value. Used
// by the profile import so an older file that only stored the 9 chrome channels keeps the default-
// palette seed for the colour groups it never had (rather than loading them as black).
extern "C" void gtav_native_bridge_set_custom_theme_count(const uint32_t* channels,
                                                          uint32_t count) {
  if (!channels) return;
  ensure_custom_theme_seeded();
  if (count > GTAV_CUSTOM_THEME_CHANNELS) count = GTAV_CUSTOM_THEME_CHANNELS;
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* c = custom_color_channel(i);
    if (c) *c = (uint8_t)(channels[i] & 0xFFu);
  }
}
extern "C" void gtav_native_bridge_set_custom_theme(const uint32_t* channels) {
  gtav_native_bridge_set_custom_theme_count(channels, GTAV_CUSTOM_THEME_CHANNELS);
}
extern "C" void gtav_native_bridge_set_region(uint32_t index) {
  g_region_index = index % kRegionCount;
}
extern "C" uint32_t gtav_native_bridge_region(void) {
  return g_region_index;
}
extern "C" uint32_t gtav_native_bridge_region_count(void) {
  return kRegionCount;
}
extern "C" const char* gtav_native_bridge_region_label(uint32_t index) {
  return kRegionNames[index % kRegionCount];
}
extern "C" void gtav_native_bridge_set_panel_width_index(uint32_t index) {
  g_panel_width_index = index % kPanelWidthCount;
}
extern "C" uint32_t gtav_native_bridge_panel_width_index(void) {
  return g_panel_width_index;
}
extern "C" uint32_t gtav_native_bridge_panel_width_count(void) {
  return kPanelWidthCount;
}
extern "C" const char* gtav_native_bridge_panel_width_label(uint32_t index) {
  return kPanelWidthNames[index % kPanelWidthCount];
}

extern "C" void gtav_native_bridge_set_speedometer_layout(uint32_t layout) {
  g_speedometer_layout = layout % 2u;
}

extern "C" uint32_t gtav_native_bridge_speedometer_layout(void) {
  return g_speedometer_layout;
}

extern "C" void gtav_native_bridge_set_language(uint32_t id) {
  uint32_t selected_action = GTAV_NATIVE_SHELL_ACTION_NONE;
  uint32_t selected_param = 0;
  if (g_current_menu == SHELL_MENU_FIND || g_current_menu == SHELL_MENU_QUICK) {
    const ShellMenu* menu = shell_menu(g_current_menu);
    uint32_t selected = g_selected_by_menu[g_current_menu];
    if (menu && selected < menu->item_count) {
      selected_action = menu->items[selected].action;
      selected_param = menu->items[selected].param;
    }
  }
  gtav_locale_set(id);
  build_find_items();
  build_quick_items();
  if (selected_action != GTAV_NATIVE_SHELL_ACTION_NONE) {
    const ShellMenu* menu = shell_menu(g_current_menu);
    for (uint32_t i = 0; menu && i < menu->item_count; ++i) {
      if (menu->items[i].action == selected_action && menu->items[i].param == selected_param) {
        g_selected_by_menu[g_current_menu] = i;
        break;
      }
    }
  }
  republish_snapshot();
}

}  // namespace bridge
}  // namespace gtavmenu
