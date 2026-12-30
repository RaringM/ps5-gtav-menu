// What features.cpp and custom_packs.cpp (the custom-pack lane, features/custom_*.inc) share: the
// build configuration, the feature-native table g_n, the result state and its ok / failed /
// unavailable helpers, the native-invoke helpers, and the functions one translation unit calls in
// the other. Both include it first. The toggle and menu state only features.cpp uses is in
// features_state.hpp.
#pragma once

#include "gtavmenu/features.h"

#include "gtavmenu/abi.h"
#include "gtavmenu/custom_assets.h"
#include "gtavmenu/custom_pack_checks.h"
#include "gtavmenu/feature_catalog.h"
#include "gtavmenu/feature_profile.h"
#include "gtavmenu/joaat.h"
#include "gtavmenu/localization.h"
#include "gtavmenu/log.h"
#include "gtavmenu/menu_draw_list.h"
#include "gtavmenu/pad_input.h"
#include "gtavmenu/rootdir.h"
#include "gtavmenu/scene_map.h"
#include "gtavmenu/script_globals.h"
#include "gtavmenu/sha256.h"
#include "gtavmenu/status.h"
#include "gtavmenu/strutil.h"
#include "gtavmenu/tls_layout.h"

#if defined(__PROSPERO__) || defined(__ORBIS__)
#include <dirent.h>
#endif
#if defined(__PROSPERO__)
#include <pthread.h>

// The target SDK's libkernel stubs export this platform spelling, while its declared
// pthread_get_name_np wrapper is absent from the link stubs.
extern "C" int scePthreadGetname(pthread_t thread, char* name);
#endif

#ifndef GTAV_MENU_ENABLE_FRAME_HOOK
#define GTAV_MENU_ENABLE_FRAME_HOOK 0
#endif
// Native gameplay features re-assert the held toggles (god mode, vehicle toggles, movement
// multipliers, ...) every tick, and those natives walk LIVE engine entities -- only safe on
// the game/script thread, reached via the frame hook (apply_held_toggles ->
// reassert_toggles_game_thread). Without the frame hook the only place left to run them is the
// scePad worker, the documented intermittent-SIGSEGV lane (see the gtav_features_worker_tick
// fallback below). Make the *accidental* native-features-without-hook build a hard error rather
// than a console crash; set GTAV_MENU_ALLOW_WORKER_REASSERT=1 to opt into the worker lane
// deliberately (legacy diagnostics only).
#ifndef GTAV_MENU_ALLOW_WORKER_REASSERT
#define GTAV_MENU_ALLOW_WORKER_REASSERT 0
#endif
#if GTAV_MENU_ENABLE_NATIVE_FEATURES && !GTAV_MENU_ENABLE_FRAME_HOOK && \
    !GTAV_MENU_ALLOW_WORKER_REASSERT
#error \
    "Native gameplay features need the game-thread frame hook (GTAV_MENU_ENABLE_FRAME_HOOK): " \
    "without it the held-toggle re-assertions run on the scePad worker (apply_held_toggles), " \
    "the documented intermittent-SIGSEGV lane. Build the feature-menu frame-hook target, or set " \
    "GTAV_MENU_ALLOW_WORKER_REASSERT=1 to opt into the worker lane deliberately."
#endif
#ifndef GTAV_FEATURES_SKIP_PROFILE_LOAD
#define GTAV_FEATURES_SKIP_PROFILE_LOAD 0
#endif
#ifndef GTAV_FEATURES_SKIP_FRAME_HOOK_SETUP
#define GTAV_FEATURES_SKIP_FRAME_HOOK_SETUP 0
#endif
#if GTAV_MENU_ENABLE_FRAME_HOOK
#include "gtavmenu/frame_hook.h"
#include "gtavmenu/patch_broker.h"
// Per-frame native handler to trampoline for main-thread execution. Default is
// GET_VEHICLE_PED_IS_IN (0x18c8060), whose register-save prologue is
// trampoline-safe (see the gtav-mainthread-native-execution note).
#ifndef GTAV_MENU_FRAME_HOOK_TARGET
#define GTAV_MENU_FRAME_HOOK_TARGET 0x18c8060ull
#endif
// External install: the .text patch is delivered by ps5debug's kernel write, not
// in-process. Off by default (in-process detour).
#ifndef GTAV_FRAME_HOOK_EXTERNAL_INSTALL
#define GTAV_FRAME_HOOK_EXTERNAL_INSTALL 0
#endif
#ifndef GTAV_MENU_DEFAULT_TARGET_ID
#define GTAV_MENU_DEFAULT_TARGET_ID "GTAV_PS5_SAFE_PROBE"
#endif
#endif

// Declared in gtavmenu/menu.h; the frame-hook game-thread tick calls back so the
// hook-side telemetry counter (hookSideTicks) and the native-bridge canary update.
extern "C" void gtav_menu_frame_tick(void);

// 1 = only spawn models that are already resident; never request a cold one. Production builds
// pass 0 (make/flags.mk): cold requests stream and spawn on the ptrace-free inject lane. The
// stuck streaming ring once blamed on them came from the old ptrace attach. The default here
// stays 1, so a build that omits the production flags stays conservative.
#ifndef GTAV_MENU_STREAM_RESIDENT_ONLY
#define GTAV_MENU_STREAM_RESIDENT_ONLY 1
#endif

// Vehicle-spawner image preview (default off; built via GTAV_MENU_ENABLE_VEHICLE_PREVIEW=1).
// Streams the highlighted vehicle's website thumbnail on the game-thread frame-hook drain. The
// renderer submits DRAW_SPRITE directly on the legacy lane or through the immutable phase list.
#ifndef GTAV_MENU_ENABLE_VEHICLE_PREVIEW
#define GTAV_MENU_ENABLE_VEHICLE_PREVIEW 0
#endif

#ifndef GTAV_MENU_ENABLE_EFFECTS
#define GTAV_MENU_ENABLE_EFFECTS 1
#endif

#ifndef GTAV_MENU_ENABLE_VEHICLE_CLASSES
#define GTAV_MENU_ENABLE_VEHICLE_CLASSES 1
#endif

// Runtime pack lane, one release flag (make CUSTOM_PACKS): the custom-asset engine layer
// (features/custom_engine.inc), features/custom_rpf.inc and its custom_pack_*.inc fragments. Its
// engine steps run on the game thread from the frame hook; the streaming natives come with vehicle
// preview, the pack card draws through the phase draw list, and klog breadcrumbs survive a crash.
#ifndef GTAV_MENU_ENABLE_CUSTOM_PACKS
#define GTAV_MENU_ENABLE_CUSTOM_PACKS 0
#endif
// The engine half of the pack lane: archive registration, data files, maps, labels and the store
// census on the target's GTAV_LANE_* addresses. 0 builds the engine-less shell: descriptors and
// selection on platform file IO, and only rows that are plain natives (places, stock hides, stock
// screen and particle effects). Every engine step then refuses with GTAV_CUSTOM_PACK_ENGINE_REASON.
#ifndef GTAV_MENU_CUSTOM_PACK_ENGINE
#define GTAV_MENU_CUSTOM_PACK_ENGINE 1
#endif
#ifndef GTAV_CUSTOM_PACK_ENGINE_REASON
#define GTAV_CUSTOM_PACK_ENGINE_REASON "needs the custom-pack engine"
#endif
// A worker without a kernel log (GTAV_MENU_HAS_WORKER_KLOG=0: the PS4 one-shot worker, whose host
// reads the control block) leaves these engine-lane needs to its target manifest.
#ifndef GTAV_MENU_HAS_WORKER_KLOG
#define GTAV_MENU_HAS_WORKER_KLOG 1
#endif
#if GTAV_MENU_ENABLE_CUSTOM_PACKS && GTAV_MENU_CUSTOM_PACK_ENGINE && GTAV_MENU_HAS_WORKER_KLOG && \
    !(GTAV_MENU_ENABLE_VEHICLE_PREVIEW && GTAV_MENU_ENABLE_FRAME_HOOK &&                          \
      GTAV_MENU_PHASE_DRAW_LIST && GTAV_MENU_ENABLE_WORKER_KLOG)
#error "CUSTOM_PACKS requires vehicle preview, the frame hook, the phase draw list and worker klog"
#endif
// The shell's rows run on the frame-hook drain; it needs no klog, preview or phase list.
#if GTAV_MENU_ENABLE_CUSTOM_PACKS && !GTAV_MENU_CUSTOM_PACK_ENGINE && !GTAV_MENU_ENABLE_FRAME_HOOK
#error "the engine-less pack lane requires the frame hook"
#endif

#include "gtavmenu/native_invoke.hpp"

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if GTAV_MENU_ENABLE_CUSTOM_PACKS && !GTAV_MENU_CUSTOM_PACK_ENGINE
#include <dirent.h>  // the shell lists the pack root (custom_pack_select.inc)
#endif
#if GTAV_MENU_CUSTOM_PACK_ENGINE && defined(__ORBIS__)
#include "gtavmenu/ps4_syscall.h"  // the pack ledger's pid (custom_pack_autoload.inc)
#endif

// Feature addresses are pinned to the reproducible offline resolution
// (native name -> public joaat -> crossmap -> handler). They are only compiled
// in when native features are enabled for this build; default builds keep the
// table empty so every feature reports "unavailable" and no address is embedded.
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
// Per-target native-address table. The build passes the exact header for the
// selected GTA build (build.nativeAddresses in its target manifest); the default
// below is the primary target, 01.010.002.
#ifndef GTAV_MENU_NATIVE_ADDRESSES_HEADER
#define GTAV_MENU_NATIVE_ADDRESSES_HEADER \
  "gtavmenu/native_addresses_ppsa04264-01.010.002_generated.h"
#endif
#include GTAV_MENU_NATIVE_ADDRESSES_HEADER
// These optional bindings are reviewed for 01.010.002, but not for 01.005.000. Keep
// missing bindings empty: LSC uses generic tier labels, and pack hides refuse them.
// Existing target pins always take precedence; never substitute another build's address.
#ifndef GTAV_NATIVE_ADDR_GET_MOD_TEXT_LABEL
#define GTAV_NATIVE_ADDR_GET_MOD_TEXT_LABEL 0ull
#endif
#ifndef GTAV_NATIVE_ADDR_GET_FILENAME_FOR_AUDIO_CONVERSATION
#define GTAV_NATIVE_ADDR_GET_FILENAME_FOR_AUDIO_CONVERSATION 0ull
#endif
#ifndef GTAV_NATIVE_ADDR_CREATE_MODEL_HIDE
#define GTAV_NATIVE_ADDR_CREATE_MODEL_HIDE 0ull
#endif
#ifndef GTAV_NATIVE_ADDR_REMOVE_MODEL_HIDE
#define GTAV_NATIVE_ADDR_REMOVE_MODEL_HIDE 0ull
#endif
#endif

// Game-thread model-streaming wait deadline (seconds). The spawn/skin jobs re-run once
// per hook fire and self-requeue while a model streams. A fire-counted retry budget is
// wrong: with a fast per-frame pump (e.g. the PLAYER_PED_ID lane, ~6000 fires/s) it burns
// out in milliseconds -- long before a model can stream in -- so the spawn gives up and
// nothing appears, while a slow input-gated pump spans many seconds for the same count.
// Gate the give-up on wall-clock seconds instead, making completion independent of the
// pump's fire rate. time() is 1s-coarse, which is fine: success fires the instant
// HAS_MODEL_LOADED is true; this only bounds when we stop waiting. IS_MODEL_VALID /
// IS_MODEL_IN_CDIMAGE are checked first, so only valid (fast-streaming) models reach the
// wait -- the full window is rarely hit. Tunable via -DGTAV_MODEL_STREAM_WAIT_SECONDS.
#ifndef GTAV_MODEL_STREAM_WAIT_SECONDS
#define GTAV_MODEL_STREAM_WAIT_SECONDS 8
#endif

#if defined(__x86_64__) || defined(__amd64__)
// The borrowed game-thread context below (features.cpp defines it; an external agent fills it).
extern "C" volatile uintptr_t gtav_borrowed_game_thread_ctx;
#endif

namespace gtavmenu {
namespace features {

// Self-contained feature native table. Independent of the loader's core
// GtavNativeAddressTable (render/input) so adding gameplay natives does not
// churn the loader init block, runtime config, or the manifest tests.
struct FeatureNatives {
#define GTAV_FEATURE_NATIVE(field, suffix) uint64_t field;
#include "gtavmenu/feature_natives.def"
#undef GTAV_FEATURE_NATIVE
  // Build-gated natives: declared unconditionally so the struct layout stays build-flag
  // independent, but assigned only under their build gate in load_feature_natives() (left 0
  // by the memset otherwise). See feature_natives.def.
  // vehicle preview (streamed texture dict; game-thread streaming, worker draws the sprite).
  uint64_t request_streamed_texture_dict;
  uint64_t has_streamed_texture_dict_loaded;
  uint64_t set_streamed_texture_dict_as_no_longer_needed;
  uint64_t get_texture_resolution;  // GET_TEXTURE_RESOLUTION(dict, texture) diagnostic getter
  // Native instructional-button bar (the "instructional_buttons" Scaleform), bound only under
  // GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM. The whole bar lives + draws on the game thread, so
  // these all sit in the feature table (never the worker render lane). See
  // instructional_buttons.inc.
  uint64_t request_scaleform_movie;
  uint64_t has_scaleform_movie_loaded;
  uint64_t begin_scaleform_movie_method;
  uint64_t end_scaleform_movie_method;
  uint64_t scaleform_movie_method_add_param_int;
  uint64_t scaleform_movie_method_add_param_player_name_string;  // pushes the glyph string param
  uint64_t begin_text_command_scaleform_string;
  uint64_t end_text_command_scaleform_string;
  uint64_t
      add_text_component_substring_player_name;  // shared text component (scaleform string body)
  uint64_t draw_scaleform_movie_fullscreen;
  uint64_t set_scaleform_movie_as_no_longer_needed;
  uint64_t get_control_instructional_buttons_string;  // control id -> platform-correct glyph string
};

struct Vec3 {
  float x;
  float y;
  float z;
};

// The native table and the result of the last action (features.cpp).
extern FeatureNatives g_n;
extern GtavFeatureState g_state;

// Short call-site spellings shared with native_bridge.cpp (native_invoke.hpp).
using gtavmenu::invoke_return;
using gtavmenu::invoke_void;

// Some native wrappers inspect the game-thread context pointer at TLS
// fs:-GTAV_TLS_GAME_CTX_OFFSET. On a real game/script thread that slot is populated;
// on the injected scePad worker it is not a valid game-thread context. The worker
// wrapper below is kept for legacy diagnostics and for calls that only needed the
// wrapper prologue to survive, but it is NOT a safe vehicle-spawn lane: CREATE_VEHICLE
// still allocates through non-thread-safe entity/streaming systems and must be queued
// to a real game-thread consumer.
#if defined(__x86_64__) || defined(__amd64__)
// Address of the script-context TLS slot for the CURRENT thread, or nullptr if fs:0 does
// not look like a TLS base. The guard matters because the slot is computed by SUBTRACTING
// from fs:0: without it an unexpected small value underflows to a near-2^64 address that
// faults the whole game the moment a caller dereferences it. Every caller must null-check.
static inline void** gtav_tls_game_ctx_slot() {
  uintptr_t fsbase;
  __asm__ volatile("movq %%fs:0, %0" : "=r"(fsbase));
  if (fsbase < GTAV_TLS_GAME_CTX_OFFSET) return nullptr;
  return reinterpret_cast<void**>(fsbase - GTAV_TLS_GAME_CTX_OFFSET);
}
// The borrowed game-thread context (rage sysThreadType*, gtav_borrowed_game_thread_ctx). Written
// by an external kernel-capable agent in experimental builds. Borrowing this pointer can satisfy
// wrappers that only require a non-garbage script context, but it does not move execution onto the
// game thread and does not make entity allocation safe.
static inline void* gtav_worker_ctx_value() {
  uintptr_t b = gtav_borrowed_game_thread_ctx;
  return b ? reinterpret_cast<void*>(b) : nullptr;
}
template <typename... Args>
static void invoke_void_worker(uint64_t address, Args... args) {
  void** slot = gtav_tls_game_ctx_slot();
  if (!slot) {  // no usable TLS base: call plainly rather than write through a bad slot
    gtavmenu::invoke_native_void(address, args...);
    return;
  }
  void* saved = *slot;
  *slot = gtav_worker_ctx_value();
  gtavmenu::invoke_native_void(address, args...);
  *slot = saved;
}
template <typename R, typename... Args>
static R invoke_return_worker(uint64_t address, Args... args) {
  void** slot = gtav_tls_game_ctx_slot();
  if (!slot) {
    return gtavmenu::invoke_native_return<R>(address, args...);
  }
  void* saved = *slot;
  *slot = gtav_worker_ctx_value();
  R r = gtavmenu::invoke_native_return<R>(address, args...);
  *slot = saved;
  return r;
}
#else
template <typename... Args>
static void invoke_void_worker(uint64_t address, Args... args) {
  gtavmenu::invoke_native_void(address, args...);
}
template <typename R, typename... Args>
static R invoke_return_worker(uint64_t address, Args... args) {
  return gtavmenu::invoke_native_return<R>(address, args...);
}
#endif

// Context-selecting invoke for legacy worker diagnostics versus the real
// game-thread lane:
//   worker=1: scePad worker path; may block for model preload, but must not be
//             treated as safe for CREATE_VEHICLE in production builds.
//   worker=0: queue consumer running on a real script/native context; call natives
//             plainly so GTA sees the thread-local game context it set up.
// wait_for_model's allow_block flag and spawn_vehicle_model_hash's worker arg carry
// this same distinction (1=worker/preload-or-diagnostic, 0=game-thread/non-blocking).
template <typename... Args>
static void invoke_void_ctx(int worker, uint64_t address, Args... args) {
  if (worker) {
    invoke_void_worker(address, args...);
  } else {
    gtavmenu::invoke_native_void(address, args...);
  }
}
template <typename R, typename... Args>
static R invoke_return_ctx(int worker, uint64_t address, Args... args) {
  return worker ? invoke_return_worker<R>(address, args...)
                : gtavmenu::invoke_native_return<R>(address, args...);
}

// features.cpp: the action result helpers, the pack-step refusal the one-press load reads, and the
// two native wrappers the pack lane uses.
void set_message(const char* message);
uint32_t unavailable(uint32_t action, const char* message);
uint32_t ok(uint32_t action, const char* message);
uint32_t failed(uint32_t action, const char* message);
void note_pack_step_refusal(uint32_t action, const char* message);
void pack_step_refusal(char* out, size_t size);
void pack_step_refusal_clear();
Vec3 invoke_vector(uint64_t address, int entity, int alive);
int native_player_ped_id();

// custom_packs.cpp (the pack lane, or its stand-ins in a build without the pack engine; without
// one the pack weapon queries come from weapon_components.inc). The actions features.cpp
// dispatches:
uint32_t register_pack();
uint32_t request_pack_card(uint32_t param);
uint32_t show_pack_card(uint32_t param);
uint32_t release_pack_card(uint32_t param);
uint32_t load_pack_archive();
uint32_t inspect_pack();
uint32_t load_pack_data(uint32_t param);
uint32_t pump_pack_data();
uint32_t load_pack_typ(uint32_t param);
uint32_t add_pack_labels();
uint32_t load_pack_map(uint32_t param);
uint32_t finish_pack_map(uint32_t param);
uint32_t load_pack_bounds(uint32_t param);
uint32_t apply_pack_timecycle(uint32_t param);
uint32_t play_pack_ptfx(uint32_t param);
uint32_t toggle_pack_component(uint32_t param);
uint32_t apply_pack_hide(uint32_t param);
uint32_t revert_pack_overrides();
uint32_t start_pack_autoload();
uint32_t toggle_pack_active(uint32_t param);
uint32_t uninstall_pack(uint32_t param);
uint32_t export_retail_file(uint32_t param);
uint32_t retail_export_read(uint32_t param);
// Its ticks: the one-press load (worker), the retail export and the interior diagnostics (game
// thread).
void pack_autoload_tick();
void retail_export_tick();
void pack_interior_diag_tick();
// And the queries features.cpp's fragments make.
const char* pack_uninstall_value_label();
int pack_interior_collision_ready();
int pack_map_place(uint32_t row, int32_t* x, int32_t* y, int32_t* z, const char** text,
                   int* interior);
// The loaded pack spawn row declaring `model`: its pack id and model name, and whether the packs
// are loaded (Save Map, Load Map and the object spawner; 0 without the pack lane).
int scene_pack_model(uint32_t model, const char** pack_id, const char** name, int* ready);
int pack_weapon_spawn(uint32_t weapon);
int pack_weapon_wheel_slot(uint32_t weapon);
int pack_weapon_components(uint32_t weapon, uint32_t* hashes, char* labels, size_t stride, int max,
                           uint32_t* defaults);
int pack_weapon_hashes(uint32_t* out, int max);
int pack_weapon_tint_none(int spawn);

// custom_pack_data.inc: the weapon wheel's slot names (weapon_components.inc names a pack
// weapon's).
extern const char kWheelSlotNames[8][10];

// features.cpp's fragments, called by the pack lane: the vehicle preview's texture size query
// (vehicle_preview.inc, game thread), and the Quick Slots footer and the component fit / remove
// the pack component rows share (weapon_attachments.inc).
struct PreviewRes {
  float w;
  float h;
};
PreviewRes query_texture_resolution(const char* dict, const char* texture);
const char* wattach_footer();
int weapon_component_flip(int ped, uint32_t weapon, uint32_t component, int* had);

}  // namespace features
}  // namespace gtavmenu
