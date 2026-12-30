// The render bridge's drawing: the menu panel and rows, the instructional-button bar, the worker
// text overlay, the vehicle preview and texture card, the HUD and debug overlays, and the toast
// queue. It reads the menu model (native_bridge.cpp) and the settings and themes
// (native_bridge_settings.cpp) through native_bridge_internal.hpp.
#include "native_bridge_internal.hpp"

namespace gtavmenu {
namespace bridge {

// Last worker tick seen by the bridge; toast expiry + the motion-feedback flash decay are
// measured against it so a push/event from menu.c lands the same tick the renderer reads. Kept
// outside the toast gate so the (toast-independent) motion feedback can use it in every build.
uint64_t g_last_worker_tick;

// On-screen toast / status-confirmation queue. Each feature action already
// produces a result code + human-readable message; these toasts surface that on
// screen (bottom-centre) so the user sees that a setting took effect or why it
// failed. Drawn with the proven DRAW_RECT + text natives, independent of menu
// visibility (modelled on render_hud_overlay). Toasts are pushed from menu.c on
// the same worker thread that renders them (push happens in
// consume_controller_input/mailbox before gtav_native_bridge_worker_tick in the
// same tick), so no lock or atomics are needed.
#if GTAV_MENU_ENABLE_TOASTS
#define GTAV_TOAST_TEXT_LEN 80u  // matches GTAV_FEATURE_MESSAGE_LEN
#define GTAV_TOAST_SLOTS 4u

struct Toast {
  char text[GTAV_TOAST_TEXT_LEN];  // inline buffer, relocation-free
  uint8_t r, g, b;
  uint64_t birth_tick;  // worker tick the toast was pushed (drives fade ramps)
  uint64_t expire_tick;
  uint16_t repeat;  // identical consecutive pushes coalesced into one pill ("(xN)")
  uint8_t active;
};
static Toast g_toasts[GTAV_TOAST_SLOTS];
static uint32_t g_toast_head;  // ring write cursor (next slot to overwrite)

static void toast_color(uint32_t result_code, uint8_t* r, uint8_t* g, uint8_t* b) {
  switch (result_code) {
    case GTAV_FEATURE_RESULT_OK:
      *r = 90;
      *g = 210;
      *b = 110;
      break;  // green
    case GTAV_FEATURE_RESULT_FAILED:
      *r = 225;
      *g = 70;
      *b = 70;
      break;  // red
    case GTAV_FEATURE_RESULT_UNAVAILABLE:
      *r = 235;
      *g = 180;
      *b = 70;
      break;  // amber
    default:
      *r = 235;
      *g = 242;
      *b = 255;
      break;  // off-white
  }
}
#endif  // GTAV_MENU_ENABLE_TOASTS

// Per-glyph advance widths for the default GTA font (Chalet London Comprime, a
// condensed sans), in 1/100 em. The renderer sums these so the toast panel hugs
// the proportional text instead of assuming a fixed per-char width. Calibrated so
// an average glyph ~= 100; combined with kEmWidth (the old flat advance) an
// average-width string reproduces the previous box width (no regression). Indices
// are ASCII 0..127; >127 and unmapped controls fall back to 90 in the sum loop.
// Compiled only when the text-menu-list renderer or the toast renderer is active,
// both of which call menu_text_width / render_toasts.
#if GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY || \
    (GTAV_MENU_ENABLE_TOASTS && GTAV_MENU_ENABLE_NATIVE_FEATURES)
// clang-format off
static const uint8_t kGlyphAdvance[128] = {
    // 0x00-0x1F control chars
     90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,
     90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,  90,
    // 0x20-0x2F  sp ! " # $ % & ' ( ) * + , - . /
     45,  40,  58,  90,  90, 120, 120,  40,  48,  48,  70,  90,  40,  58,  40,  58,
    // 0x30-0x3F  0 1 2 3 4 5 6 7 8 9 : ; < = > ?
     90,  58,  90,  90,  90,  90,  90,  90,  90,  90,  40,  40,  90,  90,  90,  85,
    // 0x40-0x4F  @ A B C D E F G H I J K L M N O
    130, 120, 120, 120, 120, 110, 105, 125, 120,  45,  70, 120, 100, 140, 120, 125,
    // 0x50-0x5F  P Q R S T U V W X Y Z [ \ ] ^ _
    115, 125, 120, 115, 110, 120, 118, 140, 118, 115, 110,  48,  58,  48,  90,  90,
    // 0x60-0x6F  ` a b c d e f g h i j k l m n o
     90,  90,  92,  88,  92,  90,  58,  92,  92,  40,  45,  88,  40, 130,  92,  92,
    // 0x70-0x7F  p q r s t u v w x y z { | } ~ DEL
     92,  92,  58,  85,  58,  92,  88, 120,  88,  88,  85,  70,  40,  70,  90,  90,
};
// clang-format on
#endif  // text-menu-list or toasts active

#if GTAV_MENU_ENABLE_TOASTS
// Non-colour status token prefixed to every toast so the result reads without relying on the
// accent-bar colour (colourblind-safe + glanceable): success/fail/blocked/info.
static const char* toast_status_glyph(uint32_t result_code) {
  switch (result_code) {
    case GTAV_FEATURE_RESULT_OK:
      return "[OK] ";
    case GTAV_FEATURE_RESULT_FAILED:
      return "[X] ";
    case GTAV_FEATURE_RESULT_UNAVAILABLE:
      return "[!] ";
    default:
      return "[i] ";
  }
}
#endif

extern "C" void gtav_native_bridge_push_toast(const char* text, uint32_t result_code) {
#if GTAV_MENU_ENABLE_TOASTS
  if (!text || !text[0]) return;
  char full[GTAV_TOAST_TEXT_LEN];
  snprintf(full, sizeof(full), "%s%s", toast_status_glyph(result_code), text);  // glyph + message
  // De-dup: if the most recently written toast is still live and carries the same text, coalesce
  // this push into it -- bump the repeat counter and refresh its lifetime -- instead of spamming a
  // new pill (e.g. mashing a toggle, or a per-tick status repeat). Otherwise take the next slot.
  Toast* last = &g_toasts[(g_toast_head + GTAV_TOAST_SLOTS - 1u) % GTAV_TOAST_SLOTS];
  if (last->active && g_last_worker_tick < last->expire_tick && strcmp(last->text, full) == 0) {
    if (last->repeat < 0xffffu) last->repeat++;
    toast_color(result_code, &last->r, &last->g, &last->b);
    last->birth_tick = g_last_worker_tick;
    last->expire_tick = g_last_worker_tick + g_toast_ticks;
    return;
  }
  Toast* t = &g_toasts[g_toast_head];
  g_toast_head = (g_toast_head + 1u) % GTAV_TOAST_SLOTS;  // overwrite oldest
  snprintf(t->text, sizeof(t->text), "%s", full);         // truncates safely
  toast_color(result_code, &t->r, &t->g, &t->b);
  t->birth_tick = g_last_worker_tick;
  t->expire_tick = g_last_worker_tick + g_toast_ticks;
  t->repeat = 1u;
  t->active = 1;
#else
  (void)text;
  (void)result_code;
#endif
}

#if GTAV_MENU_ENABLE_WORKER_TEXT_OVERLAY
// Paints the menu chrome with DRAW_RECT before the text is queued, so the panel,
// header bar, and selection highlight sit behind the labels. Rendered only when a
// DRAW_RECT address is present (the background builds set it); text-only builds
// leave it 0 and skip this entirely. DRAW_RECT queues into the same render buffer
// as the text natives, so this needs no hook -- the proven-safe worker lane.
// Geometry shared with the text layout so the chrome frames the labels. Text is
// drawn left-aligned at GTAV_MENU_PANEL_TEXT_X; the panel insets a small pad to its
// left and is sized to typical row width. GTA text y is the glyph TOP, so the row
// boxes are nudged down by half a glyph height to vertically centre on the text.
// Default position is the RIGHT side of the screen: text starts at 0.75 and the
// ~0.205-wide panel ends near 0.94, leaving a clean right-edge margin. (Override
// GTAV_MENU_PANEL_TEXT_X to reposition; everything else derives from it.)
#ifndef GTAV_MENU_PANEL_TEXT_X
#define GTAV_MENU_PANEL_TEXT_X 0.75f
#endif
#define GTAV_MENU_PANEL_TITLE_Y 0.040f
#define GTAV_MENU_PANEL_ROW0_Y 0.085f
#define GTAV_MENU_PANEL_ROW_H 0.030f
// Shared panel geometry (single source for draw_menu_background + the text layout so the
// chrome always frames the labels). Width was widened (0.205 -> 0.225 -> 0.305) so long labels
// like "Disable All Features" lay out in full instead of ellipsizing; the anchor (REGION_RIGHT_X)
// was nudged left in step to keep the clean right-edge margin. PAD_L insets the label from the
// panel's left edge; VALUE_PAD insets the right-justified value column; GLYPH_MID is half a glyph
// height (GTA text y is the glyph TOP, so row boxes drop by this to centre on the text).
#define GTAV_MENU_PANEL_W 0.305f
#define GTAV_MENU_PANEL_PAD_L 0.014f
#define GTAV_MENU_PANEL_VALUE_PAD 0.012f
#define GTAV_MENU_PANEL_GLYPH_MID 0.012f
// Open-fade ramp length in worker ticks (alpha 0->1 + a small slide into place).
#define GTAV_MENU_PANEL_FADE_IN_TICKS GTAV_MENU_TICKS_60(10u)
// Selection-glide duration in worker ticks (eased travel of the highlight to the focused row).
#define GTAV_MENU_SEL_GLIDE_TICKS GTAV_MENU_TICKS_60(6u)

// Short help text for the footer, keyed by action. The per-action strings live in the
// shared single-source list include/gtavmenu/feature_descriptions.def (the same X-macro
// pattern as gtav_native_bridge_action_name), so adding a row's footer help is a one-line
// edit there instead of another switch case that can silently fall through to a blank
// footer. Coverage is enforced by tests/runtime/test_item_description_coverage.py.
static const char* action_description(uint32_t action) {
  switch (action) {
#define GTAV_ACTION_DESC(suffix, desc)    \
  case GTAV_NATIVE_SHELL_ACTION_##suffix: \
    return desc;
#include "gtavmenu/feature_descriptions.def"
    default:
      return "";
  }
}

// A row waiting for the frame hook keeps its real help text and says why it is locked
// ("... (waiting for game hook)"), so the user still learns what the row does. A row locked by a
// static prerequisite shows that prerequisite; info rows and headings have no footer.
[[maybe_unused]] static const char* item_description(const ShellItem* item) {
  if (!item) return "";
  if (shell_item_is_hook_gated(item)) {
    static char buf[192];
    const char* desc = action_description(item->action);
    const char* why = localized("(waiting for game hook)");
    if (desc[0])
      snprintf(buf, sizeof(buf), "%s %s", localized(desc), why);
    else
      snprintf(buf, sizeof(buf), "%s", why);
    return buf;
  }
  if (shell_item_is_target_unavailable(item)) return localized("(not supported on this target)");
  if (shell_item_is_unavailable(item)) {
    return item->unavailable_reason ? item->unavailable_reason : "";
  }
  if (item->type == SHELL_ROW_SUBMENU) return "Open this submenu";
  // Custom Packs: an installed pack's line (what it adds, its clash) and the load row's clash or
  // failure come from the worker, and so does a pack weapon row's wheel slot and component count
  // and the Quick Slots rows' "use Component" with a pack weapon in hand (243..249: the five slot
  // rows, Apply, Remove All); the static text when it has none.
  if ((item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_ACTIVE ||
       item->action == GTAV_NATIVE_SHELL_ACTION_PACK_AUTOLOAD ||
       item->action == GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON ||
       (item->action >= GTAV_NATIVE_SHELL_ACTION_CYCLE_ATTACH_SUPP &&
        item->action <= GTAV_NATIVE_SHELL_ACTION_REMOVE_ATTACHMENTS))) {
    const char* line = gtav_features_pack_footer(item->action, item->param);
    if (line && line[0]) return line;
  }
  return action_description(item->action);
}

// Libm-free easing curves over t in [0,1] (clamped). The worker ELF does not link libm, so these
// are simple polynomials: smoothstep (3t^2-2t^3, symmetric ease-in-out) and ease_out_cubic
// (1-(1-t)^3, fast start / soft landing). Used by the tick-anchored animations so motion
// decelerates naturally instead of moving linearly. Pure and deterministic -> over-render safe.
[[maybe_unused]] static inline float ease_clamp01(float t) {
  return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}
[[maybe_unused]] static inline float ease_smoothstep(float t) {
  t = ease_clamp01(t);
  return t * t * (3.0f - 2.0f * t);
}
[[maybe_unused]] static inline float ease_out_cubic(float t) {
  t = ease_clamp01(t);
  const float inv = 1.0f - t;
  return 1.0f - inv * inv * inv;
}

// Open fade: 0 on the tick the panel becomes visible, ramping to 1 over FADE_IN_TICKS.
// Pure function of the tick counter + g_menu_visible_since so it is over-render safe (the
// whole panel is a function of this each tick, no stateful partial draws). The guard keeps
// the unsigned subtraction from underflowing if a stale tick is passed. Reduce Motion snaps it
// straight to 1 (no fade/slide).
[[maybe_unused]] static float menu_open_fade(uint64_t worker_tick) {
  if (g_reduce_motion) return 1.0f;
  const uint64_t e =
      (worker_tick > g_menu_visible_since) ? (worker_tick - g_menu_visible_since) : 0u;
  if (e >= GTAV_MENU_PANEL_FADE_IN_TICKS) return 1.0f;
  return ease_smoothstep((float)e / (float)GTAV_MENU_PANEL_FADE_IN_TICKS);
}

// Scale an 0-255 alpha by the fade factor (shared by chrome + text so the panel animates as one).
static inline int menu_fade_alpha(int a, float fade) {
  return (int)((float)a * fade);
}

// Motion-feedback decay: 1.0 on the event tick, ramping linearly to 0 over GTAV_MENU_FLASH_TICKS.
// Pure function of the tick counters (over-render safe). 0 when no flash is pending or it elapsed.
#define GTAV_MENU_FLASH_TICKS GTAV_MENU_TICKS_60(8u)
[[maybe_unused]] static float flash_decay(uint64_t tick, uint64_t flash_tick) {
  if (g_reduce_motion) return 0.0f;
  if (flash_tick == 0u || tick < flash_tick) return 0.0f;
  const uint64_t e = tick - flash_tick;
  if (e >= GTAV_MENU_FLASH_TICKS) return 0.0f;
  return 1.0f - (float)e / (float)GTAV_MENU_FLASH_TICKS;
}

// Controller-verb legend for the focused row, rendered as a native-style instructional-button bar
// (glyph chip + verb) along the bottom-right of the screen rather than a line of text inside the
// panel. The model is data: build_hint_buttons() turns the focused row into an ordered list of
// (glyph, verb) pairs, and draw_instructional_bar() lays them out. The static Controls page still
// documents the full chord grammar; this bar shows just the row-specific verbs (the global
// open/close chord is constant).
enum HintGlyph {
  HINT_GLYPH_CROSS = 0,  // PS Cross  -- select / toggle / run / open
  HINT_GLYPH_CIRCLE,     // PS Circle -- back
  HINT_GLYPH_DPAD_LR,    // D-pad left/right -- adjust a list value
  HINT_GLYPH_R3,         // R3 (right-stick click) -- pin to Quick / favourite
  HINT_GLYPH_L1R1,       // L1/R1 shoulders -- jump to the top / bottom row
  HINT_GLYPH_COUNT
};

// GTA V FRONTEND control ids (-1 = none). The native instructional_buttons Scaleform (Route B,
// features.cpp) maps these to real glyphs via GET_CONTROL_INSTRUCTIONAL_BUTTONS_STRING, and falls
// back to the `~INPUT_*~` token names below when a control id yields no glyph string. HW-tunable
// if a glyph comes out wrong (the ids are the only unverified part).
enum {
  GTAV_INPUT_FRONTEND_LEFT = 189,
  GTAV_INPUT_FRONTEND_RIGHT = 190,
  GTAV_INPUT_FRONTEND_ACCEPT = 201,  // Cross
  GTAV_INPUT_FRONTEND_CANCEL = 202,  // Circle
  GTAV_INPUT_FRONTEND_X = 203,       // Square
  GTAV_INPUT_FRONTEND_Y = 204,       // Triangle
  GTAV_INPUT_FRONTEND_LB = 205,      // L1
  GTAV_INPUT_FRONTEND_RB = 206,      // R1
  GTAV_INPUT_FRONTEND_LT = 207,      // L2
  GTAV_INPUT_FRONTEND_RT = 208,      // R2
  GTAV_INPUT_FRONTEND_RS = 210,      // R3 (right-stick click)
};

// Per-glyph descriptor. Two render tiers, picked at draw time:
//   1. real native Scaleform bar (Route B) -- uses ctrl_a/ctrl_b; drawn game-thread-side.
//   2. coloured ASCII chip (always-safe fallback) -- DRAW_RECT + `token` text.
struct HintGlyphInfo {
  const char* token;        // chip text, e.g. "X", "O", "< >"
  const char* glyph_token;  // "~INPUT_*~" markup the Scaleform bar falls back to
  int16_t ctrl_a,
      ctrl_b;       // FRONTEND control ids for the Scaleform bar (Route B); ctrl_b -1 = one glyph
  uint8_t r, g, b;  // chip background colour
};
// [[maybe_unused]]: every consumer sits behind a render/Scaleform gate, so a build with
// those gates off (the host overlay tests) would otherwise trip -Wunused-const-variable.
[[maybe_unused]] static const HintGlyphInfo kHintGlyphInfo[HINT_GLYPH_COUNT] = {
    /* CROSS   */ {"X", "~INPUT_FRONTEND_ACCEPT~", GTAV_INPUT_FRONTEND_ACCEPT, -1, 64, 134, 224},
    /* CIRCLE  */ {"O", "~INPUT_FRONTEND_CANCEL~", GTAV_INPUT_FRONTEND_CANCEL, -1, 214, 74, 74},
    /* DPAD_LR */
    {"< >", "~INPUT_FRONTEND_LEFT~~INPUT_FRONTEND_RIGHT~", GTAV_INPUT_FRONTEND_LEFT,
     GTAV_INPUT_FRONTEND_RIGHT, 64, 70, 82},
    /* R3      */  // right-stick click; INPUT_FRONTEND_RS glyph (+ ~INPUT_FRONTEND_RS~ token
                   // fallback), "R3" chip if neither resolves.
    {"R3", "~INPUT_FRONTEND_RS~", GTAV_INPUT_FRONTEND_RS, -1, 64, 70, 82},
    /* L1R1    */  // jump to the top / bottom row (shown only on a page longer than the panel)
    {"L1/R1", "~INPUT_FRONTEND_LB~~INPUT_FRONTEND_RB~", GTAV_INPUT_FRONTEND_LB,
     GTAV_INPUT_FRONTEND_RB, 64, 70, 82},
};

struct HintButton {
  uint8_t glyph;      // HintGlyph
  const char* label;  // verb performed on the focused row
};

static void hint_push(HintButton* out, uint32_t* n, uint32_t cap, uint8_t glyph,
                      const char* label) {
  if (*n < cap) {
    out[*n].glyph = glyph;
    out[*n].label = label;
    ++*n;
  }
}

// Fill `out` (up to `cap`) with the focused row's (glyph, verb) pairs, ordered left-to-right.
[[maybe_unused]] static uint32_t build_row_hint_buttons(const ShellItem* sel, HintButton* out,
                                                        uint32_t cap) {
  uint32_t n = 0u;
  if (!sel) {
    hint_push(out, &n, cap, HINT_GLYPH_CROSS, "Select");
    hint_push(out, &n, cap, HINT_GLYPH_CIRCLE, "Back");
    return n;
  }
  if (shell_item_is_unavailable(sel)) {
    if (sel->type == SHELL_ROW_SUBMENU) hint_push(out, &n, cap, HINT_GLYPH_CROSS, "Open");
    hint_push(out, &n, cap, HINT_GLYPH_CIRCLE, "Back");
    return n;
  }
  switch (sel->type) {
    case SHELL_ROW_SUBMENU:
      hint_push(out, &n, cap, HINT_GLYPH_CROSS, "Open");
      hint_push(out, &n, cap, HINT_GLYPH_CIRCLE, "Back");
      break;
    case SHELL_ROW_TOGGLE:
      hint_push(out, &n, cap, HINT_GLYPH_CROSS, "Toggle");
      hint_push(out, &n, cap, HINT_GLYPH_DPAD_LR, "Off / On");
      hint_push(out, &n, cap, HINT_GLYPH_R3, "Pin");
      hint_push(out, &n, cap, HINT_GLYPH_CIRCLE, "Back");
      break;
    case SHELL_ROW_LIST:
      // Pick-then-apply rows (and live rows whose Cross applies the shown value) advertise Cross =
      // Apply; live settings apply on Left/Right alone.
      hint_push(out, &n, cap, HINT_GLYPH_DPAD_LR, "Adjust");
      if (gtav_native_bridge_list_kind(sel->action) == GTAV_LIST_KIND_CHOICE ||
          gtav_native_bridge_list_kind(sel->action) == GTAV_LIST_KIND_SETTING_APPLY)
        hint_push(out, &n, cap, HINT_GLYPH_CROSS, "Apply");
      hint_push(out, &n, cap, HINT_GLYPH_CIRCLE, "Back");
      break;
    case SHELL_ROW_ACTION:
      hint_push(out, &n, cap, HINT_GLYPH_CROSS, "Run");
      hint_push(out, &n, cap, HINT_GLYPH_R3, "Pin");
      hint_push(out, &n, cap, HINT_GLYPH_CIRCLE, "Back");
      break;
    default:
      hint_push(out, &n, cap, HINT_GLYPH_CIRCLE, "Back");
      break;
  }
  return n;
}

// The focused row's verbs, then L1/R1 Top / Bottom when the page is longer than the panel (the
// jump works on every page; the hint only appears where it saves scrolling).
enum { kHintButtonsMax = 5 };
[[maybe_unused]] static uint32_t build_hint_buttons(const ShellItem* sel, HintButton* out,
                                                    uint32_t cap) {
  uint32_t n = build_row_hint_buttons(sel, out, cap);
  if (shell_item_count() > kShellVisibleRows)
    hint_push(out, &n, cap, HINT_GLYPH_L1R1, "Top / Bottom");
  return n;
}

[[maybe_unused]] static void draw_menu_background(uint64_t worker_tick, uint32_t visible_count,
                                                  uint32_t selected_row) {
  const uint64_t dr = g_table.draw_rect;
  if (!dr) return;
  const MenuTheme& th = active_theme();
  const float fade = menu_open_fade(worker_tick);
  const float y_off = (1.0f - fade) * 0.012f;  // slide into place on open (matches the toast slide)
  const float text_x = menu_panel_text_x();
  const float pad_l = GTAV_MENU_PANEL_PAD_L;
  const float panel_w = menu_panel_width();
  const float panel_left = text_x - pad_l;
  const float panel_cx = panel_left + panel_w * 0.5f;
  const float title_y = GTAV_MENU_PANEL_TITLE_Y + y_off;
  const float row0_y = GTAV_MENU_PANEL_ROW0_Y + y_off;
  const float row_h = GTAV_MENU_PANEL_ROW_H;
  const float glyph_mid = GTAV_MENU_PANEL_GLYPH_MID;
  const float header_top = title_y - 0.018f;
  const float rows_bottom = row0_y + row_h * (float)visible_count;
  // Footer strip below the rows (holds the description + position counter).
  const float footer_gap = 0.006f;
  const float footer_h = row_h;
  const float footer_top = rows_bottom + footer_gap;
  const float footer_cy = footer_top + footer_h * 0.5f;
  // The controller-verb legend used to live on a hint strip below the footer; it now renders as a
  // native-style instructional-button bar along the bottom of the screen (draw_instructional_bar),
  // so the panel ends at the footer -- one row shorter and less cluttered.
  const float bottom = footer_top + footer_h + 0.004f;
  const float panel_cy = (header_top + bottom) * 0.5f;
  const float panel_h = bottom - header_top;
  // Selection glide: ease the displayed row from where it was toward the target over a fixed
  // number of WORKER ticks (tick-anchored, so the speed is independent of render_interval -- the
  // old per-render relaxation sped up with the render cadence). Snap when the menu changed (so
  // entering a submenu does not sweep the bar across the panel) or when Reduce Motion is on. When
  // the target changes mid-glide, re-anchor from the current displayed position so it does not
  // jump.
  const float sel_target = (float)selected_row;
  if (g_sel_anim_menu != g_current_menu || g_reduce_motion) {
    g_sel_anim_menu = g_current_menu;
    g_sel_anim_from = sel_target;
    g_sel_anim_target = sel_target;
    g_sel_anim_start_tick = worker_tick;
    g_sel_anim_y = sel_target;
  } else if (sel_target != g_sel_anim_target) {
    const uint64_t e = worker_tick - g_sel_anim_start_tick;
    const float t = ease_out_cubic((float)e / (float)GTAV_MENU_SEL_GLIDE_TICKS);
    g_sel_anim_from = g_sel_anim_from + (g_sel_anim_target - g_sel_anim_from) * t;  // current pos
    g_sel_anim_target = sel_target;
    g_sel_anim_start_tick = worker_tick;
  }
  {
    const uint64_t e = worker_tick - g_sel_anim_start_tick;
    const float t = ease_out_cubic((float)e / (float)GTAV_MENU_SEL_GLIDE_TICKS);
    g_sel_anim_y = g_sel_anim_from + (g_sel_anim_target - g_sel_anim_from) * t;
  }
  const float sel_cy = row0_y + row_h * g_sel_anim_y + glyph_mid;
  // Subtle frame + main panel. A slightly larger dark rect CENTRED behind the panel reads as
  // a clean border/outline; the previous shadow was offset down-right at the panel's full size
  // so it looked like a second, misaligned box rather than a shadow.
  draw_shell_rect(dr, panel_cx, panel_cy, panel_w + 0.005f, panel_h + 0.006f, 0, 0, 0,
                  menu_fade_alpha(150, fade));
  draw_shell_rect(dr, panel_cx, panel_cy, panel_w, panel_h, th.panel[0], th.panel[1], th.panel[2],
                  menu_fade_alpha(th.panel[3], fade));
  // Accent header bar: TOP edge flush with the panel top, tall enough to frame the title.
  const float header_bar_h = (row0_y - header_top) - 0.010f;
  const float header_bar_cy = header_top + header_bar_h * 0.5f;
  draw_shell_rect(dr, panel_cx, header_bar_cy, panel_w, header_bar_h, th.accent[0], th.accent[1],
                  th.accent[2], menu_fade_alpha(th.accent[3], fade));
  // Per-row banding (behind the selection highlight, which is drawn next so it always wins): a very
  // faint zebra wash on alternating rows makes the label->value sweep easier to track across the
  // panel, and a darker wash on genuinely locked (hook-gated) action rows reads them as inactive at
  // a glance. Pure DRAW_RECT, over-render-safe. Info rows get only the zebra (no "locked" wash).
  {
    const ShellMenu* bg_menu = shell_menu(g_current_menu);
    const uint32_t bg_start = shell_window_start();
    if (bg_menu) {
      for (uint32_t row = 0; row < visible_count; ++row) {
        const uint32_t index = bg_start + row;
        if (index >= bg_menu->item_count) break;
        const float row_cy = row0_y + row_h * (float)row + glyph_mid;
        if (row & 1u) {
          draw_shell_rect(dr, panel_cx, row_cy, panel_w, row_h, 255, 255, 255,
                          menu_fade_alpha(10, fade));
        }
        const ShellItem* it = &bg_menu->items[index];
        // Wash only genuinely locked (hook-gated) rows -- not pure-info rows (DISABLED / numeric
        // placeholders), which carry no action to unlock and would just read as greyed clutter.
        if (shell_item_is_unavailable(it) && it->type != SHELL_ROW_DISABLED &&
            it->type != SHELL_ROW_NUMERIC_PLACEHOLDER) {
          draw_shell_rect(dr, panel_cx, row_cy, panel_w, row_h, 0, 0, 0, menu_fade_alpha(55, fade));
        }
      }
    }
  }
  // Selection highlight behind the active (glided) row, centred on the row glyphs.
  draw_shell_rect(dr, panel_cx, sel_cy, panel_w, row_h, th.selection[0], th.selection[1],
                  th.selection[2], menu_fade_alpha(th.selection[3], fade));
  // Activation flash: a quick white wash over the selected row on Cross, decaying over a few
  // ticks so a press is visibly acknowledged immediately (ahead of the toast).
  const float act_flash = flash_decay(worker_tick, g_activate_flash_tick);
  if (act_flash > 0.0f) {
    draw_shell_rect(dr, panel_cx, sel_cy, panel_w, row_h, 255, 255, 255,
                    menu_fade_alpha((int)(75.0f * act_flash), fade));
  }
  // Bright accent edge-bar on the left of the selection: a clear "you are here" marker that
  // reads even when the translucent highlight washes out over a bright scene (mirrors the toast
  // accent bar). Glides with the highlight since it shares sel_cy.
  const float accent_w = 0.0035f;
  draw_shell_rect(dr, panel_left + accent_w * 0.5f, sel_cy, accent_w, row_h, th.accent[0],
                  th.accent[1], th.accent[2], menu_fade_alpha(255, fade));
  // Footer accent strip (darker than the header) for the help text + counter.
  draw_shell_rect(dr, panel_cx, footer_cy, panel_w, footer_h, th.footer[0], th.footer[1],
                  th.footer[2], menu_fade_alpha(th.footer[3], fade));
  // Scrollbar: when the list is longer than the window, draw a track down the right edge with
  // a thumb sized + positioned by the visible window over the whole list. Clearer than the old
  // pair of top/bottom chips -- you can see both that there's more AND roughly where you are.
  const uint32_t wstart = shell_window_start();
  const uint32_t total = shell_item_count();
  if (total > visible_count && total > 0u) {
    const float bar_x = panel_left + panel_w - 0.006f;
    const float bar_w = 0.004f;
    const float track_top = row0_y - glyph_mid;
    const float track_h = rows_bottom - track_top;
    const float track_cy = track_top + track_h * 0.5f;
    draw_shell_rect(dr, bar_x, track_cy, bar_w, track_h, 90, 100, 120,
                    menu_fade_alpha(140, fade));  // dim track
    float thumb_h = track_h * ((float)visible_count / (float)total);
    if (thumb_h < 0.010f) thumb_h = 0.010f;  // keep it grabbable-looking on long lists
    float thumb_top = track_top + track_h * ((float)wstart / (float)total);
    if (thumb_top + thumb_h > track_top + track_h) thumb_top = track_top + track_h - thumb_h;
    const float thumb_cy = thumb_top + thumb_h * 0.5f;
    draw_shell_rect(dr, bar_x, thumb_cy, bar_w, thumb_h, th.scroll_thumb[0], th.scroll_thumb[1],
                    th.scroll_thumb[2], menu_fade_alpha(th.scroll_thumb[3], fade));  // bright thumb
  }
}

// Relative luminance (0-255) with integer Rec.601-ish weights -- libm-free.
static inline int theme_luminance(int r, int g, int b) {
  return (54 * r + 183 * g + 19 * b) / 256;
}
// Soft-brick guard: if a text colour's luminance is too close to its row background, snap it to
// black or white so the row stays readable. The Theme Editor now lets the label / selected-label /
// status colours be set freely (incl. equal to the panel), so this is the safety net that keeps a
// bad custom palette from making the menu unusable. A pure post-step on the chosen colour.
static inline void ensure_text_contrast(int* r, int* g, int* b, int bg_lum) {
  const int kMinContrast = 70;
  const int d = theme_luminance(*r, *g, *b) - bg_lum;
  if (d >= kMinContrast || d <= -kMinContrast) return;  // already legible
  const int v = (bg_lum > 127) ? 0 : 255;               // light bg -> black text, dark bg -> white
  *r = v;
  *g = v;
  *b = v;
}
// Proportional text width in screen-space x units, summed from the same per-glyph advance table
// the toast pills measure with (kGlyphAdvance, 1/100 em). `scale` is the text scale_x. There is no
// text-measurement native on this lane, so this is the only ruler. kMenuTextEm is calibrated from
// hardware screenshots (PPSA04263): at scale 0.30 the drawn rows measure 0.0182-0.0190
// x-units per em ("[ OFF ]", "gtavmenu-colprop-v1"); the old 0.042 (render_toasts' kEmWidth)
// overestimated ~2.2x and cut labels that fit. 0.020 keeps a ~5% safety margin.
static const float kMenuTextEm = 0.020f;
// A `~INPUT_*~` button-glyph token renders as a single inline glyph, not its literal characters, so
// the ruler must count one glyph advance per token instead of summing "~INPUT_FRONTEND_ACCEPT~"
// (21 chars). ~120/100 em ≈ a wide square button; HW-tunable with the bar's layout. No menu label
// contains a literal '~', so this only affects the instructional bar's glyph tokens.
static const uint32_t kGlyphTokenAdvance = 120u;
static float menu_text_width(const char* s, float scale) {
  uint32_t adv_sum = 0u;
  for (const unsigned char* p = (const unsigned char*)s; *p; ++p) {
    if (*p == '~') {
      const unsigned char* q = p + 1;
      while (*q && *q != '~') ++q;  // skip to the matching close tilde
      adv_sum += kGlyphTokenAdvance;
      if (!*q) break;  // unterminated: stop (degenerate; never happens for our static tokens)
      p = q;           // loop's ++p steps past the close tilde
      continue;
    }
    const uint8_t c = *p;
    if (c < 128u) {
      adv_sum += kGlyphAdvance[c];
    } else {
      // Count one glyph per UTF-8 code point. Accented Latin glyphs are close to a wide ASCII
      // letter in the GTA font; continuation bytes do not consume extra width.
      adv_sum += 90u;
      while ((p[1] & 0xC0u) == 0x80u) ++p;
    }
  }
  return (float)adv_sum * 0.01f * scale * kMenuTextEm;
}
// Copy `src` into `dst` (cap bytes), appending a "..." ellipsis when it would exceed `max_w` at
// `scale`, so a long label can never lay out across the right-justified value column / panel edge
// (the engine has no clip-to-width for a single line). Fast-paths the common case (label fits ->
// verbatim copy). A degenerate budget yields just "..." rather than an overrun.
static const char* menu_truncate_to_width(char* dst, size_t cap, const char* src, float scale,
                                          float max_w) {
  if (cap == 0u) return dst;
  if (menu_text_width(src, scale) <= max_w) {
    snprintf(dst, cap, "%s", src);
    return dst;
  }
  const float ell_w = menu_text_width("...", scale);
  uint32_t adv_sum = 0u;
  size_t n = 0u;
  for (const unsigned char* p = (const unsigned char*)src; *p && n + 4u < cap;) {
    const uint8_t c = *p;
    size_t bytes = 1u;
    if (c >= 0xC2u && c <= 0xDFu)
      bytes = 2u;
    else if (c >= 0xE0u && c <= 0xEFu)
      bytes = 3u;
    else if (c >= 0xF0u && c <= 0xF4u)
      bytes = 4u;
    for (size_t i = 1u; i < bytes; ++i) {
      if ((p[i] & 0xC0u) != 0x80u) {
        bytes = 1u;
        break;
      }
    }
    const uint32_t a = (c < 128u) ? kGlyphAdvance[c] : 90u;
    if ((float)(adv_sum + a) * 0.01f * scale * kMenuTextEm + ell_w > max_w) break;
    if (n + bytes + 4u >= cap) break;
    adv_sum += a;
    n += bytes;
    p += bytes;
  }
  for (size_t k = 0; k < n; ++k) dst[k] = src[k];
  dst[n] = '.';
  dst[n + 1u] = '.';
  dst[n + 2u] = '.';
  dst[n + 3u] = '\0';
  return dst;
}
// Selected-row marquee. A label (or the footer description) that overflows even at the floor
// scale scrolls instead of staying cut: hold ~1 s, advance one glyph every STEP ticks until the
// tail fits, hold ~1 s at the end, restart. The window start is a pure function of the ticks since
// the selection changed, so over-rendering the same tick draws the same frame. Ticks are worker
// ticks (60-120 Hz; the 60 Hz default makes the pause ~1 s).
#define GTAV_MENU_MARQUEE_PAUSE_TICKS GTAV_MENU_TICKS_60(60u)
#define GTAV_MENU_MARQUEE_STEP_TICKS GTAV_MENU_TICKS_60(8u)
static uint32_t g_marquee_menu = 0xFFFFFFFFu;
static uint32_t g_marquee_index = 0xFFFFFFFFu;
static uint64_t g_marquee_since;
// Byte length of the UTF-8 code point at `p` (1 for a stray continuation / invalid lead byte).
static size_t utf8_glyph_bytes(const char* p) {
  const uint8_t c = (uint8_t)p[0];
  size_t bytes = 1u;
  if (c >= 0xC2u && c <= 0xDFu)
    bytes = 2u;
  else if (c >= 0xE0u && c <= 0xEFu)
    bytes = 3u;
  else if (c >= 0xF0u && c <= 0xF4u)
    bytes = 4u;
  for (size_t i = 1u; i < bytes; ++i) {
    if (((uint8_t)p[i] & 0xC0u) != 0x80u) return 1u;
  }
  return bytes;
}
// Byte offset of the first glyph the marquee shows for `src` at `elapsed` ticks after selection.
// 0 when the text already fits `max_w` at `scale`.
static size_t menu_marquee_offset(const char* src, float scale, float max_w, uint64_t elapsed) {
  uint32_t steps = 0u;
  const char* p = src;
  while (*p && menu_text_width(p, scale) > max_w) {
    p += utf8_glyph_bytes(p);
    ++steps;
  }
  if (steps == 0u) return 0u;
  const uint64_t cycle =
      2u * GTAV_MENU_MARQUEE_PAUSE_TICKS + (uint64_t)steps * GTAV_MENU_MARQUEE_STEP_TICKS;
  const uint64_t t = elapsed % cycle;
  uint64_t k = 0u;
  if (t >= GTAV_MENU_MARQUEE_PAUSE_TICKS) {
    k = (t - GTAV_MENU_MARQUEE_PAUSE_TICKS) / GTAV_MENU_MARQUEE_STEP_TICKS;
    if (k > steps) k = steps;
  }
  size_t off = 0u;
  for (uint64_t i = 0u; i < k && src[off]; ++i) off += utf8_glyph_bytes(src + off);
  return off;
}
// Fit `src` into `max_w`: the selected row scrolls (marquee), every other row keeps "...".
static const char* menu_fit_text(char* dst, size_t cap, const char* src, float scale, float max_w,
                                 int scroll, uint64_t elapsed) {
  const size_t off = scroll ? menu_marquee_offset(src, scale, max_w, elapsed) : 0u;
  return menu_truncate_to_width(dst, cap, src + off, scale, max_w);
}
// Draw one visible menu row: the label (left, colour-coded selected/locked/normal) and its value
// (right, colour-coded by row type, bracketed "< value >" for a selected list). Factored out so the
// caller reads as setup -> background -> title -> rows -> footer.
static void draw_menu_row(const ShellItem* item, int selected, float text_x, float y,
                          float value_right, float fade, const MenuTheme& th,
                          uint64_t marquee_ticks) {
  const int locked = shell_item_is_unavailable(item);
  // Row background luminance for the contrast guard: the selection highlight sits behind the
  // focused row, the panel fill behind the rest. (An approximation -- ignores the highlight's alpha
  // + the faint zebra/locked washes -- but enough to catch a text==background custom palette.)
  const int bg_lum = selected ? theme_luminance(th.selection[0], th.selection[1], th.selection[2])
                              : theme_luminance(th.panel[0], th.panel[1], th.panel[2]);

  // Value (right, colour-coded) with a row-type affordance glyph so the row's KIND reads at a
  // glance (couch distance): toggles get a bracketed "[ ON ]"/"[ OFF ]" word, submenus a '>'
  // chevron, and list cyclers are always wrapped in "< >" (not only when selected). Locked rows win
  // first so a gated row never shows a misleading glyph. Built BEFORE the label so its width is
  // known and the label can be truncated to whatever space the value leaves (rather than laying out
  // over it).
  const char* base = localized(selected_value_label(item));
  const char* row_label = localized(item->label);
  int vr = 165, vg = 178, vb = 196;  // muted default (ACT / STOP / HIDE)
  // The value is drawn as vpre + base + vsuf (a shape token around the state word), so a value too
  // long for the row can be cut inside its brackets below.
  const char* value = base;
  const char* vpre = "";
  const char* vsuf = "";
  char value_buf[56];
  if (base[0]) {
    if (locked) {
      vr = th.value_locked[0];
      vg = th.value_locked[1];
      vb = th.value_locked[2];
      // Prefix a [L] shape token so a locked row reads as locked without relying on colour (pairs
      // with the dimmed row band drawn behind it). Skip pure-info rows (their value is "").
      vpre = "[L] ";
    } else if (item->type == SHELL_ROW_TOGGLE) {
      const int on = (base[0] == 'O' && base[1] == 'N');
      if (on) {
        vr = th.toggle_on[0];
        vg = th.toggle_on[1];
        vb = th.toggle_on[2];
      } else {
        vr = th.toggle_off[0];
        vg = th.toggle_off[1];
        vb = th.toggle_off[2];
      }
      // Bracket the state word itself ("[ ON ]" / "[ OFF ]") rather than a separate "[x] ON"
      // checkbox: it reads cleaner and the word's own length/letters (plus the ON/OFF colour split)
      // carry the colourblind-safe shape redundancy the checkbox used to.
      vpre = "[ ";
      vsuf = " ]";
    } else if (item->type == SHELL_ROW_LIST) {
      vr = th.value_list[0];
      vg = th.value_list[1];
      vb = th.value_list[2];
      // A staged, not-yet-applied pick gets a leading "*" (a shape cue, readable without colour)
      // and the lightened accent colour, until Cross applies it.
      if (shell_list_pending(item->action)) {
        vr = th.accent[0] + (255 - th.accent[0]) / 2;
        vg = th.accent[1] + (255 - th.accent[1]) / 2;
        vb = th.accent[2] + (255 - th.accent[2]) / 2;
        vpre = "*< ";
      } else {
        vpre = "< ";
      }
      vsuf = " >";
    } else if (item->type == SHELL_ROW_SUBMENU) {
      // Lighten the theme accent so submenu "OPEN" reads distinctly from plain ACT/STOP, and
      // append a chevron -- the universal "drills into a screen" signal.
      vr = th.accent[0] + (255 - th.accent[0]) / 2;
      vg = th.accent[1] + (255 - th.accent[1]) / 2;
      vb = th.accent[2] + (255 - th.accent[2]) / 2;
      vsuf = " >";
    }
    snprintf(value_buf, sizeof(value_buf), "%s%s%s", vpre, base, vsuf);
    value = value_buf;
  }
  // The label keeps at least min(its own width at the floor scale, 45% of the row); a value longer
  // than what is left is cut (with "...") inside its brackets, so a long list value such as a
  // browser category never squeezes the label down to "...".
  const float kColGap = 0.010f;
  const float kLabelBaseScale = 0.30f;
  const float kLabelMinScale = 0.27f;  // 90% of base: a shrink this small is hard to see
  const float row_w = value_right - text_x;
  float value_w = base[0] ? menu_text_width(value, 0.30f) : 0.0f;
  if (base[0]) {
    float label_need = menu_text_width(row_label, kLabelMinScale);
    if (label_need > 0.45f * row_w) label_need = 0.45f * row_w;
    const float value_budget = row_w - kColGap - label_need;
    if (value_w > value_budget) {
      const float inner =
          value_budget - menu_text_width(vpre, 0.30f) - menu_text_width(vsuf, 0.30f);
      char inner_buf[48];
      menu_truncate_to_width(inner_buf, sizeof(inner_buf), base, 0.30f, inner);
      snprintf(value_buf, sizeof(value_buf), "%s%s%s", vpre, inner_buf, vsuf);
      value = value_buf;
      value_w = menu_text_width(value, 0.30f);
    }
  }

  // Label (left). Selected = warm highlight; locked = grey; else off-white.
  NativeTextStyle label_style = {0, 0.30f, 0.30f, 220, 224, 232, 230, 0, 0.0f, 1.0f, 0, 1};
  if (selected) {
    label_style.r = th.sel_label[0];
    label_style.g = th.sel_label[1];
    label_style.b = th.sel_label[2];
    label_style.a = 245;
  } else if (locked) {
    label_style.r = 140;
    label_style.g = 144;
    label_style.b = 150;
    label_style.a = 200;
  }
  ensure_text_contrast(&label_style.r, &label_style.g, &label_style.b, bg_lum);
  label_style.a = menu_fade_alpha(label_style.a, fade);
  // Fit the label into the space the value column leaves. It stays at the base scale when it
  // already fits; otherwise it shrinks a little, to a floor (0.27, a <=10% shrink) that is hard to
  // tell apart from the base, so rows do not read as two or three font sizes. A label still too
  // long at the floor scrolls when its row is selected (marquee) and is ellipsized otherwise.
  // menu_text_width is proportional, so the fit factor is just avail/measured.
  const float label_avail = (base[0] ? (value_right - value_w - kColGap) : value_right) - text_x;
  float label_scale = kLabelBaseScale;
  const float full_w = menu_text_width(row_label, kLabelBaseScale);
  if (label_avail > 0.0f && full_w > label_avail) {
    label_scale = kLabelBaseScale * (label_avail / full_w);
    if (label_scale < kLabelMinScale) label_scale = kLabelMinScale;
  }
  label_style.scale_x = label_scale;
  label_style.scale_y = label_scale;
  // GTA text y is the glyph TOP; nudge a shrunk label down so it stays vertically centred on the
  // row (no-op at the base scale).
  const float label_y = y + GTAV_MENU_PANEL_GLYPH_MID * (1.0f - label_scale / kLabelBaseScale);
  char label_buf[64];
  const char* label = menu_fit_text(label_buf, sizeof(label_buf), row_label, label_scale,
                                    label_avail, selected, marquee_ticks);
  draw_native_text_shadowed(label, text_x, label_y, label_style);
  // Faux-bold the focused row's label: one extra non-shadowed pass nudged a hair right thickens the
  // glyphs, so focus reads by WEIGHT (not colour alone) -- helps at couch distance / low vision and
  // is colourblind-safe. Static (not animation), so it is independent of Reduce Motion.
  if (selected) {
    draw_native_text_line(label, text_x + 0.0006f, label_y, label_style);
  }

  if (base[0]) {
    // Value-change flash: briefly wash the selected row's value toward white when a toggle flips
    // or a cycler steps, so the change registers at a glance. g_last_worker_tick == the render
    // tick here, so this stays a pure function of the tick counters (over-render safe).
    if (selected) {
      const float vf = flash_decay(g_last_worker_tick, g_value_flash_tick);
      if (vf > 0.0f) {
        vr += (int)((float)(255 - vr) * vf);
        vg += (int)((float)(255 - vg) * vf);
        vb += (int)((float)(255 - vb) * vf);
      }
    }
    // Same soft-brick guard as the label: the value colours (toggle/list/locked) are user-editable
    // now, so keep them legible against the row background.
    ensure_text_contrast(&vr, &vg, &vb, bg_lum);
    NativeTextStyle value_style = {0, 0.30f,  0.30f,       vr, vg, vb, selected ? 245 : 220,
                                   0, text_x, value_right, 2,  1};
    value_style.a = menu_fade_alpha(value_style.a, fade);
    draw_native_text_shadowed(value, text_x, y, value_style);
  }
}

#if GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM && GTAV_MENU_ENABLE_NATIVE_FEATURES
// --- Native Scaleform bar feed (Route B) ---------------------------------------------------------
// A single per-tick arbiter (publish_active_instructional_bar) picks the source and publishes its
// button set to GTA's instructional_buttons Scaleform: an active custom-control MODE (object move /
// free cam -- both hide the menu) takes priority, else the focused menu ROW, else nothing (count 0
// hides the bar). Each entry is {control id -> real glyph via GET_CONTROL_INSTRUCTIONAL_BUTTONS_
// STRING, "~INPUT_*~" token fallback, verb label}; the game-thread tick draws whatever is published
// (instructional_buttons.inc), so the bar follows the active mode even while the panel is hidden.
enum { kInstrBarMax = 6 };  // matches GTAV_INSTR_MAX_BUTTONS; sizes the publish scratch arrays

// Control ids the mode bars need beyond the menu-row face/bumper set (sticks read group-0 gameplay
// ids; their glyphs are best-effort -- the text legend carries them if a glyph is absent).
enum {
  GTAV_INPUT_MOVE_LR = 30,  // left stick (horizontal)
  GTAV_INPUT_LOOK_LR = 1,   // right stick (horizontal)
  GTAV_INPUT_SPRINT = 21,   // Sprint / L3
  GTAV_INPUT_JUMP = 22,     // Jump (Cross on the pad)
};

static void instr_set(GtavInstructionalButton* b, int c, int c2, const char* tok,
                      const char* label) {
  b->control = c;
  b->control2 = c2;
  b->glyph = tok;
  b->label = label;
}

// Map the menu-row hint buttons (HintGlyph + verb) to the publish struct via kHintGlyphInfo.
static uint32_t fill_instr_from_hints(const HintButton* btns, uint32_t n,
                                      GtavInstructionalButton* out) {
  if (n > (uint32_t)kInstrBarMax) n = (uint32_t)kInstrBarMax;
  for (uint32_t i = 0; i < n; ++i) {
    const HintGlyphInfo* gi = &kHintGlyphInfo[btns[i].glyph];
    instr_set(&out[i], gi->ctrl_a, gi->ctrl_b, gi->glyph_token, btns[i].label);
  }
  return n;
}

// Object Spawner Editor: the reliable button actions (Place/Cancel + face/bumper/trigger verbs).
// The sticks (move/camera), d-pad select, L3 delete and the live pose stay in the text legend
// (render_object_move_overlay). Curated to <= kInstrBarMax.
static uint32_t build_object_move_instr_buttons(const GtavObjectMoveReadout* mv,
                                                GtavInstructionalButton* out) {
  uint32_t n = 0;
  instr_set(&out[n++], GTAV_INPUT_FRONTEND_ACCEPT, -1, "~INPUT_FRONTEND_ACCEPT~", "Place");
  if (mv->aim_mode) {
    instr_set(&out[n++], GTAV_INPUT_FRONTEND_LB, GTAV_INPUT_FRONTEND_RB,
              "~INPUT_FRONTEND_LB~~INPUT_FRONTEND_RB~", "Distance");
  } else {
    instr_set(&out[n++], GTAV_INPUT_FRONTEND_LB, GTAV_INPUT_FRONTEND_RB,
              "~INPUT_FRONTEND_LB~~INPUT_FRONTEND_RB~", "Spin");
    instr_set(&out[n++], GTAV_INPUT_FRONTEND_LT, GTAV_INPUT_FRONTEND_RT,
              "~INPUT_FRONTEND_LT~~INPUT_FRONTEND_RT~", "Height");
    instr_set(&out[n++], GTAV_INPUT_FRONTEND_X, -1, "~INPUT_FRONTEND_X~", "Ground");
    instr_set(&out[n++], GTAV_INPUT_FRONTEND_Y, -1, "~INPUT_FRONTEND_Y~", "Dup");
  }
  instr_set(&out[n++], GTAV_INPUT_FRONTEND_CANCEL, -1, "~INPUT_FRONTEND_CANCEL~", "Cancel");
  return n;
}

// Free Camera: stick move/look + up + boost + exit. Stick glyphs are best-effort (token fallback);
// Circle Exit is the reliable anchor. Down (Duck) + speed stay in the free-cam text HUD.
static uint32_t build_free_cam_instr_buttons(GtavInstructionalButton* out) {
  uint32_t n = 0;
  instr_set(&out[n++], GTAV_INPUT_MOVE_LR, -1, "~INPUT_MOVE_LR~", "Move");
  instr_set(&out[n++], GTAV_INPUT_LOOK_LR, -1, "~INPUT_LOOK_LR~", "Look");
  instr_set(&out[n++], GTAV_INPUT_JUMP, -1, "~INPUT_JUMP~", "Up");
  instr_set(&out[n++], GTAV_INPUT_SPRINT, -1, "~INPUT_SPRINT~", "Boost");
  instr_set(&out[n++], GTAV_INPUT_FRONTEND_CANCEL, -1, "~INPUT_FRONTEND_CANCEL~", "Exit");
  return n;
}

// Per-tick arbiter: pick the active source and publish its set (count 0 hides the bar). Runs every
// worker tick regardless of menu visibility, so a menu-hiding mode still drives the native bar.
void publish_active_instructional_bar(int visible) {
  GtavInstructionalButton out[kInstrBarMax];
  uint32_t n = 0;
  GtavObjectMoveReadout mv;
  if (gtav_features_object_move_readout(&mv) && mv.active) {
    n = build_object_move_instr_buttons(&mv, out);
  } else if (gtav_features_free_cam_active()) {
    n = build_free_cam_instr_buttons(out);
  } else if (visible) {
    HintButton btns[kHintButtonsMax];
    const uint32_t hn = build_hint_buttons(selected_item(), btns, kHintButtonsMax);
    n = fill_instr_from_hints(btns, hn, out);
  }
  gtav_features_instructional_publish(n, out);
}
#endif

// Native-style instructional-button bar along the bottom-right of the screen: the focused row's
// (glyph, verb) pairs, right-aligned so the strip ends at a fixed margin like GTA's own
// instructional buttons. Two tiers, best-available:
//   - Route B (GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM): GTA's real instructional_buttons
//     Scaleform, drawn on the game thread. When it is up this worker-drawn bar stands down
//     (gtav_features_instructional_active) so the two never stack -- we only PUBLISH the buttons.
//   - Fallback: coloured PlayStation-style ASCII chips (always safe).
// Fades in lockstep with the panel (over-render safe -- pure function of the tick).
[[maybe_unused]] static void draw_instructional_bar(uint64_t worker_tick, const ShellItem* sel) {
  const uint64_t dr = g_table.draw_rect;
  if (!dr || !text_native_ready()) return;
  const float fade = menu_open_fade(worker_tick);
  if (fade <= 0.0f) return;

  HintButton btns[kHintButtonsMax];
  const uint32_t n = build_hint_buttons(sel, btns, kHintButtonsMax);
  if (n == 0u) return;

#if GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM && GTAV_MENU_ENABLE_NATIVE_FEATURES
  // The per-tick arbiter (publish_active_instructional_bar) owns feeding the Scaleform now; here we
  // only stand this worker fallback bar down once GTA's own bar is drawing so the two never stack.
  if (gtav_features_instructional_active()) return;
#endif

  // Layout (screen-normalised). The bar hugs the bottom-right corner.
  const float y_cy = 0.955f;        // vertical centre of the bar
  const float right_edge = 0.952f;  // entries end here (matches the panel's right-edge margin)
  const float chip_h = 0.030f;
  const float chip_pad_x = 0.006f;  // padding inside a chip around its token
  const float chip_gap = 0.006f;    // glyph -> its label
  const float entry_gap = 0.016f;   // between entries
  const float label_scale = 0.28f;
  const float token_scale = 0.26f;
  const float glyph_mid = 0.011f;  // half glyph height -> vertical text centring

  // Per-entry the "glyph cell" is the ASCII chip text. Measure first so the whole bar can be
  // right-aligned; a cell never goes narrower than tall so a single glyph still reads as a square
  // button.
  float chip_w[4];
  float label_w[4];
  float total_w = 0.0f;
  for (uint32_t i = 0; i < n; ++i) {
    const HintGlyphInfo* gi = &kHintGlyphInfo[btns[i].glyph];
    float cw = menu_text_width(gi->token, token_scale) + chip_pad_x * 2.0f;
    if (cw < chip_h) cw = chip_h;
    chip_w[i] = cw;
    label_w[i] = menu_text_width(btns[i].label, label_scale);
    total_w += cw + chip_gap + label_w[i];
    if (i + 1u < n) total_w += entry_gap;
  }

  // Backing strip behind the whole bar so it reads over a bright scene (subtle, like the toast
  // pills). Spans the measured width plus a little breathing room.
  const float strip_pad = 0.010f;
  const float strip_w = total_w + strip_pad * 2.0f;
  const float strip_cx = right_edge - total_w * 0.5f;
  draw_shell_rect(dr, strip_cx, y_cy, strip_w, chip_h + 0.014f, 0, 0, 0,
                  menu_fade_alpha(120, fade));

  float x = right_edge - total_w;  // left edge of the first glyph cell
  for (uint32_t i = 0; i < n; ++i) {
    const HintGlyphInfo* gi = &kHintGlyphInfo[btns[i].glyph];
    const float cw = chip_w[i];
    const float chip_cx = x + cw * 0.5f;

    {
      // Chip: a filled rect in the button's PlayStation colour (dark outline behind) with the token
      // centred in white. DRAW_RECT only gives square corners, but at this size it reads as a
      // button. The block ends tok's lifetime before lab's, so the two share a stack slot.
      draw_shell_rect(dr, chip_cx, y_cy, cw + 0.0035f, chip_h + 0.0045f, 0, 0, 0,
                      menu_fade_alpha(190, fade));
      draw_shell_rect(dr, chip_cx, y_cy, cw, chip_h, gi->r, gi->g, gi->b,
                      menu_fade_alpha(235, fade));
      NativeTextStyle tok = {0, token_scale, token_scale, 255, 255, 255, 0, 1, 0.0f, 1.0f, 0, 1};
      tok.a = menu_fade_alpha(245, fade);
      draw_native_text_shadowed(gi->token, chip_cx, y_cy - glyph_mid, tok);
    }

    // Verb label to the right of the glyph.
    NativeTextStyle lab = {0, label_scale, label_scale, 232, 238, 248, 0, 0, 0.0f, 1.0f, 0, 1};
    lab.a = menu_fade_alpha(235, fade);
    draw_native_text_shadowed(btns[i].label, x + cw + chip_gap, y_cy - glyph_mid, lab);

    x += cw + chip_gap + label_w[i] + entry_gap;
  }
}

static void draw_worker_text_menu_list(uint64_t worker_tick) {
  const ShellMenu* menu = shell_menu(g_current_menu);
  const uint32_t start = shell_window_start();
  const uint32_t visible_count = shell_visible_count();
  const uint32_t total = shell_item_count();
  const uint32_t selected_index = g_snapshot.selected_index;
  char line[96];

  // Geometry (kept in sync with draw_menu_background) + the open fade/slide so the text
  // animates in lockstep with the chrome.
  const MenuTheme& th = active_theme();
  const float fade = menu_open_fade(worker_tick);
  const float y_off = (1.0f - fade) * 0.012f;
  const float text_x = menu_panel_text_x();
  const float panel_left = text_x - GTAV_MENU_PANEL_PAD_L;
  const float panel_w = menu_panel_width();
  const float value_right = panel_left + panel_w - GTAV_MENU_PANEL_VALUE_PAD;
  const float row0_y = GTAV_MENU_PANEL_ROW0_Y + y_off;
  const float row_h = GTAV_MENU_PANEL_ROW_H;

  const uint32_t selected_row = selected_index >= start ? selected_index - start : 0u;
  draw_menu_background(worker_tick, visible_count, selected_row);
  // Re-anchor the marquee whenever the selection moves (row or page), so a newly focused label
  // starts from its first glyph after the pause.
  if (g_marquee_menu != g_current_menu || g_marquee_index != selected_index ||
      worker_tick < g_marquee_since) {
    g_marquee_menu = g_current_menu;
    g_marquee_index = selected_index;
    g_marquee_since = worker_tick;
  }

  // Title: a breadcrumb path so deep navigation stays legible. Depth 0 (root) is just the menu
  // label. At depth >= 2 prefer the FULL ancestor path (Top > ... > Current) for orientation --
  // e.g. so "City Landmarks" reads as "Self > Teleport > City Landmarks", not just the ambiguous
  // "Teleport > City Landmarks". To stay within the panel width the title already tolerates, the
  // full path is used only when it is no longer than the two-label form (~two longest menu labels
  // + " > "); anything longer falls back to the original always-fits "Parent > Current".
  char crumb[96];
  if (g_menu_depth == 0u) {
    snprintf(crumb, sizeof(crumb), "%s", localized(menu->label));
  } else {
    const ShellMenu* parent = shell_menu(g_menu_stack[g_menu_depth - 1u]);
    const size_t kCrumbMaxChars = 36u;  // ~longest 2-label crumb; bounds the title to today's width
    char full[96];
    size_t n = 0;
    for (uint32_t i = 0; i < g_menu_depth && n < sizeof(full); ++i) {
      const ShellMenu* anc = shell_menu(g_menu_stack[i]);
      n += (size_t)snprintf(full + n, sizeof(full) - n, "%s > ", localized(anc->label));
    }
    if (n < sizeof(full))
      n += (size_t)snprintf(full + n, sizeof(full) - n, "%s", localized(menu->label));
    if (n <= kCrumbMaxChars) {
      snprintf(crumb, sizeof(crumb), "%s", full);
    } else {
      snprintf(crumb, sizeof(crumb), "%s > %s", localized(parent->label), localized(menu->label));
    }
  }
  NativeTextStyle title_style = {0, 0.32f, 0.32f, 235, 242, 255, 245, 0, 0.0f, 1.0f, 0, 0};
  // The title sits on the accent bar: keep it legible on a bright accent (Contrast's amber made the
  // near-white title unreadable on hardware) with the same guard the rows use.
  ensure_text_contrast(&title_style.r, &title_style.g, &title_style.b,
                       theme_luminance(th.accent[0], th.accent[1], th.accent[2]));
  title_style.a = menu_fade_alpha(title_style.a, fade);
  draw_native_text_shadowed(crumb, text_x, GTAV_MENU_PANEL_TITLE_Y + y_off, title_style);

  for (uint32_t row = 0; row < visible_count; ++row) {
    const uint32_t index = start + row;
    const ShellItem* item = &menu->items[index];
    const int selected = index == selected_index;
    const float y = row0_y + row_h * (float)row;
    draw_menu_row(item, selected, text_x, y, value_right, fade, th, worker_tick - g_marquee_since);
  }

  // Footer: selected item's description (left) + position counter (right). On the dark footer
  // strip, so it needs no shadow -- just fade with the panel.
  const float footer_y = row0_y + row_h * (float)visible_count + 0.010f;
  const ShellItem* sel = (selected_index < total) ? &menu->items[selected_index] : nullptr;
  NativeTextStyle desc_style = {0, 0.235f, 0.235f, 185, 205, 235, 225, 0, 0.0f, 1.0f, 0, 1};
  desc_style.a = menu_fade_alpha(desc_style.a, fade);
  // The description gets the width the "n / m" counter leaves; a longer one scrolls (marquee,
  // anchored to the selection like the row label) instead of running into the counter.
  line[0] = '\0';
  if (total) {
    snprintf(line, sizeof(line), "%u / %u", (unsigned)(selected_index + 1u), (unsigned)total);
  }
  const char* desc = localized(item_description(sel));
  if (desc[0]) {
    const float counter_w = line[0] ? menu_text_width(line, desc_style.scale_x) + 0.010f : 0.0f;
    char desc_buf[160];
    const char* fitted =
        menu_fit_text(desc_buf, sizeof(desc_buf), desc, desc_style.scale_x,
                      value_right - counter_w - text_x, 1, worker_tick - g_marquee_since);
    draw_native_text_line(fitted, text_x, footer_y, desc_style);
  }
  if (total) {
    NativeTextStyle counter_style = {0,   0.235f, 0.235f, 185,         205, 235,
                                     225, 0,      text_x, value_right, 2,   1};
    counter_style.a = menu_fade_alpha(counter_style.a, fade);
    draw_native_text_line(line, text_x, footer_y, counter_style);
  }

  // The per-row controller-verb legend now renders as a native-style instructional-button bar along
  // the bottom-right of the screen (draw_instructional_bar), called from worker_text_overlay.
}

#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
// Emit a preview-state status event, but only when the state actually changes (model / dict /
// texture / loaded / drawn), so the log shows each distinct hover + transition without flooding.
// The "reason" makes a blank card self-explanatory on hardware: no-mapping (vehicle absent from
// the preview registry), streaming (mapped dict not yet resident), or drawn.
static void report_vehicle_preview(const char* model, const char* dict, const char* texture,
                                   int loaded, int drawn) {
  const char* reason = drawn ? "drawn" : (!dict[0] ? "no-mapping" : "streaming");
  char crumb[160];
  snprintf(crumb, sizeof(crumb), "model=%s dict=%s tex=%s loaded=%d %s", model[0] ? model : "-",
           dict[0] ? dict : "-", texture[0] ? texture : "-", loaded, reason);
  static char last[160];
  if (strncmp(crumb, last, sizeof(last)) == 0) return;
  snprintf(last, sizeof(last), "%s", crumb);
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "vehicle preview %s", crumb);
}

#if GTAV_MENU_ENABLE_CUSTOM_PACKS && GTAV_MENU_PHASE_DRAW_LIST
// CUSTOM_STREAM=1 stock-texture card (roadmap P1). Visibility-independent and centred, so the
// hardware photo shows the streamed sprite whether or not the menu is open. It is added straight
// to the phase list rather than through draw_shell_sprite, which records the one dict the vehicle
// preview's release fence tracks. Returns 1 when the card is part of the list being built.
int render_custom_texture_card(void) {
  const char* dict = nullptr;
  const char* texture = nullptr;
  uint32_t width = 0, height = 0;
  if (!g_phase_draw_builder || !g_table.draw_sprite) return 0;
  if (!gtav_features_custom_card(&dict, &texture, &width, &height)) return 0;
  // Keep the texture's pixel aspect on a 16:9 screen.
  const float card_w = 0.30f;
  const float card_h = card_w * (16.0f / 9.0f) * ((float)height / (float)width);
  if (gtav_menu_draw_list_add_rect(g_phase_draw_builder, 0.5f, 0.5f, card_w + 0.008f,
                                   card_h + 0.014f, 0, 0, 0, 200) != 0 ||
      gtav_menu_draw_list_add_sprite(g_phase_draw_builder, dict, texture, 0.5f, 0.5f, card_w,
                                     card_h, 0.0f, 255, 255, 255, 255, 0, 0) != 0) {
    g_phase_draw_build_failed = 1;
    return 0;
  }
  return 1;
}
#endif

// Vehicle preview card: a 16:9 thumbnail of the highlighted vehicle, drawn beside the menu
// panel. On a 16:9 screen, equal normalized width/height yields a 16:9 image in pixels
// (img_w*screenW / img_h*screenH == screenW/screenH == 16/9). Shows the streamed sprite once the
// game-thread streamer reports the dict resident AND the vehicle has a verified registry mapping;
// otherwise a placeholder card (no mapping, or the dict still streaming). Caption below the card.
static void draw_vehicle_preview(uint64_t worker_tick) {
  if (!g_preview_model[0]) return;  // set only while hovering a spawn row
  const uint64_t dr = g_table.draw_rect;
  if (!dr) return;  // need chrome for the card/placeholder backing
  const MenuTheme& th = active_theme();
  const float fade = menu_open_fade(worker_tick);
  const float text_x = menu_panel_text_x();
  const float panel_left = text_x - GTAV_MENU_PANEL_PAD_L;
  const float panel_w = menu_panel_width();
  const float img_w = 0.20f;  // == img_h -> 16:9 in pixels on a 16:9 screen
  const float img_h = 0.20f;
  const float gap = 0.014f;
  // Sit beside the panel on whichever side has room: a left-anchored panel puts the preview to
  // its right, the default right-anchored panel puts it to the left.
  const float img_cx = (text_x < 0.5f) ? (panel_left + panel_w + gap + img_w * 0.5f)
                                       : (panel_left - gap - img_w * 0.5f);
  const float img_top = GTAV_MENU_PANEL_ROW0_Y;  // top-align with the first menu row
  const float img_cy = img_top + img_h * 0.5f;
  // Backing border + card.
  draw_shell_rect(dr, img_cx, img_cy, img_w + 0.006f, img_h + 0.008f, 0, 0, 0,
                  menu_fade_alpha(170, fade));
  // Draw the sprite ONLY for a verified mapping whose dict is resident: a mapped entry guarantees
  // a non-empty (dict, texture) from the registry, and the streamer confirms the dict loaded.
  // Without a mapping we never call DRAW_SPRITE with a guessed model/model pair (that renders the
  // white card), so unmapped vehicles fall back cleanly to the placeholder.
  const uint64_t ds = g_table.draw_sprite;
  const char* dict = gtav_features_preview_dict();
  const char* texture = gtav_features_preview_texture();
  const int loaded = gtav_features_preview_texture_loaded();
  // Draw ONLY when the game thread confirmed (via GET_TEXTURE_RESOLUTION) that this exact
  // (dict, texture) actually exists with a non-zero size. A model-named dict can load yet not
  // contain the texture we ask for (res 0x0) -> DRAW_SPRITE would render a white quad. Gating on
  // a real resolution makes the white card structurally impossible and the registry
  // self-correcting: a wrong (dict, texture) row simply falls back to the placeholder.
  const int has_texture = gtav_features_preview_res_w() > 0u;
  const int draw_sprite = ds && g_preview_entry && loaded && has_texture && dict[0] && texture[0];
  if (draw_sprite) {
    // DRAW_SPRITE(dict, name, cx, cy, w, h, heading, r, g, b, a, p11, p12). dict and name come
    // from the verified registry and are independent (name need not equal dict).
    draw_shell_sprite(ds, dict, texture, img_cx, img_cy, img_w, img_h, 0.0f, 255, 255, 255,
                      menu_fade_alpha(255, fade), 0, 0);
  } else {
    // Placeholder while a mapped dict streams in, or permanently for a vehicle with no mapping.
    draw_shell_rect(dr, img_cx, img_cy, img_w, img_h, th.panel[0], th.panel[1], th.panel[2],
                    menu_fade_alpha(th.panel[3], fade));
    if (text_native_ready()) {
      NativeTextStyle ph = {0, 0.30f, 0.30f, 190, 198, 210, menu_fade_alpha(210, fade),
                            1, 0.0f,  1.0f,  0,   1};
      draw_native_text_shadowed("No preview", img_cx, img_cy - 0.012f, ph);
      // Mapped vehicle whose (dict, texture) did not resolve on this build (e.g. a Legacy->Enhanced
      // dict rename): show the dict name so it can be corrected in the TSV. Never shown for
      // unmapped rows or working previews, so it stays out of the way in the common cases.
      // (Investigation aid.)
      if (g_preview_entry && dict[0]) {
        NativeTextStyle miss = {0, 0.20f, 0.20f, 235, 170, 90, menu_fade_alpha(220, fade),
                                1, 0.0f,  1.0f,  0,   1};
        draw_native_text_shadowed(dict, img_cx, img_cy + 0.020f, miss);
      }
    }
  }
  // Caption: the registry caption (vehicle label) under the card, falling back to the model name.
  if (text_native_ready()) {
    const char* caption = gtav_features_preview_caption();
    if (!caption[0]) caption = g_preview_model;
    NativeTextStyle cap = {0, 0.26f, 0.26f, 225, 230, 240, menu_fade_alpha(235, fade),
                           1, 0.0f,  1.0f,  0,   1};
    draw_native_text_shadowed(caption, img_cx, img_cy + img_h * 0.5f + 0.006f, cap);
  }
  // Debug breadcrumb (worker-side status is allowed): report the preview state whenever it
  // changes, so on-hardware verification can see model / dict / texture / loaded and WHY a card
  // is blank (no registry mapping vs the mapped dict not yet streamed vs drawn).
  report_vehicle_preview(g_preview_model, dict, texture, loaded, draw_sprite);
}
#endif

void worker_text_overlay(uint64_t worker_tick, int visible) {
  if (!visible) return;
  if (!text_native_ready()) return;
  // No per-frame draw cap on the VISIBLE panel: an open menu must be re-submitted every
  // eligible tick or GTA's one-shot text buffer leaves a blank frame (reads as flicker). An
  // earlier per-tick draw budget predated the proven over-render lane and could starve a
  // visible menu to nothing, so it was removed; the panel re-renders every eligible tick.
  // Runtime-tunable cadence (see g_render_interval / SET_RENDER_INTERVAL).
  if (g_render_interval > 1u && (worker_tick % g_render_interval) != 0) return;

  if (!g_reported_worker_text_overlay) {
    g_reported_worker_text_overlay = 1;
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE,
                       "worker text menu first draw begin=0x%llx add=0x%llx end=0x%llx",
                       (unsigned long long)g_table.begin_text_command_display_text,
                       (unsigned long long)g_table.add_text_component_substring_player_name,
                       (unsigned long long)g_table.end_text_command_display_text);
  }

  draw_worker_text_menu_list(worker_tick);
#if GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_NATIVE_FEATURES
  draw_vehicle_preview(worker_tick);
#endif
  // Native-style instructional-button bar (bottom-right): the focused row's controller verbs.
  draw_instructional_bar(worker_tick, selected_item());

  ++g_worker_text_overlay_draws;
  if (g_worker_text_overlay_draws <= 3u || (g_worker_text_overlay_draws % 60u) == 0) {
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_BRIDGE, "worker text menu draw=%u item=%s",
                       g_worker_text_overlay_draws, selected_label());
  }
}
#else
void worker_text_overlay(uint64_t worker_tick, int visible) {
  (void)worker_tick;
  (void)visible;
}
#endif

// Estimate the game frame rate from GET_FRAME_COUNT / GET_GAME_TIMER deltas, refreshed
// about twice a second so the readout is steady rather than jittery. Returns 0 until it
// has two samples (or when the timer natives are absent).
[[maybe_unused]] static float hud_estimate_fps() {
  static uint32_t s_last_ms;
  static uint32_t s_last_frames;
  static float s_fps;
  if (!g_table.get_frame_count || !g_table.get_game_timer) return 0.0f;
  uint32_t now_ms = invoke_return<uint32_t>(g_table.get_game_timer);
  uint32_t frames = invoke_return<uint32_t>(g_table.get_frame_count);
  if (s_last_ms == 0u) {
    s_last_ms = now_ms;
    s_last_frames = frames;
    return 0.0f;
  }
  uint32_t dms = now_ms - s_last_ms;
  if (dms >= 500u) {
    uint32_t dframes = frames - s_last_frames;
    if (dms > 0u) s_fps = (float)dframes * 1000.0f / (float)dms;
    s_last_ms = now_ms;
    s_last_frames = frames;
  }
  return s_fps;
}

// Draw the HUD info overlay (speed/coords/heading/FPS) at the top-left, using the same
// proven text lane as the menu. Runs every render tick REGARDLESS of menu visibility,
// so it stays up while the panel is closed. Self-guards: no text natives or HUD master
// off -> no-op. Drawing is independent of the menu panel so the two never clip.
[[maybe_unused]] void render_hud_overlay(uint64_t worker_tick) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (!text_native_ready()) return;
  if (g_render_interval > 1u && (worker_tick % g_render_interval) != 0) return;
  GtavHudReadout hud;
  if (!gtav_features_hud_readout(&hud)) return;  // master toggle off

  const float x = 0.015f;
  float y = 0.020f;
  const float line_h = 0.028f;
  char line[64];
  // Off-white, drop-shadowed, left-justified -- legible over arbitrary scenes.
  NativeTextStyle style = {0, 0.32f, 0.32f, 235, 242, 255, 245, 0, 0.0f, 1.0f, 0, 1};

  if (hud.show_speedo && hud.in_vehicle) {
    if (g_speedometer_layout == 1u) {
      NativeTextStyle speed_style = {0, 0.38f, 0.38f, 255, 255, 255, 245, 0, 0.0f, 1.0f, 0, 1};
      NativeTextStyle unit_style = {0, 0.22f, 0.22f, 190, 202, 220, 235, 0, 0.0f, 1.0f, 0, 1};
      snprintf(line, sizeof(line), "%d", (int)(hud.speed_kmh + 0.5f));
      draw_native_text_line(line, 0.880f, 0.875f, speed_style);
      draw_native_text_line("km/h", 0.880f, 0.905f, unit_style);
    } else {
      snprintf(line, sizeof(line), "%d km/h", (int)(hud.speed_kmh + 0.5f));
      draw_native_text_line(line, x, y, style);
      y += line_h;
    }
  }
  if (hud.show_coords) {
    snprintf(line, sizeof(line), "X %.1f  Y %.1f  Z %.1f", hud.x, hud.y, hud.z);
    draw_native_text_line(line, x, y, style);
    y += line_h;
    snprintf(line, sizeof(line), "HDG %d", (int)(hud.heading + 0.5f));
    draw_native_text_line(line, x, y, style);
    y += line_h;
  }
  if (hud.show_fps) {
    float fps = hud_estimate_fps();
    if (fps > 0.0f) {
      snprintf(line, sizeof(line), "FPS %d", (int)(fps + 0.5f));
      draw_native_text_line(line, x, y, style);
      y += line_h;
    }
  }
  if (hud.show_distance) {
    if (hud.has_waypoint) {
      snprintf(line, sizeof(line), "WP %dm", (int)(hud.distance_m + 0.5f));
    } else {
      snprintf(line, sizeof(line), "WP --");
    }
    draw_native_text_line(line, x, y, style);
    y += line_h;
  }
#else
  (void)worker_tick;
#endif
}

// Draw the Zombie Outbreak survival HUD: a compact wave/kills/remaining stack at the top-right
// (clear of the top-left info overlay), plus a centred banner during the wave-cleared breather
// and on game over. Same proven text lane as the info HUD; runs every render tick regardless of
// menu visibility, self-guards on text natives, and only draws while Zombie Outbreak is the
// active minigame. Worker-safe: reads the survival snapshot, never a getter native.
[[maybe_unused]] void render_zombie_hud(uint64_t worker_tick) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (!text_native_ready()) return;
  if (g_render_interval > 1u && (worker_tick % g_render_interval) != 0) return;
  GtavZombieReadout z;
  if (!gtav_features_zombie_readout(&z) || !z.active) return;

  // Top-right stack, right-justified to the screen edge (wrap_start..wrap_end = 0.70..0.985).
  const float wrap_start = 0.70f;
  const float wrap_end = 0.985f;
  float y = 0.020f;
  const float line_h = 0.030f;
  char line[64];
  // Blood-red title, then off-white stat lines -- both drop-shadowed for legibility.
  const NativeTextStyle title = {0, 0.42f, 0.42f, 220, 50, 50, 245, 0, wrap_start, wrap_end, 2, 1};
  const NativeTextStyle stat = {0, 0.34f, 0.34f, 235, 242, 255, 245, 0, wrap_start, wrap_end, 2, 1};
  draw_native_text_line("ZOMBIE OUTBREAK", wrap_start, y, title);
  y += line_h;
  snprintf(line, sizeof(line), "WAVE %u", z.wave);
  draw_native_text_line(line, wrap_start, y, stat);
  y += line_h;
  snprintf(line, sizeof(line), "KILLS %u", z.kills);
  draw_native_text_line(line, wrap_start, y, stat);
  y += line_h;
  snprintf(line, sizeof(line), "LEFT %u", z.remaining);
  draw_native_text_line(line, wrap_start, y, stat);

  // Centred banners for the between-wave breather and game over (SET_TEXT_CENTRE at x = 0.5).
  if (z.state == GTAV_ZOMBIE_STATE_INTERMISSION) {
    const NativeTextStyle banner = {0, 0.70f, 0.70f, 255, 190, 60, 245, 1, 0.0f, 1.0f, 0, 1};
    snprintf(line, sizeof(line), "WAVE %u CLEARED", z.wave);
    draw_native_text_line(line, 0.5f, 0.150f, banner);
  } else if (z.state == GTAV_ZOMBIE_STATE_GAMEOVER) {
    const NativeTextStyle banner = {0, 0.95f, 0.95f, 220, 40, 40, 250, 1, 0.0f, 1.0f, 0, 1};
    const NativeTextStyle sub = {0, 0.50f, 0.50f, 235, 242, 255, 245, 1, 0.0f, 1.0f, 0, 1};
    draw_native_text_line("GAME OVER", 0.5f, 0.420f, banner);
    snprintf(line, sizeof(line), "SURVIVED %u WAVES", z.wave);
    draw_native_text_line(line, 0.5f, 0.520f, sub);
  }
#else
  (void)worker_tick;
#endif
}

// Read-only diagnostics overlay (TOGGLE_DEBUG_OVERLAY): frame-hook health, job-queue
// throughput, resolved-native count, and the explosive/fire-ammo counters. Like the HUD
// overlay it draws independently of the menu panel, so you can toggle it on, CLOSE the
// menu, fire, and watch the weapon-fx counters climb -- the explosive-ammo diagnostic
// workflow. Drawn lower-left to sit clear of a typical HUD. Self-guards on text natives.
[[maybe_unused]] void render_debug_overlay(uint64_t worker_tick) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (!text_native_ready()) return;
  if (g_render_interval > 1u && (worker_tick % g_render_interval) != 0) return;
  GtavDebugStats st;
  if (!gtav_features_debug_stats(&st)) return;  // overlay toggle off

  const float x = 0.015f;
  float y = 0.300f;
  const float line_h = 0.026f;
  char line[64];
  NativeTextStyle style = {0, 0.30f, 0.30f, 235, 242, 255, 245, 0, 0.0f, 1.0f, 0, 1};

  draw_native_text_line("-- DEBUG --", x, y, style);
  y += line_h;
  snprintf(line, sizeof(line), "hook %s calls %u", st.hook_active ? "live" : "off", st.hook_calls);
  draw_native_text_line(line, x, y, style);
  y += line_h;
  snprintf(line, sizeof(line), "jobs run %u drop %u", st.jobs_run, st.jobs_dropped);
  draw_native_text_line(line, x, y, style);
  y += line_h;
  snprintf(line, sizeof(line), "natives %u ready %u", st.native_count, st.native_ready);
  draw_native_text_line(line, x, y, style);
  y += line_h;
  snprintf(line, sizeof(line), "ammo tick %u hit %u fx %u", st.wfx_tick_fired, st.wfx_impact_hit,
           st.wfx_effect_requested);
  draw_native_text_line(line, x, y, style);
  y += line_h;
  // Impact coord the ammo tick last read: sane values near the player => impact native
  // good; 0/0/0 or absurd values => impact native (0x199ded0) wrong. The bisection key.
  snprintf(line, sizeof(line), "imp %.1f %.1f %.1f", st.wfx_last_x, st.wfx_last_y, st.wfx_last_z);
  draw_native_text_line(line, x, y, style);
  y += line_h;
  // Gun toolkit bisection: t=tick alive, fire=R2 seen, ray=aim hit, fx=effect native fired.
  // The first counter that stops advancing pinpoints the broken stage; ghit shows the hit point.
  snprintf(line, sizeof(line), "gun t %u fire %u ray %u fx %u", st.gun_tick_fired,
           st.gun_fire_detected, st.gun_raycast_hit, st.gun_effect_applied);
  draw_native_text_line(line, x, y, style);
  y += line_h;
  snprintf(line, sizeof(line), "ghit %.1f %.1f %.1f", st.gun_last_x, st.gun_last_y, st.gun_last_z);
  draw_native_text_line(line, x, y, style);
  y += line_h;
  snprintf(line, sizeof(line), "act %u res %u", st.last_action, st.last_result);
  draw_native_text_line(line, x, y, style);
  // Script-global watch: one line per baked global, showing its live value (n/a until the
  // block pool is up). Empty unless this is a GTAV_MENU_ENABLE_SCRIPT_GLOBALS build with the
  // base anchor set, so it costs a render line only where it is meaningful.
  for (uint32_t i = 0; i < st.sg_watch_count && i < GTAV_DEBUG_GLOBAL_WATCH_MAX; ++i) {
    y += line_h;
    if (st.sg_watch_valid[i]) {
      snprintf(line, sizeof(line), "g[%u] = %d", st.sg_watch_index[i], st.sg_watch_value[i]);
    } else {
      snprintf(line, sizeof(line), "g[%u] = n/a", st.sg_watch_index[i]);
    }
    draw_native_text_line(line, x, y, style);
  }
#else
  (void)worker_tick;
#endif
}

// Draw the interactive object-placement HUD: a compact centred stack of control hints + the
// live object pose, shown only while move mode is engaged. Same proven text lane as the other
// overlays; runs every render tick regardless of menu visibility (the menu is hidden during
// move mode), self-guards on the text natives, and is a no-op unless move mode is active.
// Worker-safe: reads the move readout snapshot, never a getter native.
[[maybe_unused]] void render_object_move_overlay(uint64_t worker_tick) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (!text_native_ready()) return;
  if (g_render_interval > 1u && (worker_tick % g_render_interval) != 0) return;
  GtavObjectMoveReadout mv;
  if (!gtav_features_object_move_readout(&mv) || !mv.active) return;

  const float x = 0.5f;  // centred at the top, clear of the top-left HUD and top-right zombie HUD
  float y = 0.040f;
  const float line_h = 0.030f;
  char line[80];
  // Amber title, off-white hint/pose lines -- centred and drop-shadowed for legibility.
  const NativeTextStyle title = {0, 0.42f, 0.42f, 255, 190, 60, 245, 1, 0.0f, 1.0f, 0, 1};
  const NativeTextStyle hint = {0, 0.30f, 0.30f, 235, 242, 255, 235, 1, 0.0f, 1.0f, 0, 1};

  draw_native_text_line("PLACE OBJECT", x, y, title);
  y += line_h + 0.004f;
  // Status: sub-mode (+ aim distance / snap) and the edit-target position in the live roster.
  if (mv.aim_mode) {
    snprintf(line, sizeof(line), "AIM  %.1fm%s    Object %u/%u", (double)mv.aim_dist,
             mv.snap_mode ? "  SNAP" : "", mv.sel_index, mv.sel_count);
  } else {
    snprintf(line, sizeof(line), "FREE MOVE%s    Object %u/%u",
             mv.ground_lock ? "  GROUND-LOCK" : "", mv.sel_index, mv.sel_count);
  }
  draw_native_text_line(line, x, y, hint);
  y += line_h;
  // Movement hints depend on the sub-mode.
  if (mv.aim_mode) {
    draw_native_text_line("Look to aim    L1/R1 Distance", x, y, hint);
    y += line_h;
  } else {
    draw_native_text_line("LStick Move    RStick Camera", x, y, hint);
    y += line_h;
    draw_native_text_line("L1/R1 Spin    L2/R2 Height", x, y, hint);
    y += line_h;
    if (mv.can_rotate3) {
      draw_native_text_line("Hold Duck: L1/R1 Roll  L2/R2 Pitch", x, y, hint);
      y += line_h;
    }
  }
  // Selection + the aim sub-mode + ground-lock toggles (only hint the ones whose natives resolved).
  if (mv.aim_avail) {
    draw_native_text_line("DPad L/R Select    Up Aim    Dn Ground-Lock", x, y, hint);
  } else {
    draw_native_text_line("DPad L/R Select    Dn Ground-Lock", x, y, hint);
  }
  y += line_h;
  draw_native_text_line("Square Ground    Triangle Dup    L3 Delete", x, y, hint);
  y += line_h;
  draw_native_text_line("Sprint Coarse    Cross Place    Circle Cancel", x, y, hint);
  y += line_h;
  snprintf(line, sizeof(line), "X %.2f  Y %.2f  Z %.2f", (double)mv.x, (double)mv.y, (double)mv.z);
  draw_native_text_line(line, x, y, hint);
  y += line_h;
  if (mv.can_rotate3) {
    snprintf(line, sizeof(line), "HDG %d  PITCH %d  ROLL %d%s", (int)(mv.heading + 0.5f),
             (int)(mv.pitch + 0.5f), (int)(mv.roll + 0.5f), mv.coarse ? "   COARSE" : "");
  } else {
    snprintf(line, sizeof(line), "HDG %d%s", (int)(mv.heading + 0.5f),
             mv.coarse ? "   COARSE" : "");
  }
  draw_native_text_line(line, x, y, hint);
#else
  (void)worker_tick;
#endif
}

// Free Camera HUD: visibility-independent (the menu is hidden while flying). Free cam has no legend
// of its own, so -- per the "augment" model -- this carries the stick/up-down/exit text while the
// native glyph bar (built in build_free_cam_instr_buttons) shows the same verbs as real glyphs at
// the bottom. Self-guards on the active flag + text natives, so it is a no-op otherwise.
[[maybe_unused]] void render_free_cam_overlay(uint64_t worker_tick) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (!text_native_ready()) return;
  if (g_render_interval > 1u && (worker_tick % g_render_interval) != 0) return;
  if (!gtav_features_free_cam_active()) return;
  const float x = 0.5f;  // centred at the top, matching the object-move legend
  float y = 0.040f;
  const float line_h = 0.030f;
  const NativeTextStyle title = {0, 0.42f, 0.42f, 255, 190, 60, 245, 1, 0.0f, 1.0f, 0, 1};
  const NativeTextStyle hint = {0, 0.30f, 0.30f, 235, 242, 255, 235, 1, 0.0f, 1.0f, 0, 1};
  draw_native_text_line("FREE CAMERA", x, y, title);
  y += line_h + 0.004f;
  draw_native_text_line("LStick Move    RStick Look", x, y, hint);
  y += line_h;
  draw_native_text_line("Cross Up    Duck Down    Sprint Boost", x, y, hint);
  y += line_h;
  draw_native_text_line("Circle Exit", x, y, hint);
#else
  (void)worker_tick;
#endif
}

// Draw the transient toast/confirmation stack bottom-centre, using the same proven
// text lane as the menu/HUD. Runs every render tick REGARDLESS of menu visibility so
// confirmations show with the panel closed. Bottom-centre clears the menu panel (right
// column x~0.736-0.929) and the HUD overlay (top-left). Self-guards: no text natives ->
// no-op; expiry is checked against the live worker_tick so toasts never freeze.
//
// Each pill is sized to hug its message: there is no text-width native available, so the
// width is summed from the per-glyph kGlyphAdvance table (1/100 em) * scale * kEmWidth.
// This tracks the proportional font far better than a flat per-char estimate, so narrow
// ("Saved") and wide ("Weapons unlocked") messages both fit snugly. The dark translucent
// panel uses the menu's layered-border look (a larger dark rect behind the fill) with a
// status-coloured accent bar down the left edge and near-white, left-justified text. Long
// messages auto-shrink their scale to stay one line; every toast fades in/out (and slides
// up slightly on entry) by ramping alpha over its lifetime -- the only continuously
// variable channel DRAW_RECT/text expose.
[[maybe_unused]] void render_toasts(uint64_t worker_tick) {
#if GTAV_MENU_ENABLE_TOASTS && GTAV_MENU_ENABLE_NATIVE_FEATURES
  if (!text_native_ready()) return;
  if (g_render_interval > 1u && (worker_tick % g_render_interval) != 0) return;
  const uint64_t draw_rect =
      g_draw_rect_call_override ? g_draw_rect_call_override : g_table.draw_rect;

  const float cx = 0.5f;           // the stack column is centred; pills share its left edge
  const float base_scale = 0.30f;  // matches the menu label scale
  // em width: glyph advance (1/100 em) * scale * kEmWidth. Calibrated with the menu rows' ruler
  // (kMenuTextEm, hardware screenshots); the old 0.042 sized pills ~2.2x too wide and shrank
  // long messages that fit.
  const float kEmWidth = 0.020f;
  const float kMaxTextW = 0.34f;   // cap the text area; longer text shrinks to fit
  const float kMinScale = 0.20f;   // readability floor for very long messages
  const float kMinPanelW = 0.14f;  // floor so short toasts ("Saved") aren't tiny stubs
  const float left_margin = 0.006f;
  const float accent_w = 0.006f;
  const float gap = 0.008f;  // accent bar -> text gap
  const float right_pad = 0.012f;
  const float pad_total = left_margin + accent_w + gap + right_pad;
  const float panel_h = 0.038f;
  const float glyph_mid = 0.012f;  // half glyph height -> vertical text centring
  const float step = 0.046f;       // vertical spacing between stacked pills
  // Fade ramps (worker ticks). 12 + 18 == 30 == the minimum toast lifetime, so even the
  // shortest toast reaches full opacity. With g_render_interval > 1 the renderer samples
  // only every Nth tick, so the ramp looks steppier but stays correct.
  const uint64_t kFadeIn = GTAV_MENU_TICKS_60(12u);
  const uint64_t kFadeOut = GTAV_MENU_TICKS_60(18u);
  float y = 0.85f;  // newest toast sits lowest; older stack upward

  for (uint32_t i = 0; i < GTAV_TOAST_SLOTS; ++i) {
    // Iterate newest -> oldest for a stable bottom-up stack.
    const uint32_t idx = (g_toast_head + GTAV_TOAST_SLOTS - 1u - i) % GTAV_TOAST_SLOTS;
    Toast* t = &g_toasts[idx];
    if (!t->active) continue;
    if (worker_tick >= t->expire_tick) {
      t->active = 0;
      continue;
    }

    // Coalesced repeats render with a "(xN)" suffix so a mashed action reads as one event.
    char disp[GTAV_TOAST_TEXT_LEN + 12];
    if (t->repeat > 1u) {
      snprintf(disp, sizeof(disp), "%s (x%u)", t->text, (unsigned)t->repeat);
    } else {
      snprintf(disp, sizeof(disp), "%s", t->text);
    }

    // Size the pill to the message: sum the proportional per-glyph advances (1/100 em)
    // so the panel hugs the real text, then auto-shrink the scale so long text stays one
    // line. Unmapped / non-ASCII bytes use an average advance (the right-edge wrap clamps
    // any residual overflow anyway).
    uint32_t adv_sum = 0u;  // accumulates in 1/100-em units
    for (const char* p = disp; *p; ++p) {
      const uint8_t c = (uint8_t)*p;
      adv_sum += (c < 128u) ? kGlyphAdvance[c] : 90u;
    }
    float scale = base_scale;
    float text_w = (float)adv_sum * 0.01f * scale * kEmWidth;
    if (text_w > kMaxTextW) {
      scale = base_scale * (kMaxTextW / text_w);
      if (scale < kMinScale) scale = kMinScale;
      text_w = kMaxTextW;
    }
    float panel_w = text_w + pad_total;
    if (panel_w < kMinPanelW) panel_w = kMinPanelW;
    if (panel_w > kMaxTextW + pad_total) panel_w = kMaxTextW + pad_total;
    // Left-aligned stack: every pill starts where the widest one would (the column stays centred
    // as a whole), and only the width follows the message (user request).
    const float panel_left = cx - (kMaxTextW + pad_total) * 0.5f;
    const float pill_cx = panel_left + panel_w * 0.5f;  // DRAW_RECT takes the centre

    // Fade in over the first kFadeIn ticks, out over the last kFadeOut, full opacity
    // between. The guards keep elapsed/remaining from underflowing the unsigned counter.
    const uint64_t elapsed = (worker_tick > t->birth_tick) ? (worker_tick - t->birth_tick) : 0u;
    const uint64_t remaining = (t->expire_tick > worker_tick) ? (t->expire_tick - worker_tick) : 0u;
    float fade = 1.0f;
    if (elapsed < kFadeIn) fade = (float)elapsed / (float)kFadeIn;
    if (remaining < kFadeOut) {
      const float out = (float)remaining / (float)kFadeOut;
      if (out < fade) fade = out;  // min() so short-lived toasts still fade cleanly
    }
    if (fade < 0.0f) fade = 0.0f;
    if (fade > 1.0f) fade = 1.0f;
    // Subtle slide-up on entry only (exit slide fights the stack offset).
    const float y_off = (elapsed < kFadeIn) ? (1.0f - fade) * 0.012f : 0.0f;
    const float yt = y + y_off;

    if (draw_rect) {
      // Layered border (a larger dark rect behind the fill, matching the menu chrome),
      // the dark translucent panel, then the status-coloured left accent bar. Every alpha
      // is scaled by fade so the toast animates in and out.
      draw_shell_rect(draw_rect, pill_cx, yt, panel_w + 0.005f, panel_h + 0.006f, 0, 0, 0,
                      (int)(150.0f * fade));
      draw_shell_rect(draw_rect, pill_cx, yt, panel_w, panel_h, 12, 14, 20, (int)(220.0f * fade));
      const float accent_x = panel_left + left_margin + accent_w * 0.5f;
      draw_shell_rect(draw_rect, accent_x, yt, accent_w, panel_h - 0.010f, t->r, t->g, t->b,
                      (int)(255.0f * fade));
    }

    // Near-white, left-justified text; wrap bounds clamp the right edge.
    const float text_x = panel_left + left_margin + accent_w + gap;
    NativeTextStyle style = {0,
                             scale,
                             scale,
                             235,
                             242,
                             255,
                             (int)(255.0f * fade),
                             0,
                             text_x,
                             panel_left + panel_w - right_pad,
                             0,
                             1};
    draw_native_text_line(disp, text_x, yt - glyph_mid, style);
    y -= step;
  }
#else
  (void)worker_tick;
#endif
}

}  // namespace bridge
}  // namespace gtavmenu
