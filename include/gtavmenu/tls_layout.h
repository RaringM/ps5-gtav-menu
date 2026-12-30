#pragma once

// GTA V game-thread TLS layout constant, shared by the code that inspects the
// rage script/game-thread context off the thread's FS base.
//
// On x86-64 a rage native handler reaches the active script thread through
//
//     mov rA, qword ptr fs:[0]                            ; thread TLS self-pointer
//     mov rB, qword ptr [rA - GTAV_TLS_GAME_CTX_OFFSET]   ; rage script-thread context
//
// The context slot is populated on a real game/script thread and NULL on the injected
// scePad worker, so a handler that dereferences it without a null check faults there.
// Both the feature layer (gtav_tls_game_ctx_slot in features_internal.hpp) and the frame-hook
// probe (capture_probe_context in frame_hook.c) read this same slot, so the offset is
// named once here rather than duplicated as a bare literal in each.
//
// What the slot IS (offline RE of the decrypted 01.010.002 eboot): fs:[0] -
// GTAV_TLS_GAME_CTX_OFFSET is the ACTIVE rage scrThread. Its sole writer in the whole image is
// scrThread::Run, which saves the previous value, installs itself, and restores.
//
// The offset is build-specific:
//
//     build       ctx slot
//     01.005.000  -0x130
//     01.010.002  -0x140
//
// Derived offline from the decrypted eboot rather than on hardware: across the exec
// segment the `mov rax, fs:[0]` sites resolve to exactly 451 `[rax - 0x130]` loads on
// 01.005.000 and exactly 451 `[rax - 0x140]` loads on 01.010.002. A developer classifier
// rebuilds this evidence and a host test gates it.
//
// tools/feature_menu_target_cflags.py emits a per-target -DGTAV_TLS_GAME_CTX_OFFSET=... when
// data/targets/<target>.json carries the "tlsGameCtxOffset" row, which overrides this default.
#ifndef GTAV_TLS_GAME_CTX_OFFSET
#define GTAV_TLS_GAME_CTX_OFFSET 0x130u
#endif
