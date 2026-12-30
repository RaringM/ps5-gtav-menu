#!/usr/bin/env bash
# menu-ctl.sh -- build, deploy, and operate the supported GTA V menu.
#
# The single supported lane: build the injected menu worker ELF (the PLAYER_PED_ID
# frame-hook variant) + the SDK payload loader, deploy the loader to the PS5 via
# prospero-deploy, and let it map the worker into the foreground GTA and write the
# external-install CHAIN frame hook on PLAYER_PED_ID (0x18f7170). That native fires
# every frame in valid script context, so queued game-thread actions (vehicle spawn,
# weapons, skin) drain with no controller input.
#
#   ./menu-ctl.sh cave-inject [--show]          inject into an already-ready Story session
#   ./menu-ctl.sh watch [same opts] [--persist] wait for player-world/load readiness, then inject
#                                             (run BEFORE launching GTA -- it parks on the console and
#                                              polls an RE'd SP_READY_ADDR anchor; --persist keeps it
#                                              resident to re-inject on each relaunch; boot-time pool
#                                              growth follows the target manifest, --boot-pools forces
#                                              it on and --no-boot-pools off)
#   ./menu-ctl.sh stop                        tell the running menu worker to stop
#   ./menu-ctl.sh restart                     rejected: a fresh GTA process is required
#   ./menu-ctl.sh status [--pid N]            print the live menu status block
#   ./menu-ctl.sh show | hide                 toggle menu visibility
#   ./menu-ctl.sh spawn [index]               send a one-shot vehicle-spawn command
#   ./menu-ctl.sh map-upload [package-dir]     verify + upload a prepared map.cfg
#   ./menu-ctl.sh map-load                    load the uploaded map through the game-thread lane
#   ./menu-ctl.sh map-cancel                  stop an in-progress map load
#   ./menu-ctl.sh map-clear                   cancel loading and delete menu-owned map entities
#   ./menu-ctl.sh pack-register               register the active runtime pack's archive
#   ./menu-ctl.sh pack-up                     register, load archive, parse data rows, request typ rows
#   ./menu-ctl.sh pack-load-archive           stream its archive TOC; then pack-request <card>
#   ./menu-ctl.sh pack-request N              request card N's texture dictionary once
#   ./menu-ctl.sh pack-load-data N            load data row N through its data-file mounter once
#   ./menu-ctl.sh spawn-model NAME            spawn a vehicle by model name
#   ./menu-ctl.sh spawn-object NAME           spawn an object by model name
#   ./menu-ctl.sh spawn-ped NAME              spawn a ped by model name
#   ./menu-ctl.sh give-weapon NAME            give the player a weapon by name (e.g. weapon_gmpistol)
#   ./menu-ctl.sh pack-install DIR [--activate|--activate-add]
#                                              validate + upload a built pack, then print the in-game step
#   ./menu-ctl.sh convert-map MOD --id ID --template T.pmap [--teleport X,Y,Z,TEXT]
#       [--archetype-index FILE] [--install|--activate]
#                                              convert a PC map mod (dlc.rpf, .ymap, .ymap.xml or
#                                              folder) that places stock models into a validated pack
#                                              under build/custom-assets/ID; optionally install it
#   ./menu-ctl.sh convert-replace MOD --id ID [--model NAME] [--repair NAME ...] [--game DIR]
#                                              convert a PC "replace" vehicle mod (a car under a stock
#                                              name) into a stock override pack (reviewed stock names)
#   ./menu-ctl.sh convert-override [MOD] --id ID [--only PATTERN ...] [--member STOCK=FILE ...] [--game DIR]
#                                              convert a PC "replace" mod of a reviewed stock asset (textures, props,
#                                              weapons, ped clothing, vehicles) or loose files into a stock
#                                              override pack (reviewed stock names)
#   ./menu-ctl.sh convert-clothing MOD --ped PED --slot SLOT --id ID [--drawable N ...] [--game DIR|--stock-cache DIR]
#                                              a PC clothing mod for Michael/Franklin/Trevor (replaces stock
#                                              drawable N) or the freemode peds (adds new drawables)
#   ./menu-ctl.sh author-labels FILE --id ID [--carrier FILE.ptd] [--install|--activate]
#   ./menu-ctl.sh author-timecycle [FILE.xml] --id ID --like NAME --name NEW [--install|--activate]
#   ./menu-ctl.sh author-ptfx [FILE.ppt] --id ID --name NEW --effect NAME [--install|--activate]
#   ./menu-ctl.sh convert-bounds MOD... --id ID [--only NAME ...] [--merge] [--translate DX,DY,DZ]
#   ./menu-ctl.sh convert-model MOD --id ID [--archetype NAME ...] [--maps]
#   ./menu-ctl.sh convert-mlo MOD --id ID --mlo NAME[=MAP] ... [--models] [--bounds]
#   ./menu-ctl.sh convert-mapmod MOD --id ID [--dry-run] [--translate DX,DY,DZ] [--drawn-collision embedded|all]
#   ./menu-ctl.sh convert-ped MOD --id ID --ped NAME --init-data FILE
#   ./menu-ctl.sh convert-weapon MOD --id ID --weapon WEAPON_NEW --like WEAPON_DONOR
#   ./menu-ctl.sh convert-vehicle MOD --id ID --model NAME [--name TEXT] [--mod-kit] [--repair NAME ...]
#   ./menu-ctl.sh convert-wheels MOD --id ID [--type TYPE] [--only NAME ...] [--label NAME=TEXT ...] [--list]
#                                              PC mod collision / own models / interiors / add-on peds /
#                                              weapon models / add-on vehicles / a mod's own wheels into a
#                                              validated pack (the model converters need numpy);
#                                              each takes [--install|--activate]
#                                              and prints its full usage
#   ./menu-ctl.sh pack-list                   show the console's installed and active packs
#   ./menu-ctl.sh pack-notes                  print this session's "GTAVMenu pack ..." lines
#   ./menu-ctl.sh pack-notes --follow [--out F] keep every pack line in a local log while a load runs
#   ./menu-ctl.sh pack-check EXPECT [NOTES]   check pack lines against a run's expectation file
#   ./menu-ctl.sh pack-revert                 put the loaded packs' stock overrides back (in-game:
#                                              Manage Packs > Revert overrides); refuses while in use
#   ./menu-ctl.sh pack-upload DIR [--activate|--activate-add]
#                                              upload a built runtime pack; optionally mark it active
#   ./menu-ctl.sh pack-uninstall ID [--purge]  drop a pack from packs/installed + packs/active
#                                              (--purge also deletes its files on the console)
#   ./menu-ctl.sh pack-validate DIR [--against DIR ...]
#                                              check a pack directory (files, limits, merge rules)
#   ./menu-ctl.sh fetch-templates [--source URL] [--cache DIR]
#                                              fetch the vehicle converter's retail templates from the
#                                              game image (default: the console over FTP, GTA V running)
#   ./menu-ctl.sh export-templates [--cache DIR] have the injected menu export the encrypted templates
#                                              (vehiclelayouts.meta, base audio data) and pull them into the cache
#   ./menu-ctl.sh index-archetypes [--source URL] [--output FILE]
#                                              build the archetype index convert-map/-mapmod/-mlo read from
#                                              the game image's typs (default: the console over FTP, GTA V running)
#   ./menu-ctl.sh pack-select N              toggle installed pack N (Custom Packs order) in packs/active
#   ./menu-ctl.sh pack-autoload               the Custom Packs one-press load, from the host
#   ./menu-ctl.sh pack-load-typ N             request pack archetype definitions row N
#   ./menu-ctl.sh pack-load-map N             load and activate pack map data row N
#   ./menu-ctl.sh pack-load-bounds N          load pack static collision bounds row N (.pbn)
#   ./menu-ctl.sh pack-unhide                 undo the loaded packs' applied `hide` rows (debug)
#   ./menu-ctl.sh pack-card-show              draw the last requested pack card centred on screen
#   ./menu-ctl.sh pack-card-release           hide the card, then release after the draw lists drain
#   ./menu-ctl.sh doctor                      read-only health report
#   ./menu-ctl.sh nav next|prev|select|back|... [N]   drive the menu from the host; prints the current row
#   ./menu-ctl.sh action NAME [PARAM]         run one menu action by name, then show the worker's events
#   ./menu-ctl.sh events [--follow] [--all]   the worker's status events (heartbeats hidden)
#   ./menu-ctl.sh census [--json OUT]         read-only census of the pools custom packs depend on
#   ./menu-ctl.sh klog-stop | klog-status     the background kernel-log follower (watch/cave-inject start it;
#                                              KLOG_AUTO=0 skips it)
#   ./menu-ctl.sh crash-pull                  copy new crash dumps to build/crash/ (read-only)
#   ./menu-ctl.sh session stage|next|go|check|stop PLAN [NAME] [...]
#                                              a hardware test session from a plan (tools/hw_session.py)
#
# --all is a documented no-op: the game-thread rows (weapons, skin, spawn) already
# unlock once the frame hook is live. The menu stays hidden after injection and opens with
# R1+D-pad Left; --show explicitly opens it for diagnostic runs.
#
# Env: PS5_HOST (required for console commands), PS5DEBUG_PORT (744, ps5debug control),
# PS5_PORT (9021, prospero-deploy), PS5_FTP_PORT (2121, ELF upload). The menu injects
# into the foreground GTA title selected by GTAV_TARGET, so the two-eboot decoy is handled by
# pinning ps5debug to the injected pid.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
CALLER_DIR="$PWD"
cd "$ROOT"

PS5_HOST="${PS5_HOST:-}"
PS5DEBUG_PORT="${PS5DEBUG_PORT:-744}"
PS5_PORT="${PS5_PORT:-9021}"
PS5_FTP_PORT="${PS5_FTP_PORT:-2121}"
GTAV_TARGET_EXPLICIT="${GTAV_TARGET:+1}"
GTAV_TARGET="${GTAV_TARGET:-ppsa04264-01.010.002}"
GTAV_BUILD_PROFILE="${GTAV_BUILD_PROFILE:-production}"
GTAV_DELIVERY="${GTAV_DELIVERY:-menu-ctl}"
export GTAV_TARGET GTAV_BUILD_PROFILE GTAV_DELIVERY
BUILD_PROFILE_DIR="build/ps5/${GTAV_TARGET}/${GTAV_BUILD_PROFILE}/${GTAV_DELIVERY}"
PAYLOAD_LOADER_ELF="$BUILD_PROFILE_DIR/gtav-menu-payload-loader.elf"
PAYLOAD_LOG_REMOTE="/data/GTAVMenu/gtav-menu.log"
# Stop sentinel for a resident --persist loader daemon: dropping this file asks the daemon to exit
# at its next poll tick (gtav_daemon_stop_path in include/gtavmenu/daemon_lifecycle.h).
DAEMON_STOP_REMOTE="/data/GTAVMenu/daemon.stop"
# Where the payload loader reads the feature-menu ELF it injects
# (GTAV_MENU_INJECT_ELF_PATH in src/payload_loader/main.c).
PAYLOAD_INJECT_ELF_REMOTE="/data/GTAVMenu/gtav-menu-feature-menu.elf"
CUSTOM_REMOTE="/data/GTAVMenu/custom"
MAP_REMOTE="$CUSTOM_REMOTE/maps/active.map.cfg"
# The injected worker: the PLAYER_PED_ID frame-hook variant (the one working lane).
FRAME_HOOK_ELF="$BUILD_PROFILE_DIR/gtav-menu-feature-menu.elf"
if [ -x "$ROOT/.venv/bin/python" ]; then
  PY="$ROOT/.venv/bin/python"
else
  PY="$(command -v python3 || command -v python)"
fi
# A live-only command (no build, no inject) with GTAV_TARGET unset follows the running build: ask the
# console which reviewed title/version is in the foreground. Builds and injection stay explicit.
if [ -z "$GTAV_TARGET_EXPLICIT" ] && [ -n "${PS5_HOST//[[:space:]]/}" ]; then
  case "${1:-}" in
    status|doctor|show|hide|stop|nav|action|events|census|spawn|spawn-model|spawn-object|spawn-ped|\
    give-weapon|map-load|map-cancel|map-clear|pack-autoload|pack-revert|pack-upload|pack-install)
      detected_target="$("$PY" tools/menu_client.py --host "$PS5_HOST" --port "$PS5DEBUG_PORT" --timeout 5 \
        --auto-target foreground 2> /dev/null |
        "$PY" -c 'import json, sys; print(json.load(sys.stdin).get("detectedTarget") or "")' 2> /dev/null)" ||
        detected_target=""
      if [ -n "$detected_target" ] && [ "$detected_target" != "$GTAV_TARGET" ]; then
        GTAV_TARGET="$detected_target"
        BUILD_PROFILE_DIR="build/ps5/${GTAV_TARGET}/${GTAV_BUILD_PROFILE}/${GTAV_DELIVERY}"
        PAYLOAD_LOADER_ELF="$BUILD_PROFILE_DIR/gtav-menu-payload-loader.elf"
        FRAME_HOOK_ELF="$BUILD_PROFILE_DIR/gtav-menu-feature-menu.elf"
        export GTAV_TARGET
      fi
      [ -n "$detected_target" ] &&
        echo "[menu-ctl] GTAV_TARGET unset: following the running build $GTAV_TARGET" >&2
      ;;
  esac
fi
# The game version the host pack checks (tools/gtavmenu_tools/engine_caps.py) measure against: the explicit or
# detected target, else empty, which makes them use each table's strictest known baseline. Never the 010 default:
# its engine tables are looser than a newer build's (01.011.001 has 3 add-on vehicle slots, 01.010.002 has 7).
ENGINE_TARGET=""
if [ -n "$GTAV_TARGET_EXPLICIT" ] || [ -n "${detected_target:-}" ]; then
  ENGINE_TARGET="$GTAV_TARGET"
fi
TARGET_PROFILE="$("$PY" tools/target_build_config.py \
  --target-manifest "data/targets/$GTAV_TARGET.json" --make 2>/dev/null)" || {
  echo "[menu-ctl] invalid or missing target manifest: data/targets/$GTAV_TARGET.json" >&2
  exit 2
}
# A development-channel profile is admitted only for its hardware qualification run, with an
# explicit GTAV_ALLOW_DEVELOPMENT_TARGET=1; every other lane gate still applies.
required_channel=channel=primary
case " $TARGET_PROFILE " in
  *" channel=development "*)
    if [ "${GTAV_ALLOW_DEVELOPMENT_TARGET:-0}" = 1 ]; then
      required_channel=channel=development
      echo "[menu-ctl] $GTAV_TARGET is a development target (hardware qualification only)" >&2
    fi
    ;;
esac
for required_profile_token in "$required_channel" cave_inject=1 phase_intercept=1; do
  case " $TARGET_PROFILE " in
    *" $required_profile_token "*) ;;
    *)
      echo "[menu-ctl] target is not an admitted primary ptrace-free phase target: $GTAV_TARGET" >&2
      if [ "$required_channel" = channel=primary ]; then
        echo "[menu-ctl] (set GTAV_ALLOW_DEVELOPMENT_TARGET=1 to qualify a development target on hardware)" >&2
      fi
      exit 2
      ;;
  esac
done
TARGET_TITLE_ID=""
TARGET_CUSTOM_PACKS=0
for profile_token in $TARGET_PROFILE; do
  case "$profile_token" in
    title_id=*) TARGET_TITLE_ID="${profile_token#title_id=}" ;;
    custom_packs=*) TARGET_CUSTOM_PACKS="${profile_token#custom_packs=}" ;;
  esac
done
[ -n "$TARGET_TITLE_ID" ] || {
  echo "[menu-ctl] target profile has no title identity: $GTAV_TARGET" >&2
  exit 2
}
CLIENT="tools/menu_client.py"
TARGET_ID="GTAV_FEATURE_MENU"
# Code cave for the ptrace-free bootstrap stub: the executable segment's tail padding. Build-specific,
# so the value lives in make/config.mk's per-target arm (PAYLOAD_LOADER_CAVE_ADDR) rather than here --
# hardcoding 01.010.002's 0x3796000 in the lane would write the stub into live code on another build.
# Set CAVE_ADDR in the environment only to override the target's value.
CAVE_ADDR="${CAVE_ADDR:-}"
CAVE_ALLOC="${CAVE_ALLOC:-0x200000}"
HOOK_STATUS_NAME="disabled"

# Keep host-only conversion, validation and local log checks usable without a console address.
require_console_host() {
  [ -n "${PS5_HOST//[[:space:]]/}" ] && return 0
  echo "[menu-ctl] set PS5_HOST=<console-ip> for console commands" >&2
  return 2
}

# When RUN_CLIENT_TIMEOUT is set (seconds), bound each ps5debug call so a slow/never-
# matching scan can't hang the script. Numeric, so unquoted expansion is safe.
RUN_CLIENT_TIMEOUT=""
run_client() {
  local -a target_args=()
  case "${GTAV_AUTO_TARGET:-0}" in
    1) target_args=(--auto-target) ;;
    0) ;;
    *) echo "[menu-ctl] GTAV_AUTO_TARGET must be 0 or 1" >&2; return 2 ;;
  esac
  ${RUN_CLIENT_TIMEOUT:+timeout $RUN_CLIENT_TIMEOUT} \
    "$PY" "$CLIENT" --host "$PS5_HOST" --port "$PS5DEBUG_PORT" "${target_args[@]}" "$@";
}

# Pin ps5debug at the exact pid the payload injected into -- ps5debug otherwise
# targets foreground()'s pid, which can be the title's other eboot (the two-process
# decoy). Set by the injection path once the injected pid is known. Numeric: unquoted is safe.
TARGET_PID_ARGS=""

wait_running() {
  local addrs status_arg=""
  addrs="$(resolved_block_addrs)"
  [ -n "$addrs" ] && status_arg="--address ${addrs##* }"
  run_client status-wait \
    --target-id "$TARGET_ID" \
    --hook-status-name "$HOOK_STATUS_NAME" \
    --require-running \
    --require-no-error \
    --require-tick-increase \
    $TARGET_PID_ARGS \
    $status_arg \
    --output build/gtav-status-menu-ctl-running.json
}

# Map a worker symbol name to the key the loader publishes it under.
_block_key_for_symbol() {
  case "$1" in
    gtav_menu_status) echo "status" ;;
    gtav_menu_command_mailbox) echo "mailbox" ;;
    gtav_menu_log_ring) echo "logring" ;;
    *) echo "" ;;
  esac
}

# Absolute address of one worker symbol: the module base the loader logged plus the symbol's offset
# in the worker ELF. Echoes "0x<hex>", or nothing when anything is missing (no inject logged yet, no
# ELF to read, no llvm-nm) -- every caller treats that as "fall back to the client's own scan".
resolved_symbol_addr() {
  local name="$1" base off staged_len local_len staged_from_archive=0 key published

  # Prefer the address the LOADER published ("inject: blocks status=0x.. mailbox=0x.. logring=0x..").
  # It is authoritative: computing base+offset from the local worker ELF is wrong whenever that copy
  # is not byte-identical to the staged one, and a rebuild with different flags can keep the same file
  # size while moving symbols by 0x4000 -- observed, and not catchable by the size check below.
  key="$(_block_key_for_symbol "$name")"
  if [ -n "$key" ]; then
    # The LIVE log first, and only then the archive. Concatenating both and taking the last match
    # lets a stale archived address win, which reads as "bad status magic" against a healthy worker --
    # the archive is the PREVIOUS run's log, so its addresses belong to a worker that is gone.
    published="$(ftp_cat "$PAYLOAD_LOG_REMOTE" \
      | sed -n "s/.*inject: blocks .*$key=0x\([0-9a-f]*\).*/\1/p" | tail -1)"
    if [ -z "$published" ] && [ -f "$PAYLOAD_LOG_ARCHIVE" ]; then
      published="$(sed -n "s/.*inject: blocks .*$key=0x\([0-9a-f]*\).*/\1/p" \
        "$PAYLOAD_LOG_ARCHIVE" | tail -1)"
    fi
    if [ -n "$published" ]; then
      echo "0x$published"
      return 0
    fi
  fi
  # A universal loader may select a different worker than this checkout's GTAV_TARGET.
  # Use its published addresses or the client's validated block scan, never local ELF offsets.
  [ "${GTAV_AUTO_TARGET:-0}" != "1" ] || return 0
  base="$(ftp_cat "$PAYLOAD_LOG_REMOTE" | sed -n 's/.*inject: mapped base=0x\([0-9a-f]*\).*/\1/p' | tail -1)"
  if [ -z "$base" ] && [ -f "$PAYLOAD_LOG_ARCHIVE" ]; then
    # The live log has no base: a later run cleared it and did not get as far as mapping. The worker
    # from the previous run may still be resident, so fall back to the archived log. A stale base is
    # safe here -- these are read-only lookups, and the block magic simply will not match.
    base="$(sed -n 's/.*inject: mapped base=0x\([0-9a-f]*\).*/\1/p' "$PAYLOAD_LOG_ARCHIVE" | tail -1)"
    staged_from_archive=1
  fi
  [ -n "$base" ] || return 0
  [ -f "$FRAME_HOOK_ELF" ] || return 0
  command -v llvm-nm >/dev/null 2>&1 || return 0
  # Offsets are only meaningful if the local ELF IS the one that was injected. A rebuild with
  # different flags moves every symbol, and resolving against it would hand out confidently wrong
  # addresses -- worse than not resolving at all, because the caller would read whatever is there.
  # The loader logs the staged ELF's byte length, so compare against that and fall back to the
  # client's own scan on any mismatch.
  if [ "${staged_from_archive:-0}" = "1" ]; then
    staged_len="$(sed -n 's/.*inject: loaded .* (\([0-9]*\) bytes).*/\1/p' "$PAYLOAD_LOG_ARCHIVE" | tail -1)"
  else
    staged_len="$(ftp_cat "$PAYLOAD_LOG_REMOTE" | sed -n 's/.*inject: loaded .* (\([0-9]*\) bytes).*/\1/p' | tail -1)"
  fi
  local_len="$(wc -c < "$FRAME_HOOK_ELF" 2>/dev/null | tr -d ' ')"
  if [ -n "$staged_len" ] && [ -n "$local_len" ] && [ "$staged_len" != "$local_len" ]; then
    return 0
  fi
  off="$(llvm-nm --defined-only "$FRAME_HOOK_ELF" 2>/dev/null | awk -v n="$name" '$3 == n {print $1}')"
  [ -n "$off" ] || return 0
  "$PY" - "$base" "$off" <<'PYEOF'
import sys
base, off = (int(a, 16) for a in sys.argv[1:3])
print(f"0x{base + off:x}")
PYEOF
}

# Resolve the injected worker's mailbox/status block addresses from the worker ELF's symbols plus
# the module base the loader logged. Echoes "<mailbox_hex> <status_hex>", or nothing on failure.
#
# The client's own discovery sweeps ANONYMOUS maps looking for the block magic, but on the
# frame-hook lane the worker is a MAPPED MODULE -- so the mailbox and status blocks live inside it
# and the sweep never sees them ("no GTAVMenu status block found"). Every status poll and mailbox
# command then fails against a perfectly healthy worker. Resolve the status and command blocks
# by symbol instead. Echoing nothing leaves the client to fall back on its scan.
resolved_block_addrs() {
  local mailbox status
  mailbox="$(resolved_symbol_addr gtav_menu_command_mailbox)"
  status="$(resolved_symbol_addr gtav_menu_status)"
  [ -n "$mailbox" ] && [ -n "$status" ] || return 0
  echo "$mailbox $status"
}

menu_command() {
  local command="$1"
  shift || true
  local addrs blocks=""
  addrs="$(resolved_block_addrs)"
  if [ -n "$addrs" ]; then
    blocks="--mailbox-address ${addrs%% *} --status-address ${addrs##* }"
  fi
  run_client menu-command \
    --target-id "$TARGET_ID" \
    --hook-status-name "$HOOK_STATUS_NAME" \
    --require-running \
    --require-no-error \
    --command "$command" \
    $TARGET_PID_ARGS \
    $blocks \
    "$@" \
    --yes-command
}

# Pull a console file over FTP to stdout (empty if absent).
ftp_cat() { curl -s --max-time 10 "ftp://$PS5_HOST:$PS5_FTP_PORT$1" 2>/dev/null || true; }
# Archive the loader log locally, then clear it on the console. Every lane clears it so that what it
# reports comes from THIS launch -- but the log is also where resolved_symbol_addr() reads the injected
# worker's module base, so clearing it for a run that then FAILS leaves a perfectly healthy worker
# unaddressable (status/doctor/logs --worker/mailbox commands all stop working until the next
# successful inject). Keeping the previous copy gives the resolver a fallback.
PAYLOAD_LOG_ARCHIVE="build/gtav-menu-loader-prev.log"
archive_and_clear_payload_log() {
  mkdir -p "$(dirname "$PAYLOAD_LOG_ARCHIVE")"
  local prev
  prev="$(ftp_cat "$PAYLOAD_LOG_REMOTE")"
  [ -n "$prev" ] && printf '%s\n' "$prev" > "$PAYLOAD_LOG_ARCHIVE"
  ftp_rm "$PAYLOAD_LOG_REMOTE"
}
ftp_rm() { curl -s --max-time 10 -Q "DELE $1" "ftp://$PS5_HOST:$PS5_FTP_PORT/" >/dev/null 2>&1 || true; }
# Worker notes are available only through the console /data shared with GTA by the HEN or mount setup.
game_custom_cat() {
  local path="$CUSTOM_REMOTE/$1" text
  text="$(ftp_cat "$path")"
  [ -n "$text" ] && echo "[menu-ctl] read $path" >&2
  printf '%s' "$text"
}
ftp_mkdir() { curl -s --max-time 10 -Q "MKD $1" "ftp://$PS5_HOST:$PS5_FTP_PORT/" >/dev/null 2>&1 || true; }
# Upload a local file ($1) to a remote path ($2) over FTP -- the feature-menu ELF the
# payload loader maps into GTA.
ftp_put() { curl -s --max-time 60 -T "$1" "ftp://$PS5_HOST:$PS5_FTP_PORT$2"; }

# Queue one pack action and wait for its terminal feature event, so the result is not
# lost when heartbeats rotate the 16-slot status ring.
pack_action() {
  local action
  action="$(native_action_id "$1")"
  menu_command activate-action --argument "$action" \
    --wait-feature-action "$2" --feature-wait-timeout 5 --event-interval 0.005
}

# Queue one action with a 32-bit parameter (mailbox command 39) and wait for its feature event.
pack_action_param() {
  local action
  action="$(native_action_id "$1")" || return 1
  # Unsigned hex: bash arithmetic is signed 64-bit, so params >= 0x80000000 would print negative.
  menu_command activate-action-param --argument "$(printf '0x%x' "$(( action | ($3 << 32) ))")" \
    --wait-feature-action "$2" --feature-wait-timeout 5 --event-interval 0.005
}

# Runtime pack lane (CUSTOM_PACKS=1 builds): the pack named by $CUSTOM_REMOTE/packs/active.
do_pack_register() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-register" >&2; return 2; }
  pack_action REGISTER_PACK register_pack
  echo "[menu-ctl] expect one 'pack registered a=<n> idx=<n> toc=-1 load=1/1' per archive; then: $0 pack-load-archive"
}

# True when an inspect result reports every archive of the pack resident ("pack res=<n>/<n>").
pack_all_resident() {
  local res
  res="$(printf '%s\n' "$1" | sed -n 's/.*pack res=\([0-9]*\/[0-9]*\).*/\1/p' | tail -1)"
  [ -n "$res" ] && [ "${res%/*}" = "${res#*/}" ]
}

# One step for a fresh process: register the active pack, load its archive, wait until it is
# resident, then load + parse every data row in order and request every archetype (typ) row.
do_pack_up() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-up" >&2; return 2; }
  local out data typs maps labels row attempt
  out="$(pack_action REGISTER_PACK register_pack 2>&1)"
  printf '%s\n' "$out" | grep -o 'pack cards=[^"]*\|pack store free[^"]*\|action=register_pack message=[^"]*' |
    awk '!seen[$0]++'
  case "$out" in *"feature ok action=register_pack"*) ;; *) return 1 ;; esac
  # The terminal result carries the counts: "pack registered d=<data> t=<typs> m=<maps> l=<labels> a=<archives>".
  data="$(printf '%s\n' "$out" | sed -n 's/.*pack registered d=\([0-9]*\) .*/\1/p' | head -1)"
  typs="$(printf '%s\n' "$out" | sed -n 's/.*pack registered d=[0-9]* t=\([0-9]*\) .*/\1/p' | head -1)"
  maps="$(printf '%s\n' "$out" | sed -n 's/.*pack registered d=[0-9]* t=[0-9]* m=\([0-9]*\) .*/\1/p' | head -1)"
  labels="$(printf '%s\n' "$out" | sed -n 's/.*pack registered d=[0-9]* t=[0-9]* m=[0-9]* l=\([0-9]*\) .*/\1/p' | head -1)"
  [ -n "$data" ] && [ -n "$typs" ] || { echo "[menu-ctl] pack counts not reported" >&2; return 1; }
  pack_action LOAD_PACK_ARCHIVE load_pack_archive 2>&1 | grep -o 'pack archive request[^"]*' | head -1
  for attempt in 1 2 3 4 5 6 7 8 9 10; do
    sleep 1
    out="$(pack_action INSPECT_PACK inspect_pack 2>&1)"
    pack_all_resident "$out" && break
  done
  printf '%s\n' "$out" | grep -o 'pack res=[^"]*\|pack stores[^"]*' | awk '!seen[$0]++'
  pack_all_resident "$out" || { echo "[menu-ctl] pack archives not resident" >&2; return 1; }
  row=0
  while [ "$row" -lt "$data" ]; do
    do_pack_load_data "$row" || return 1
    row=$((row + 1))
  done
  row=0
  while [ "$row" -lt "$typs" ]; do
    pack_action_param LOAD_PACK_TYP load_pack_typ "$row" 2>&1 | grep -o 'pack typ [0-9][^"]*' | head -1
    row=$((row + 1))
  done
  [ "${labels:-0}" -gt 0 ] && do_pack_labels
  echo "[menu-ctl] pack up: $data data rows parsed, $typs typ rows requested, ${labels:-0} labels"
  # Map activation writes engine bookkeeping; it stays an explicit step after the other checks.
  [ "${maps:-0}" -gt 0 ] && echo "[menu-ctl] ${maps} map rows: run $0 pack-load-map <row> when ready"
  return 0
}

do_pack_load_archive() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-load-archive" >&2; return 2; }
  pack_action LOAD_PACK_ARCHIVE load_pack_archive
  echo "[menu-ctl] wait ~3 s, then: $0 pack-inspect (archive flags 0x100001, re-parsed TOC n)"
}

do_pack_inspect() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-inspect" >&2; return 2; }
  pack_action INSPECT_PACK inspect_pack
}

# Game thread, all or nothing: every override target must be unloaded with no refs.
do_pack_revert() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-revert" >&2; return 2; }
  pack_action REVERT_PACK_OVERRIDES revert_pack_overrides
  echo "[menu-ctl] per-row result: $0 pack-notes | grep 'pack revert'"
}

do_pack_request() {
  case "${1:-}" in
    ''|*[!0-9]*) echo "usage: $0 pack-request <card index>" >&2; return 2 ;;
  esac
  [ "$#" -eq 1 ] || { echo "usage: $0 pack-request <card index>" >&2; return 2; }
  pack_action_param REQUEST_PACK_CARD request_pack_card "$1"
  echo "[menu-ctl] then wait ~5 s and run: $0 pack-card-show"
}

do_pack_load_data() {
  case "${1:-}" in
    ''|*[!0-9]*) echo "usage: $0 pack-load-data <data row>" >&2; return 2 ;;
  esac
  [ "$#" -eq 1 ] || { echo "usage: $0 pack-load-data <data row>" >&2; return 2; }
  pack_action_param LOAD_PACK_DATA load_pack_data "$1" || return 1
  # The read completes asynchronously; the pump action refuses ("retry") until it has.
  local attempt out
  for attempt in 1 2 3 4 5 6; do
    sleep 1
    out="$(pack_action PUMP_PACK_DATA pump_pack_data 2>&1)"
    case "$out" in
      *"feature ok action=pump_pack_data"*) printf '%s\n' "$out" | grep -o 'pack data [0-9]* parsed[^"]*' | head -1; return 0 ;;
      *"read pending"*) continue ;;
      *) printf '%s\n' "$out" | grep -o 'action=pump_pack_data[^"]*' | head -2; return 1 ;;
    esac
  done
  echo "[menu-ctl] pack data read never completed" >&2
  return 1
}

do_pack_load_map() {
  case "${1:-}" in
    ''|*[!0-9]*) echo "usage: $0 pack-load-map <map row>" >&2; return 2 ;;
  esac
  [ "$#" -eq 1 ] || { echo "usage: $0 pack-load-map <map row>" >&2; return 2; }
  local out
  out="$(pack_action_param LOAD_PACK_MAP load_pack_map "$1" 2>&1)"
  printf '%s\n' "$out" | grep -o 'pack map [^"]*' | awk '!seen[$0]++'
  case "$out" in *"feature ok action=load_pack_map"*) ;; *) return 1 ;; esac
  do_pack_finish_map "$1"
}

# Request a static collision bounds row keep-resident, then retry until the worker confirms the
# composite root, its box and its physics instances.
do_pack_load_bounds() {
  case "${1:-}" in
    ''|*[!0-9]*) echo "usage: $0 pack-load-bounds <bounds row>" >&2; return 2 ;;
  esac
  [ "$#" -eq 1 ] || { echo "usage: $0 pack-load-bounds <bounds row>" >&2; return 2; }
  local out attempt
  for attempt in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
    out="$(pack_action_param LOAD_PACK_BOUNDS load_pack_bounds "$1" 2>&1)"
    case "$out" in
      *"pack bounds $1 loaded"*)
        printf '%s\n' "$out" | grep -o 'pack bounds [0-9]* \(loaded\|box\)[^"]*' | awk '!seen[$0]++'
        case "$out" in *"feature ok action=load_pack_bounds"*) return 0 ;; *) return 1 ;; esac ;;
      *"requested status"*|*"load pending"*|*"contents pending"*)
        sleep 1
        continue ;;
      *)
        printf '%s\n' "$out" | grep -o 'action=load_pack_bounds[^"]*' | head -1
        return 1 ;;
    esac
  done
  echo "[menu-ctl] pack bounds never finished loading" >&2
  return 1
}

# Retry finish_pack_map: bounds load -> remove/initialise/reload -> entity confirmation. Status
# events are truncated, so progress is matched on the start of each message.
do_pack_finish_map() {
  case "${1:-}" in
    ''|*[!0-9]*) echo "usage: $0 pack-finish-map <map row>" >&2; return 2 ;;
  esac
  local out attempt
  for attempt in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
    sleep 1
    out="$(pack_action_param FINISH_PACK_MAP finish_pack_map "$1" 2>&1)"
    case "$out" in
      *"feature ok action=finish_pack_map"*)
        printf '%s\n' "$out" | grep -o 'pack map [0-9]* entities[^"]*\|pack map bounds[^"]*' | awk '!seen[$0]++'
        return 0 ;;
      *"reason=pack map load pending"*|*"reason=pack map contents pending"*|*"reason=pack map entities pending"*|*"reason=pack map [0-9]* initialised"*)
        printf '%s\n' "$out" | grep -o 'reason=pack map [0-9]* initialised[^"]*' | head -1
        continue ;;
      *)
        printf '%s\n' "$out" | grep -o 'pack map bounds[^"]*\|action=finish_pack_map[^"]*' | awk '!seen[$0]++'
        return 1 ;;
    esac
  done
  echo "[menu-ctl] pack map never finished loading" >&2
  return 1
}

do_pack_labels() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-labels" >&2; return 2; }
  pack_action ADD_PACK_LABELS add_pack_labels 2>&1 | grep -o 'action=add_pack_labels message=[^"]*' | tail -1
}

do_pack_load_typ() {
  case "${1:-}" in
    ''|*[!0-9]*) echo "usage: $0 pack-load-typ <typ row>" >&2; return 2 ;;
  esac
  [ "$#" -eq 1 ] || { echo "usage: $0 pack-load-typ <typ row>" >&2; return 2; }
  pack_action_param LOAD_PACK_TYP load_pack_typ "$1"
  echo "[menu-ctl] the archetypes register once the .ptyp streams in (a few seconds); then spawn-object"
}

# Spawn an entity by model name (joaat) through ACTION (SPAWN_VEHICLE / SPAWN_OBJECT). The game
# validates the model; the outcome arrives as plain status events, printed for a few seconds.
spawn_by_name() {
  local action_name="$1" name="$2" hash action i addrs block=""
  case "$name" in
    *[!a-z0-9_]*|'') echo "[menu-ctl] model names are lowercase [a-z0-9_]" >&2; return 2 ;;
  esac
  hash="$(PYTHONPATH="$ROOT/tools${PYTHONPATH:+:$PYTHONPATH}" "$PY" -c \
    'import sys; from gtavmenu_tools.hashes import joaat; print(joaat(sys.argv[1]))' "$name")" || return 1
  echo "[menu-ctl] spawn $name hash=$(printf '0x%08x' "$hash")"
  action="$(native_action_id "$action_name")" || return 1
  menu_command activate-action-param --argument "$(printf '0x%x' "$(( action | (hash << 32) ))")" \
    >/dev/null || return 1
  addrs="$(resolved_block_addrs)"
  [ -n "$addrs" ] && block="--address ${addrs##* }"
  for i in 1 2 3 4 5 6; do
    # shellcheck disable=SC2086
    run_client status --target-id "$TARGET_ID" --hook-status-name "$HOOK_STATUS_NAME" $block \
      2>/dev/null | sed -n 's/^ *"message": "\(.*\)",\{0,1\}$/\1/p' |
      grep -v '^worker tick=\|^hook a=' || true
    sleep 1
  done | awk '!seen[$0]++'
}

do_spawn_model() {
  [ "$#" -eq 1 ] || { echo "usage: $0 spawn-model <model name>" >&2; return 2; }
  spawn_by_name SPAWN_VEHICLE "$1"
}

do_spawn_object() {
  [ "$#" -eq 1 ] || { echo "usage: $0 spawn-object <model name>" >&2; return 2; }
  spawn_by_name SPAWN_OBJECT "$1"
}

do_spawn_ped() {
  [ "$#" -eq 1 ] || { echo "usage: $0 spawn-ped <model name>" >&2; return 2; }
  spawn_by_name SPAWN_PED "$1"
}

do_give_weapon() {
  [ "$#" -eq 1 ] || { echo "usage: $0 give-weapon <weapon name>" >&2; return 2; }
  spawn_by_name GIVE_WEAPON "$1"
}

# Upload a built runtime pack (PACK_DIR/resources/pack.cfg and every file it names, verified by
# readback) over FTP. Without a flag nothing is activated: select the pack on the Custom Packs page.
do_pack_upload() {
  local usage="usage: $0 pack-upload PACK_DIR [--activate|--activate-add]"
  case "$#:${2:-}" in
    1:|2:--activate|2:--activate-add) ;;
    *) echo "$usage" >&2; return 2 ;;
  esac
  [ -f "$1/resources/pack.cfg" ] || { echo "[menu-ctl] no pack descriptor: $1/resources/pack.cfg" >&2; return 2; }
  GTAV_TARGET="$ENGINE_TARGET" "$PY" tools/upload_runtime_pack.py "$1" ${2:+"$2"} --host "$PS5_HOST" --port "$PS5_FTP_PORT"
}

# Unlist a pack (packs/active first, then packs/installed); --purge also deletes <pack root>/<id>/.
do_pack_uninstall() {
  local usage="usage: $0 pack-uninstall PACK_ID [--purge]"
  case "$#:${2:-}" in
    1:|2:--purge) ;;
    *) echo "$usage" >&2; return 2 ;;
  esac
  "$PY" tools/upload_runtime_pack.py --uninstall "$1" ${2:+"$2"} --host "$PS5_HOST" --port "$PS5_FTP_PORT"
}

# Host-only: check a pack directory before uploading it (no console access).
do_pack_validate() {
  [ "$#" -ge 1 ] || { echo "usage: $0 pack-validate PACK_DIR [--against PACK_DIR ...]" >&2; return 2; }
  GTAV_TARGET="$ENGINE_TARGET" "$PY" tools/validate_runtime_pack.py "$@"
}

# Host: fetch the retail templates the PC vehicle converter reads (its --templates cache) from this
# console's game image over FTP (read-only range reads, no game keys), each verified against the
# target's template manifest; rerunning skips verified files. The image is mounted only while GTA V
# runs. --source file:///path/to/app0 reads a local copy of the game files instead.
do_fetch_templates() {
  local usage="usage: $0 fetch-templates [--source ftp://HOST:PORT/mnt/sandbox/<TITLE>_000/app0|file:///path/to/app0] [--cache DIR]"
  local source="" cache="$ROOT/build/retail-templates" manifest="data/retail_templates/$GTAV_TARGET.json"
  while [ "$#" -gt 0 ]; do
    case "$1" in
      --source | --cache)
        [ "$#" -ge 2 ] || { echo "$usage" >&2; return 2; }
        if [ "$1" = --source ]; then source="$2"; else cache="$2"; fi
        shift 2
        ;;
      *) echo "$usage" >&2; return 2 ;;
    esac
  done
  if [ "$GTAV_TARGET" = ppsa04263-01.010.002 ]; then
    manifest="data/retail_templates/ppsa04264-01.010.002.json"
    echo "[menu-ctl] $GTAV_TARGET: checking source against PPSA04264 01.010.002 pins ($manifest)"
  fi
  [ -f "$manifest" ] || { echo "[menu-ctl] no retail template manifest for $GTAV_TARGET ($manifest)" >&2; return 2; }
  if [ -z "$source" ]; then
    require_console_host || return 2
    local app0="/mnt/sandbox/${TARGET_TITLE_ID}_000/app0"
    source="ftp://$PS5_HOST:$PS5_FTP_PORT$app0"
    if ! curl -s --max-time 10 -I "$source/common.rpf" 2>/dev/null | grep -qi '^content-length:'; then
      echo "[menu-ctl] the game image is not mounted at $app0 on $PS5_HOST (it is mounted only while GTA V runs)." >&2
      echo "[menu-ctl]   Start GTA V on the console, then rerun: $0 fetch-templates" >&2
      echo "[menu-ctl]   Or read a local copy of the game files: $0 fetch-templates --source file:///path/to/app0" >&2
      return 1
    fi
  fi
  local -a export_args=()
  # From the console, also pick up what `export-templates` left in the menu's export directory.
  case "$source" in
    ftp://"$PS5_HOST":*) export_args=(--exports "ftp://$PS5_HOST:$PS5_FTP_PORT$CUSTOM_REMOTE/exports") ;;
  esac
  "$PY" tools/fetch_retail_templates.py --manifest "$manifest" --source "$source" --cache "$cache" \
    "${export_args[@]}" || return 1
  echo "[menu-ctl] templates ready in $cache: pass --templates $cache to the vehicle converter"
}

# Host: the archetype index of this game (stock archetype -> typ, box, lodDist) that convert-map, convert-mapmod
# and convert-mlo read, built from the game image's retail typs: one verified range read per typ at the offset
# pinned in data/archetype_index/<target>.json (no game keys). Same source rules as fetch-templates.
do_index_archetypes() {
  local usage="usage: $0 index-archetypes [--source ftp://HOST:PORT/mnt/sandbox/<TITLE>_000/app0|file:///path/to/app0] [--output FILE] [--force]"
  local source="" build="${GTAV_HOST_BUILD_DIR:-$ROOT/build}" output=""
  local -a force=()
  case "$build" in /*) ;; *) build="$ROOT/$build" ;; esac
  while [ "$#" -gt 0 ]; do
    case "$1" in
      --source | --output)
        [ "$#" -ge 2 ] || { echo "$usage" >&2; return 2; }
        if [ "$1" = --source ]; then source="$2"; else output="$2"; fi
        shift 2
        ;;
      --force) force=(--force); shift ;;
      *) echo "$usage" >&2; return 2 ;;
    esac
  done
  case "$output" in /* | '') ;; *) output="$CALLER_DIR/$output" ;; esac
  [ -n "$output" ] || output="$build/archetype-index/$GTAV_TARGET.json"
  if [ -z "$source" ]; then
    require_console_host || return 2
    local app0="/mnt/sandbox/${TARGET_TITLE_ID}_000/app0"
    source="ftp://$PS5_HOST:$PS5_FTP_PORT$app0"
    if ! curl -s --max-time 10 -I "$source/common.rpf" 2>/dev/null | grep -qi '^content-length:'; then
      echo "[menu-ctl] the game image is not mounted at $app0 on $PS5_HOST (it is mounted only while GTA V runs)." >&2
      echo "[menu-ctl]   Start GTA V on the console, then rerun: $0 index-archetypes" >&2
      echo "[menu-ctl]   Or read a local copy of the game files: $0 index-archetypes --source file:///path/to/app0" >&2
      return 1
    fi
  fi
  "$PY" -I tools/index_game_archetypes.py --target "$GTAV_TARGET" --source "$source" --output "$output" "${force[@]}" || return 1
  echo "[menu-ctl] archetype index ready: convert-map, convert-mapmod and convert-mlo read $output"
}

# Host: the converter's encrypted templates (retail .meta members the key-free fetch skips) come
# from the menu: EXPORT_RETAIL_FILE (param = row of `fetch_retail_templates.py --exportable`) reads
# one through the running game's update.rpf or common.rpf packfile, which decrypts and inflates it,
# and writes plaintext under the worker's current custom root. Require a new success note and pull
# each actual export into the cache, verified against the manifest even if the cache is warm.
# Needs GTA V running with the menu injected; never deletes an earlier export before replacement.
do_export_templates() {
  local usage="usage: $0 export-templates [--cache DIR]"
  local cache="$ROOT/build/retail-templates" manifest="data/retail_templates/$GTAV_TARGET.json"
  case "$#:${1:-}" in
    0:) ;;
    2:--cache) cache="$2" ;;
    *) echo "$usage" >&2; return 2 ;;
  esac
  # PPSA04263 (EU) runs PPSA04264's code; its export is checked against the PPSA04264 pins.
  if [ ! -f "$manifest" ] && [ "$GTAV_TARGET" = ppsa04263-01.010.002 ]; then
    manifest="data/retail_templates/ppsa04264-01.010.002.json"
    echo "[menu-ctl] $GTAV_TARGET: checking the export against $manifest"
  fi
  [ -f "$manifest" ] || { echo "[menu-ctl] no retail template manifest for $GTAV_TARGET ($manifest)" >&2; return 2; }
  local remote="$CUSTOM_REMOTE"
  local endpoint="ftp://$PS5_HOST:$PS5_FTP_PORT" notes_path rows line row cache_name name bytes
  local before last_note latest_note notes new_notes tries result pid
  local first_pid="" exports success
  local -a rows_list=()
  rows="$("$PY" tools/fetch_retail_templates.py --manifest "$manifest" --exportable)" || return 1
  [ -n "$rows" ] || { echo "[menu-ctl] the manifest has no encrypted template to export"; return 0; }
  mapfile -t rows_list <<< "$rows"
  for line in "${rows_list[@]}"; do
    read -r row cache_name name bytes <<< "$line"
    # Snapshot the shared /data notes BEFORE the action. An unreadable baseline cannot prove
    # freshness; the action must also confirm that the live worker exported through /data.
    before="$(curl --fail --silent --max-time 10 "$endpoint$remote/pack-notes.log" 2>/dev/null)" || before=""
    result="$(pack_action_param EXPORT_RETAIL_FILE export_retail_file "$row")" || { printf '%s\n' "$result"; return 1; }
    printf '%s\n' "$result"
    pid="$(printf '%s\n' "$result" | "$PY" -c '
import json, sys
try:
    result = json.load(sys.stdin)
    prefix = "feature ok action=export_retail_file message=export queued root="
    message = result["featureActionResult"]["message"]
    root = message[len(prefix):] if message.startswith(prefix) else ""
    pid = result["pid"]
    if result["featureActionSucceeded"] is not True or root != "data" or type(pid) is not int or pid <= 0:
        raise ValueError("live worker export requires shared /data")
    print(pid)
except (KeyError, TypeError, ValueError) as error:
    print(f"[menu-ctl] cannot identify this worker export: {error}; inject the current worker in a fresh process", file=sys.stderr)
    sys.exit(1)
')" || return 1
    if [ -n "$first_pid" ] && [ "$pid" != "$first_pid" ]; then
      echo "[menu-ctl] the worker changed during export; stop and collect a fresh session" >&2
      return 1
    fi
    first_pid="$pid"
    notes_path="$remote/pack-notes.log"
    exports="$endpoint$remote/exports"
    last_note="$(printf '%s\n' "$before" | sed -n 's/^\([0-9][0-9]*\) GTAVMenu pack .*/\1/p' | tail -n 1)"
    if [ -z "$last_note" ]; then
      echo "[menu-ctl] no readable pack-note baseline at $notes_path; export is unverified, rerun after checking pack-notes" >&2
      return 1
    fi
    success=""
    for tries in $(seq 1 30); do
      notes="$(curl --fail --silent --max-time 10 "$endpoint$notes_path" 2>/dev/null)" || notes=""
      latest_note="$(printf '%s\n' "$notes" | sed -n 's/^\([0-9][0-9]*\) GTAVMenu pack .*/\1/p' | tail -n 1)"
      if [ -n "$latest_note" ] && [ "$latest_note" -lt "$last_note" ]; then
        echo "[menu-ctl] pack-note sequence reset during export; stop and collect a fresh session" >&2
        return 1
      fi
      new_notes="$(printf '%s\n' "$notes" | awk -v after="$last_note" '$1 + 0 > after + 0 && / pack export /')"
      if printf '%s\n' "$new_notes" | grep -q " pack export FAILED"; then
        printf '%s\n' "$new_notes" >&2
        echo "[menu-ctl] the menu refused the export of $name (see the line above)" >&2
        return 1
      fi
      success="$(printf '%s\n' "$new_notes" | grep -E " pack export [^ ]+ bytes=$bytes sha=[0-9a-f]{16} row=$row$" || true)"
      [ -n "$success" ] && break
      sleep 1
    done
    if [ -z "$success" ]; then
      echo "[menu-ctl] no fresh success for export row $row ($name) after $tries polls; check $0 pack-notes" >&2
      return 1
    fi
    printf '%s\n' "$success"
    "$PY" tools/fetch_retail_templates.py --manifest "$manifest" --exports "$exports" --refresh-exports \
      --cache "$cache" --only "$cache_name" || return 1
  done
  "$PY" tools/fetch_retail_templates.py --manifest "$manifest" --cache "$cache" --check || true
  echo "[menu-ctl] exported templates are in $cache; the rest come from: $0 fetch-templates"
}

# End-user install: validate the pack, upload it (verified by readback; the uploader re-checks the
# merge with the console's active packs for --activate-add), then name the in-game step.
do_pack_install() {
  require_console_host || return 2
  local usage="usage: $0 pack-install PACK_DIR [--activate|--activate-add] [--capacity-mode stock|model-only|full|unknown]"
  [ "$#" -ge 1 ] || { echo "$usage" >&2; return 2; }
  local pack_dir="$1" activation="" capacity_mode=""
  local -a capacity_args=() activation_args=()
  shift
  while [ "$#" -gt 0 ]; do
    case "$1" in
      --activate|--activate-add)
        [ -z "$activation" ] || { echo "$usage" >&2; return 2; }
        activation="$1"; activation_args=("$1"); shift ;;
      --capacity-mode)
        [ "$#" -ge 2 ] && [ -z "$capacity_mode" ] || { echo "$usage" >&2; return 2; }
        case "$2" in stock|model-only|full|unknown) ;; *) echo "$usage" >&2; return 2 ;; esac
        capacity_mode="$2"; capacity_args=("$1" "$2"); shift 2 ;;
      *) echo "$usage" >&2; return 2 ;;
    esac
  done
  [ -f "$pack_dir/resources/pack.cfg" ] || { echo "[menu-ctl] no pack descriptor: $pack_dir/resources/pack.cfg" >&2; return 2; }
  local report pack_id
  report="$(GTAV_TARGET="$ENGINE_TARGET" "$PY" tools/validate_runtime_pack.py "$pack_dir" "${capacity_args[@]}")" || return 1
  printf '%s\n' "$report"
  pack_id="$(printf '%s\n' "$report" | sed -n 's/.* OK pack=\([^ ]*\).*/\1/p' | head -1)"
  GTAV_TARGET="$ENGINE_TARGET" "$PY" tools/upload_runtime_pack.py "$pack_dir" "${activation_args[@]}" "${capacity_args[@]}" --host "$PS5_HOST" --port "$PS5_FTP_PORT" ||
    return 1
  if [ -n "$activation" ]; then
    echo "[menu-ctl] installed and selected $pack_id. In game: Custom Packs -> Load selected packs"
  else
    echo "[menu-ctl] installed $pack_id. In game: Custom Packs -> Manage Packs -> select $pack_id, then Custom Packs -> Load"
  fi
  echo "[menu-ctl] a GTA session loads packs once: restart GTA before loading a different selection"
}

# ---- PC mod converters (convert-*) and pack authoring (author-*): tools/convert.py ---------------------------------
# Each converter copies the mod (untrusted data, symbolic links refused) into a fresh <build>/convert-<kind>/<id>/input,
# converts that copy with the converters in tools/, builds the pack into <build>/custom-assets/<id>, checks it with
# tools/validate_runtime_pack.py and installs it like pack-install (--install, --activate) or prints the command that
# does. <build> is GTAV_HOST_BUILD_DIR (default build/); retail templates come from the fetch-templates cache.
# tools/convert.py runs from the checkout root like every tool here: it names this script in its messages, takes
# relative paths from the caller's directory and runs the tools with $PY; GTAV_TARGET is the explicit target or empty
# (the engine checks then use their strictest baseline).
convert_command() {
  MENU_CTL="$0" MENU_CTL_CALLER_DIR="$CALLER_DIR" MENU_CTL_PYTHON="$PY" GTAV_TARGET="$ENGINE_TARGET" \
    "$PY" -I "$ROOT/tools/convert.py" "$@"
}

# Read packs/installed and packs/active over FTP (no changes); see tools/upload_runtime_pack.py --list.
do_pack_list() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-list" >&2; return 2; }
  "$PY" tools/upload_runtime_pack.py --list --host "$PS5_HOST" --port "$PS5_FTP_PORT"
}

# The running session's "GTAVMenu pack ..." lines, written by the worker about once a second
# (src/module/klog.c). Survives klog delivery gaps and the status ring; overwritten per session. The worker keeps
# only the last 128 lines: --follow polls the file (every --interval seconds, default 1) and appends each line
# once to --out (default build/pack-notes/<time>.log) and stdout, so a busy multi-pack load loses nothing; lines
# that still left the ring between two polls show as a `# GAP:` line (tools/pack_notes.py merge). Runs until
# Ctrl-C, or --for SECONDS.
do_pack_notes() {
  local usage="usage: $0 pack-notes [--follow [--out FILE] [--interval SECONDS] [--for SECONDS]]"
  local follow="" out="" interval=1 limit=""
  while [ "$#" -gt 0 ]; do
    case "$1" in
      --follow) follow=1; shift ;;
      --out | --interval | --for)
        [ "$#" -ge 2 ] || { echo "$usage" >&2; return 2; }
        case "$1" in
          --out) out="$2" ;;
          --interval) interval="$2" ;;
          --for) limit="$2" ;;
        esac
        shift 2
        ;;
      *) echo "$usage" >&2; return 2 ;;
    esac
  done
  [[ "$interval" =~ ^[1-9][0-9]{0,2}$ ]] && { [ -z "$limit" ] || [[ "$limit" =~ ^[1-9][0-9]{0,5}$ ]]; } || {
    echo "$usage (whole seconds)" >&2
    return 2
  }
  if [ -z "$follow" ]; then
    [ -z "$out$limit" ] && [ "$interval" = 1 ] || { echo "$usage" >&2; return 2; }
  else
    out="${out:-$ROOT/build/pack-notes/$(date +%Y%m%d-%H%M%S).log}"
    mkdir -p -- "$(dirname -- "$out")" || return 1
    local state="$out.state" started=$SECONDS
    rm -f -- "$state"
    echo "[menu-ctl] following pack notes every ${interval}s into $out (Ctrl-C stops)" >&2
    while [ -z "$limit" ] || [ $((SECONDS - started)) -lt "$limit" ]; do
      game_custom_cat pack-notes.log 2> /dev/null | "$PY" -I "$ROOT/tools/pack_notes.py" merge --state "$state" |
        tee -a -- "$out"
      sleep "$interval"
    done
    return 0
  fi
  local notes
  notes="$(game_custom_cat pack-notes.log)"
  if [ -z "$notes" ]; then
    echo "[menu-ctl] no pack notes at $CUSTOM_REMOTE/pack-notes.log; custom assets require shared game /data" >&2
    return 1
  fi
  printf '%s\n' "$notes"
}

# A run's pack-notes lines against its expectation file (pass:/pass>=N:/fail: regex rules; tools/pack_notes.py
# check): the followed log given as NOTES (pack-notes --follow --out), else the console's current pack-notes.
do_pack_check() {
  local usage="usage: $0 pack-check EXPECT_FILE [NOTES_FILE]"
  [ "$#" -ge 1 ] && [ "$#" -le 2 ] || { echo "$usage" >&2; return 2; }
  [ -f "$1" ] || { echo "[menu-ctl] no expectation file: $1" >&2; return 2; }
  if [ "$#" -eq 2 ]; then
    [ -f "$2" ] || { echo "[menu-ctl] no notes file: $2" >&2; return 2; }
    "$PY" -I "$ROOT/tools/pack_notes.py" check "$1" "$2"
    return
  fi
  require_console_host || return 2
  local notes
  notes="$(game_custom_cat pack-notes.log)"
  [ -n "$notes" ] || { echo "[menu-ctl] no pack notes yet" >&2; return 1; }
  printf '%s\n' "$notes" | "$PY" -I "$ROOT/tools/pack_notes.py" check "$1"
}

# Custom Packs selection and one-press load (worker-side actions; see custom_pack_select.inc).
do_pack_select() {
  case "${1:-}" in
    ''|*[!0-9]*) echo "usage: $0 pack-select <installed pack index>" >&2; return 2 ;;
  esac
  [ "$#" -eq 1 ] || { echo "usage: $0 pack-select <installed pack index>" >&2; return 2; }
  pack_action_param TOGGLE_PACK_ACTIVE toggle_pack_active "$1"
}

# Debug undo of the one-press load's `hide` rows: REMOVE_MODEL_HIDE for every applied row (param
# 0xffff of PACK_HIDE; custom_pack_hide.inc). Each removed row is a "pack unhide" pack-notes line.
do_pack_unhide() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-unhide" >&2; return 2; }
  pack_action_param PACK_HIDE pack_hide 65535
}

do_pack_autoload() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-autoload" >&2; return 2; }
  pack_action_param PACK_AUTOLOAD pack_autoload 0
  echo "[menu-ctl] progress and the result arrive as toasts / 'pack autoload done|failed' status events"
}

do_pack_card_show() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-card-show" >&2; return 2; }
  pack_action SHOW_PACK_CARD show_pack_card
  echo "[menu-ctl] expect 'pack card shown dict=<dict> tex=<texture> res=<w>x<h>' in: $0 status"
}

do_pack_card_release() {
  [ "$#" -eq 0 ] || { echo "usage: $0 pack-card-release" >&2; return 2; }
  pack_action RELEASE_PACK_CARD release_pack_card
  echo "[menu-ctl] expect 'pack card released dict=<dict> loaded=<0|1>' in: $0 status within a second"
}

do_map_upload() {
  if [ "$#" -gt 1 ]; then
    echo "usage: $0 map-upload [package-dir]" >&2
    return 2
  fi
  local package="${1:-build/maps/gtavmenu-test-yard}"
  if [ "$#" -eq 0 ]; then
    make custom-map
  fi
  "$PY" tools/prepare_map.py --verify-package "$package"
  local map_file="$package/map.cfg"
  local readback
  readback="$(mktemp /tmp/gtavmenu-map-readback.XXXXXX)"
  ftp_mkdir "$CUSTOM_REMOTE"
  ftp_mkdir "$CUSTOM_REMOTE/maps"
  if ! ftp_put "$map_file" "$MAP_REMOTE"; then
    rm -f "$readback"
    echo "[menu-ctl] map upload failed" >&2
    return 1
  fi
  if ! curl --fail --silent --show-error --max-time 30 \
      "ftp://$PS5_HOST:$PS5_FTP_PORT$MAP_REMOTE" -o "$readback"; then
    rm -f "$readback"
    echo "[menu-ctl] could not read back uploaded map" >&2
    return 1
  fi
  if ! cmp -s "$map_file" "$readback"; then
    rm -f "$readback"
    echo "[menu-ctl] uploaded map readback differs" >&2
    return 1
  fi
  rm -f "$readback"
  echo "[menu-ctl] verified map uploaded to $MAP_REMOTE"
}

# The loader's sandbox nullfs route was retired after the 2026-10-04 teardown failure (normal title
# exit walked the retained mount into system sandboxes and crashed ShellUI). Its code and commands
# are retired; the old CUSTOM_MOUNT=1 request still refuses before any I/O.
refuse_retired_custom_mount() {
  [ "${CUSTOM_MOUNT:-0}" = "1" ] || return 0
  echo "[menu-ctl] CUSTOM_MOUNT is retired: the sandbox nullfs route failed hardware teardown" >&2
  echo "[menu-ctl] custom assets require console /data shared with GTA by ShadowMountPlus or the HEN setup" >&2
  exit 2
}

# Resolve action ids from the production ABI rows instead of copying numeric values into this
# operator script. feature_actions.def holds every action's id (native_bridge.h builds the enum from
# it), so it stays the single source of truth as feature actions are added.
native_action_id() {
  local name="$1" ids
  ids="$(sed -n \
    "s/^GTAV_[A-Z_]*_NAME(${name},[[:space:]]*\([0-9][0-9]*\),.*/\1/p" \
    include/gtavmenu/feature_actions.def)"
  case "$ids" in
    ''|*[!0-9]*)
      echo "[menu-ctl] could not resolve unique action id for $name" >&2
      return 1
      ;;
  esac
  printf '%s\n' "$ids"
}

do_map_action() {
  if [ "$#" -ne 1 ]; then
    echo "[menu-ctl] internal map action error" >&2
    return 2
  fi
  local action
  action="$(native_action_id "$1")"
  menu_command activate-action --argument "$action"
}

do_map_clear() {
  # Cancellation may report "no active map load"; the mailbox command still acknowledges it.
  # Always follow it with the game-thread deletion action so this is safe during or after a load.
  do_map_action CANCEL_MAP_LOAD
  do_map_action CLEAR_SPAWNED_ALL
}

# Read-only health report: GTA foreground, frame-hook heartbeat, menu status. ps5debug
# is used only for the foreground/status query (safe -- diagnostic, not pre-hook).
do_doctor() {
  echo "[menu-ctl] === doctor ==="
  echo "[menu-ctl] foreground:"
  run_client foreground 2>/dev/null | grep -iE '"pid"|titleId|appVersion' || echo "  (ps5debug unreachable)"
  # Frame-hook heartbeat: the loader broker probes the hook's fire count over a fixed
  # window at inject time (file logging is disabled in the worker, so this loader-side
  # probe -- not the worker's status events -- is what lands in the payload log). A
  # climbing count => the PLAYER_PED_ID native is firing per frame. (The worker's own
  # calls=N (+d) / ctx_hits=M (+e) events are readable via
  # 'status --pid <pid> --address <probe@0x...>'.)
  echo "[menu-ctl] frame-hook heartbeat (loader broker probe, from last inject; read idle):"
  ftp_cat "$PAYLOAD_LOG_REMOTE" 2>/dev/null \
    | grep -aE "broker:|thunk fires=" | tail -3 | sed 's/^/  /' \
    || echo "  (no frame-hook telemetry in payload log yet)"
  echo "[menu-ctl] menu worker status:"
  # Resolve the status block by symbol, as `status` and `menu_command` do: the client's own scan only
  # sweeps small writable anonymous maps, so on the frame-hook lane (and more so on the ptrace-free
  # lane, whose region is RWX) it reports a perfectly healthy worker as missing.
  local doctor_status_arg=""
  doctor_status="$(resolved_symbol_addr gtav_menu_status)"
  [ -n "$doctor_status" ] && doctor_status_arg="--address $doctor_status"
  run_client status --target-id "$TARGET_ID" --hook-status-name "$HOOK_STATUS_NAME" \
    $doctor_status_arg 2>/dev/null \
    | grep -iE '"stateName"|"ticks"|"visible"|"lastErrorName"' | sed 's/^/  /' || echo "  (not running)"
}

parse_start_args() {
  # These defaults mirror make/profiles/production.mk. Command-line switches are deliberate,
  # visible deviations for diagnosis; the normal path is the validated complete profile.
  SHOW_AFTER_START=0
  PERSIST_ENABLE=0
  BOOT_POOLS_ARG=""  # empty = the target manifest's features.bootPools
  SCRIPT_GLOBALS_ENABLE="${SCRIPT_GLOBALS:-1}"
  VEHICLE_PREVIEW_ENABLE="${GTAV_MENU_ENABLE_VEHICLE_PREVIEW:-1}"
  INSTRUCTIONAL_SCALEFORM_ENABLE="${GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM:-1}"
  PHASE_RENDERER_ENABLE=1
  INJECT_GUARD_ENABLE=1
  PAD_HOOK_ENABLE=0
  WORKER_KLOG_ENABLE="${WORKER_KLOG:-1}"
  QUIT_GUARD_ENABLE="${QUIT_GUARD:-1}"
  QUIT_GUARD_APPSTATE_ENABLE="${QUIT_GUARD_APPSTATE:-1}"
  PREFLIGHT_ENABLE=1
  CAVE_LANE_ENABLE=1
  GENTLE_POLL_ENABLE="${GENTLE_POLL:-0}"

  for a in "$@"; do
    case "$a" in
      --no-show) SHOW_AFTER_START=0 ;;
      --show) SHOW_AFTER_START=1 ;;
      --persist) PERSIST_ENABLE=1 ;;
      --no-persist) PERSIST_ENABLE=0 ;;
      --boot-pools) BOOT_POOLS_ARG=1 ;;
      --no-boot-pools) BOOT_POOLS_ARG=0 ;;
      --script-globals) SCRIPT_GLOBALS_ENABLE=1 ;;
      --no-script-globals) SCRIPT_GLOBALS_ENABLE=0 ;;
      --vehicle-preview) VEHICLE_PREVIEW_ENABLE=1 ;;
      --no-vehicle-preview) VEHICLE_PREVIEW_ENABLE=0 ;;
      --native-scaleform) INSTRUCTIONAL_SCALEFORM_ENABLE=1 ;;
      --no-native-glyphs) INSTRUCTIONAL_SCALEFORM_ENABLE=0 ;;
      --klog) WORKER_KLOG_ENABLE=1 ;;
      --no-klog) WORKER_KLOG_ENABLE=0 ;;
      --quit-guard) QUIT_GUARD_ENABLE=1 ;;
      --no-quit-guard) QUIT_GUARD_ENABLE=0 ;;
      --quit-appstate) QUIT_GUARD_APPSTATE_ENABLE=1 ;;
      --no-quit-appstate) QUIT_GUARD_APPSTATE_ENABLE=0 ;;
      --gentle-poll) GENTLE_POLL_ENABLE=1 ;;
      --no-gentle-poll) GENTLE_POLL_ENABLE=0 ;;
      --force)
        echo "[menu-ctl] --force is unsafe/unsupported: fully relaunch GTA before another inject." >&2
        exit 2
        ;;
      *)
        echo "[menu-ctl] unknown option: $a" >&2
        exit 2
        ;;
    esac
  done
}

# Build the injected menu worker ELF (PLAYER_PED_ID frame-hook variant). Leaves it at
# $FRAME_HOOK_ELF. The menu is useless without controller input, so verify the
# pad-input code actually made it into the binary before injecting.
build_feature_menu_elf() {
  echo "[menu-ctl] building frame-hook menu worker ELF (playerped, pad_input=1, " \
    "pad_hook=$PAD_HOOK_ENABLE, vehicle_preview=$VEHICLE_PREVIEW_ENABLE, " \
    "native_glyphs=$INSTRUCTIONAL_SCALEFORM_ENABLE, worker_klog=$WORKER_KLOG_ENABLE, " \
    "quit_guard=$QUIT_GUARD_ENABLE/appstate=$QUIT_GUARD_APPSTATE_ENABLE, custom_packs=$CUSTOM_PACKS_ENABLE) ..."
  # The profile stamp records every delivery-sensitive gate, so Make rebuilds when a command
  # changes context, persistence, logging, renderer, or injection settings.
  # The scePadReadState GOT-swap (PAD_HOOK=1) masks the menu's own buttons (and the open
  # chord's DpadLeft) from the game at the HID layer -- this is what stops R1+Left from
  # skipping the radio station when opening in a vehicle. It is OFF by default because the
  # GOT-swap mprotect needs jailbreak privileges and crashes the game on inject without
  # them. The validated production profile leaves the pad hook disabled.
  make feature-menu-frame-hook-playerped-build ENABLE_PAD_INPUT=1 PAD_HOOK="$PAD_HOOK_ENABLE" \
    FEATURE_MENU_GATE_MAINTHREAD=1 \
    FRAME_HOOK_SELF_START_WORKER="${SELF_START_WORKER:-0}" \
    GTAV_MENU_ENABLE_VEHICLE_PREVIEW="$VEHICLE_PREVIEW_ENABLE" \
    CUSTOM_PACKS="$CUSTOM_PACKS_ENABLE" \
    GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM="$INSTRUCTIONAL_SCALEFORM_ENABLE" \
    RENDER_PHASE_INTERCEPT="$PHASE_RENDERER_ENABLE" \
    GTAV_MENU_PHASE_DRAW_LIST="$PHASE_RENDERER_ENABLE" \
    SCRIPT_GLOBALS="$SCRIPT_GLOBALS_ENABLE" \
    GTAV_MENU_ENABLE_WORKER_KLOG="$WORKER_KLOG_ENABLE" \
    GTAV_MENU_ENABLE_QUIT_GUARD="$QUIT_GUARD_ENABLE" \
    GTAV_MENU_QUIT_GUARD_APPSTATE="$QUIT_GUARD_APPSTATE_ENABLE" \
    WORKER_REQUIRE_CONTEXT="${WORKER_REQUIRE_CONTEXT_ENABLE:-0}" >/dev/null
  if [ ! -f "$FRAME_HOOK_ELF" ] || ! grep -aq "pad input ready" "$FRAME_HOOK_ELF"; then
    echo "[menu-ctl] !! frame-hook ELF build failed or lacks pad-input code" >&2
    exit 1
  fi
  if [ "$PAD_HOOK_ENABLE" = "1" ]; then
    if ! grep -aq "pad hook installed" "$FRAME_HOOK_ELF"; then
      echo "[menu-ctl] !! frame-hook ELF lacks pad-hook code (PAD_HOOK build mismatch)" >&2
      exit 1
    fi
    echo "[menu-ctl] pad hook ENABLED: needs healthy mprotect privileges"
  fi
  if [ "$WORKER_KLOG_ENABLE" = "1" ]; then
    echo "[menu-ctl] worker kernel-log ENABLED (default): stream crash logs with './menu-ctl.sh logs --kernel' (--no-klog to disable)"
  fi
  if [ "$QUIT_GUARD_ENABLE" = "1" ]; then
    if [ "$QUIT_GUARD_APPSTATE_ENABLE" = "1" ]; then
      echo "[menu-ctl] teardown guard ENABLED incl. app-state listener (HW-unverified; --no-quit-appstate drops just that, --no-quit-guard disables all)"
    else
      echo "[menu-ctl] teardown guard ENABLED (frame-hook heartbeat watchdog only)"
    fi
  fi
  echo "[menu-ctl] frame-hook ELF: $FRAME_HOOK_ELF"
}

# The ptrace-free cave loader never starts a worker thread itself. Refuse a final worker artifact
# whose symbol table disagrees with the requested self-start profile; this check runs both after the
# standalone worker build and after the loader build, because the latter embeds (and may rebuild)
# the worker. The loader repeats this gate from the embedded bytes before worker mapping and hook
# installation; its cave bootstrap may already have reserved memory in the game at that point.
verify_worker_self_start_profile() {
  local symbol symbols found
  command -v llvm-nm >/dev/null 2>&1 || {
    echo "[menu-ctl] !! llvm-nm is required to verify the worker self-start profile" >&2
    exit 1
  }
  if ! symbols="$(llvm-nm --defined-only "$FRAME_HOOK_ELF" 2>/dev/null)"; then
    echo "[menu-ctl] !! cannot read worker symbols; refusing deployment before target contact" >&2
    exit 1
  fi
  for symbol in gtav_frame_hook_self_start_rc gtav_frame_hook_self_start_authorized; do
    found=0
    if awk -v name="$symbol" '$3 == name { found=1 } END { exit !found }' <<<"$symbols"; then
      found=1
    fi
    if [ "${SELF_START_WORKER:-0}" = "1" ] && [ "$found" != "1" ]; then
      echo "[menu-ctl] !! cave worker lacks $symbol; refusing deployment before target contact" >&2
      exit 1
    fi
    if [ "${SELF_START_WORKER:-0}" != "1" ] && [ "$found" = "1" ]; then
      echo "[menu-ctl] !! non-cave worker unexpectedly exports $symbol; refusing mixed profile" >&2
      exit 1
    fi
  done
}

# Build the injected worker ELF and stage it on the console over FTP. Shared by the
# inject-now (cave-inject) and wait-then-inject (watch) lanes.
stage_worker_elf() {
  build_feature_menu_elf
  verify_worker_self_start_profile
  echo "[menu-ctl] uploading feature-menu ELF to $PAYLOAD_INJECT_ELF_REMOTE ..."
  ftp_rm "$PAYLOAD_INJECT_ELF_REMOTE"
  if ! ftp_put "$FRAME_HOOK_ELF" "$PAYLOAD_INJECT_ELF_REMOTE"; then
    echo "[menu-ctl] !! failed to upload feature-menu ELF over FTP" >&2
    exit 1
  fi
}

# Build the SDK payload loader (maps the worker into GTA + writes the PLAYER_PED_ID
# frame hook from the broker the worker publishes). Any extra make vars are forwarded
# -- watch passes PAYLOAD_LOADER_WAIT_FOR_GAME=1 so the loader parks until GTA is up.
build_payload_loader() {
  local phase_install="${PHASE_RENDERER_ENABLE:-0}"
  echo "[menu-ctl] building standalone payload loader (inject + frame-hook broker) ..."
  # The guard is mandatory: the external eboot jump/mapped gateway cannot yet be reconciled or
  # unmapped safely inside the same game process. Forward the complete worker profile too: the
  # build stamp covers loader and embedded-worker settings, so changing the loader's wait/mount
  # variables must not silently rebuild a different worker after stage_worker_elf uploaded it.
  make payload-loader-build PAYLOAD_LOADER_INJECT=1 PAYLOAD_LOADER_INSTALL_BROKER="${PAYLOAD_LOADER_INSTALL_BROKER:-1}" \
    ENABLE_PAD_INPUT=1 PAD_HOOK="$PAD_HOOK_ENABLE" \
    FEATURE_MENU_GATE_MAINTHREAD=1 \
    FRAME_HOOK_SELF_START_WORKER="${SELF_START_WORKER:-0}" \
    GTAV_MENU_ENABLE_VEHICLE_PREVIEW="$VEHICLE_PREVIEW_ENABLE" \
    GTAV_MENU_ENABLE_INSTRUCTIONAL_SCALEFORM="$INSTRUCTIONAL_SCALEFORM_ENABLE" \
    RENDER_PHASE_INTERCEPT="$phase_install" \
    GTAV_MENU_PHASE_DRAW_LIST="$phase_install" \
    SCRIPT_GLOBALS="$SCRIPT_GLOBALS_ENABLE" \
    GTAV_MENU_ENABLE_WORKER_KLOG="$WORKER_KLOG_ENABLE" \
    GTAV_MENU_ENABLE_QUIT_GUARD="$QUIT_GUARD_ENABLE" \
    GTAV_MENU_QUIT_GUARD_APPSTATE="$QUIT_GUARD_APPSTATE_ENABLE" \
    WORKER_REQUIRE_CONTEXT="${WORKER_REQUIRE_CONTEXT_ENABLE:-0}" \
    PAYLOAD_LOADER_INSTALL_RENDER_PHASE="$phase_install" \
    PAYLOAD_LOADER_INJECT_GUARD="${INJECT_GUARD_ENABLE:-1}" \
    CUSTOM_PACKS="$CUSTOM_PACKS_ENABLE" \
    PAYLOAD_LOADER_PROBE_NOSTOP="${PROBE_NOSTOP:-1}" \
    PAYLOAD_LOADER_NOSTOP_IO="${NOSTOP_IO:-1}" "$@" >/dev/null
  if [ ! -f "$PAYLOAD_LOADER_ELF" ]; then
    echo "[menu-ctl] !! build failed: $PAYLOAD_LOADER_ELF not produced" >&2
    echo "[menu-ctl]    (needs the PS5 payload SDK; see PS5_PAYLOAD_SDK in make/config.mk)" >&2
    exit 1
  fi
  # payload-loader-build embeds the worker and can trigger a profile-sensitive worker rebuild.
  # Recheck the final artifact so staging and embedding cannot silently diverge.
  verify_worker_self_start_profile
}

# Confirm the inject landed and the worker loop is alive, then pin the control channel
# to the injected pid and (optionally) open the menu. Takes the payload log as $1. The
# payload's probe is ground truth: ticks=A->B with B>A means the worker loop is running
# in the injected process. Shared by cave-inject and watch.
report_inject_result() {
  local log="$1"
  if ! printf '%s\n' "$log" | grep -q "inject: overall OK"; then
    echo "[menu-ctl] !! injection did not report success -- see the inject lines above." >&2
    return 1
  fi
  if [ "${PHASE_RENDERER_ENABLE:-0}" = "1" ] && \
     ! printf '%s\n' "$log" | grep -q "render-phase: installed and verified"; then
    echo "[menu-ctl] !! worker is live but the default phase renderer was not verified." >&2
    echo "[menu-ctl]    Fully close GTA; this process is quarantined and must not be reused." >&2
    return 1
  fi
  local ticks a b injected_pid fg_pid boot_pool
  # Boot-time pool growth (watch only): one summary line per served instance.
  boot_pool="$(printf '%s\n' "$log" | grep -oE 'boot-pool: (target=.*|no profile.*|no bound.*|not enabled.*|refused.*)' | tail -1 || true)"
  if [ -n "$boot_pool" ]; then
    echo "[menu-ctl] $boot_pool"
  fi
  ticks="$(printf '%s\n' "$log" | grep -oE 'ticks=[0-9]+->[0-9]+' | tail -1 || true)"
  a="${ticks#ticks=}"; a="${a%%->*}"; b="${ticks##*->}"
  # Persistent logs contain the daemon owner's pid before the target pid. Bind controls to the
  # successful injection record, never the first incidental `pid=` in the log. One-shot loaders
  # predate the parenthesized pid field, so retain a target-specific fallback for them.
  # The one-shot loader still emits the older line without `(pid=N)`. Under set -e + pipefail,
  # a no-match here would abort the entire launcher before the fallback below can run.
  injected_pid="$(printf '%s\n' "$log" | grep -oE 'inject: overall OK \(pid=[0-9]+\)' | tail -1 | grep -oE '[0-9]+' | tail -1 || true)"
  if [ -z "$injected_pid" ]; then
    injected_pid="$(printf '%s\n' "$log" | grep -oE 'found game [^ ]+ pid=[0-9]+' | tail -1 | grep -oE 'pid=[0-9]+' | cut -d= -f2 || true)"
  fi
  if [ -n "$b" ] && [ -n "$a" ] && [ "$b" -gt "$a" ] 2>/dev/null; then
    echo "[menu-ctl] menu worker is ALIVE in pid $injected_pid (ticks $a->$b)."
  else
    echo "[menu-ctl] !! worker did not tick (ticks=$ticks); it mapped but isn't looping." >&2
    return 1
  fi

  # 5. Pin the control channel at the injected pid (ps5debug otherwise targets the
  # foreground pid, which may be the title's other eboot), then show the menu.
  [ -n "$injected_pid" ] && TARGET_PID_ARGS="--pid $injected_pid"
  RUN_CLIENT_TIMEOUT=20
  # Best effort: the worker is already running, so a silent or unreachable ps5debug only skips this note.
  fg_pid="$(run_client foreground 2>/dev/null | grep -oE '"pid"[: ]+[0-9]+' | grep -oE '[0-9]+' | head -1 || true)"
  if [ -n "$fg_pid" ] && [ -n "$injected_pid" ] && [ "$fg_pid" != "$injected_pid" ]; then
    echo "[menu-ctl] note: ps5debug foreground pid=$fg_pid != injected pid=$injected_pid (two-eboot decoy)."
  fi
  if [ "$SHOW_AFTER_START" = "1" ]; then
    menu_command show >/dev/null 2>&1 || true  # best-effort; menu also opens with R1+D-pad Left
  fi
  RUN_CLIENT_TIMEOUT=""
  echo "[menu-ctl] menu running. Open/toggle with R1+D-pad Left."
  echo "[menu-ctl] controls: D-pad Up/Down rows, Cross select, Circle or D-pad Left back; D-pad Left at root hides."
  echo "[menu-ctl] vehicle spawn, weapons, and skin drain on the game thread via the frame hook."
}

# cave-inject: GTA must already be in Story Mode with player control. Build + stage the worker,
# one-shot loader, deploy it, and confirm the inject landed right away.

# watch: deploy a loader that PARKS on the console and injects itself once GTA reaches
# stable player-world readiness -- so you can run this BEFORE launching GTA. The loader waits for
# the GTA foreground big-app, then polls a read-only game-memory anchor and only injects
# once it reports the player exists in the world (player control). Injecting any earlier
# (boot / update / story-select / mid-load) is destructive -- it crashes the load.
# Game-mode selection is intentionally outside this boot/loading readiness predicate.
#
# Default anchor = the local player ped: PLAYER_PED_ID resolves ped = *(*(0x51cf258)+8),
# and ped != 0 means the player is in the world. That is the SAME stable point
# `./menu-ctl.sh cave-inject` works at. Override any field via env:
#   SP_READY_ADDR=0x.. SP_READY_DEREF=0|1 SP_READY_DEREF_OFFSET=0x.. SP_READY_MODE=0|1
#   SP_READY_VALUE=.. SP_READY_MASK=0x.. SP_READY_SIZE=8 SP_READY_TIMEOUT=0 ./menu-ctl.sh watch
# VALIDATE FIRST (read-only): tools/read_player_ped_anchor.py should report NOT READY at
# the menus and READY only once you have player control.
WATCH_TIMEOUT="${WATCH_TIMEOUT:-600}"
WATCH_POLL_INTERVAL="${WATCH_POLL_INTERVAL:-3}"

# The runtime pack lane is one flag, CUSTOM_PACKS. It defaults to the
# target manifest's features.customPacks (on for the 01.010.002 executables) and builds the worker's
# pack lane. Custom assets require the console /data to be shared with GTA by ShadowMountPlus
# or the HEN setup. Without that shared path the menu still runs, with custom assets unavailable.
# CUSTOM_PACKS=0 builds the lane-off menu.
resolve_custom_packs() {
  case "${CUSTOM_PACKS:-}" in
    ''|0|1) ;;
    *)
      echo "[menu-ctl] CUSTOM_PACKS must be 0 or 1, not '$CUSTOM_PACKS'" >&2
      exit 2
      ;;
  esac
  CUSTOM_PACKS_ENABLE="${CUSTOM_PACKS:-$TARGET_CUSTOM_PACKS}"
  if [ "$CUSTOM_PACKS_ENABLE" = "1" ] && [ "$TARGET_CUSTOM_PACKS" != "1" ]; then
    echo "[menu-ctl] the custom pack lane is not admitted for $GTAV_TARGET; use CUSTOM_PACKS=0" >&2
    exit 2
  fi
  if [ "$CUSTOM_PACKS_ENABLE" = "1" ] && \
      { [ "$VEHICLE_PREVIEW_ENABLE" != "1" ] || [ "$WORKER_KLOG_ENABLE" != "1" ]; }; then
    echo "[menu-ctl] the custom pack lane needs vehicle preview and klog on; add CUSTOM_PACKS=0 to turn it off" >&2
    exit 2
  fi
  if [ "$CUSTOM_PACKS_ENABLE" = "1" ]; then
    echo "[menu-ctl] custom pack lane ON (requires shared game /data; CUSTOM_PACKS=0 to build without it)"
  fi
}

# --- crash capture and host-driven testing -----------------------------------------------------------------
# watch and cave-inject start one unfiltered, reconnecting kernel-log follower in the background
# (tools/crash_capture.py, record in build/klog/active.json) so a GTA crash keeps its backtrace; the
# follower runs until `klog-stop` (at most 7 days). KLOG_AUTO=0 skips it (session go runs its own).
klog_auto_start() {
  [ "${KLOG_AUTO:-1}" = 0 ] && return 0
  "$PY" tools/crash_capture.py klog-start --host "$PS5_HOST" --port "${PS5_KLOG_PORT:-3232}" \
    --target "$GTAV_TARGET" ||
    echo "[menu-ctl] warning: the kernel-log follower did not start (no crash capture this run)" >&2
}

do_crash_pull() {
  "$PY" tools/crash_capture.py crash-pull --host "$PS5_HOST" --ftp-port "$PS5_FTP_PORT" "$@"
}

# The worker's status events through the resolved status block (menu_client events).
events_client() {
  local addrs block=""
  addrs="$(resolved_block_addrs)"
  [ -n "$addrs" ] && block="--address ${addrs##* }"
  # shellcheck disable=SC2086
  run_client events --target-id "$TARGET_ID" $TARGET_PID_ARGS $block "$@"
}

# menu-ctl nav CMD [N]: send a navigation command N times, then print the row the cursor is on.
do_nav() {
  local usage="usage: $0 nav next|prev|select|back|left|right|home|end|page-next|page-prev|back-root|show|hide [N]"
  local nav="${1:-}" count="${2:-1}" i item
  case "$nav" in
    next|prev|select|back|left|right|home|end|page-next|page-prev|back-root|show|hide) ;;
    *) echo "$usage" >&2; return 2 ;;
  esac
  case "$count" in ''|*[!0-9]*|0) echo "$usage" >&2; return 2 ;; esac
  for ((i = 0; i < count; i++)); do
    menu_command "$nav" > /dev/null || { echo "[menu-ctl] nav $nav failed after $i step(s)" >&2; return 1; }
  done
  item="$(events_client --current-item 2> /dev/null)" || item=""
  echo "[menu-ctl] item: ${item:-(unknown)}"
}

# menu-ctl action NAME [PARAM]: run one native shell action (GTAV_NATIVE_SHELL_ACTION_<NAME>) the way its
# menu row does, then print the worker's events for ACTION_WAIT seconds (default 4). PARAM is a number,
# or a lowercase model/weapon name sent as its joaat hash (as spawn-model does).
do_action() {
  local usage="usage: $0 action NAME [PARAM]   (NAME: a GTAV_NATIVE_SHELL_ACTION_* suffix, e.g. SAVE_MAP)"
  [ "$#" -ge 1 ] && [ "$#" -le 2 ] || { echo "$usage" >&2; return 2; }
  local name param="${2:-}" action value cursor
  name="$(printf '%s' "$1" | tr '[:lower:]-' '[:upper:]_')"
  action="$(native_action_id "$name")" || return 2
  cursor="$(events_client --print-cursor 2> /dev/null)" || cursor=""
  if [ -z "$param" ]; then
    menu_command activate-action --argument "$action" > /dev/null || return 1
  else
    case "$param" in
      0x[0-9a-fA-F]*|[0-9]*) value="$((param))" ;;
      *[!a-z0-9_]*) echo "[menu-ctl] PARAM is a number or a lowercase [a-z0-9_] name" >&2; return 2 ;;
      *)
        value="$(PYTHONPATH="$ROOT/tools${PYTHONPATH:+:$PYTHONPATH}" "$PY" -c \
          'import sys; from gtavmenu_tools.hashes import joaat; print(joaat(sys.argv[1]))' "$param")" || return 1
        ;;
    esac
    menu_command activate-action-param --argument "$(printf '0x%x' "$((action | (value << 32)))")" \
      > /dev/null || return 1
  fi
  echo "[menu-ctl] action $name ($action) sent; events:"
  if [ -n "$cursor" ]; then
    events_client --since "$cursor" --follow --seconds "${ACTION_WAIT:-4}" || true
  else
    events_client --tail 8 || true
  fi
}

# menu-ctl events [--follow] [--all] [...]: the worker's status events, heartbeats hidden unless --all.
do_events() {
  events_client "$@"
}

# menu-ctl census [--json OUT] [--no-config]: read-only pool census (tools/pool_census.py).
do_census() {
  # shellcheck disable=SC2086
  "$PY" tools/pool_census.py --host "$PS5_HOST" --port "$PS5DEBUG_PORT" --target "$GTAV_TARGET" \
    $TARGET_PID_ARGS "$@"
}

do_watch() {
  parse_start_args "$@"
  refuse_retired_custom_mount
  resolve_custom_packs

  if [ "$CAVE_LANE_ENABLE" != "1" ]; then
    echo "[menu-ctl] !! the ptrace-free cave route is mandatory for $GTAV_TARGET; --no-cave is unsupported." >&2
    exit 2
  fi
  klog_auto_start

  # Player-ped readiness anchor (overridable). MODE 1 = ready when the dereferenced
  # value is non-zero (the player ped pointer is non-null => player in control).
  # The readiness anchor is per-build, so read it from the target manifest instead of hardcoding one
  # build's address here. gtavmenu_tools.target honours GTAV_TARGET and falls back to the repo default,
  # so this is the same value the loader and every probe use -- one source, no copy to drift.
  local sp_addr sp_deref sp_deref_off sp_mode
  if [ -z "${SP_READY_ADDR:-}" ] || [ -z "${SP_READY_DEREF_OFFSET:-}" ]; then
    local anchor_pair
    if ! anchor_pair="$(PYTHONPATH="$ROOT/tools${PYTHONPATH:+:$PYTHONPATH}" "$PY" -c 'from gtavmenu_tools.target import PLAYER_PED_ANCHOR as a, PED_OFFSET as o; print(hex(a), hex(o))' 2>&1)"; then
      echo "[menu-ctl] !! cannot read the player-ped anchor from the target manifest:" >&2
      printf '%s\n' "$anchor_pair" | sed 's/^/[menu-ctl]    /' >&2
      echo "[menu-ctl]    A publication checkout needs no Python package install; verify tools/gtavmenu_tools and data/targets are intact." >&2
      exit 1
    fi
    if [ -z "$anchor_pair" ]; then
      echo "[menu-ctl] !! cannot read the player-ped anchor from the target manifest." >&2
      echo "[menu-ctl]    Verify tools/gtavmenu_tools and data/targets are intact, or pass SP_READY_ADDR= and SP_READY_DEREF_OFFSET=." >&2
      exit 1
    fi
    SP_READY_ADDR="${SP_READY_ADDR:-${anchor_pair%% *}}"
    SP_READY_DEREF_OFFSET="${SP_READY_DEREF_OFFSET:-${anchor_pair##* }}"
  fi
  sp_addr="$SP_READY_ADDR"
  sp_deref="${SP_READY_DEREF:-1}"
  sp_deref_off="$SP_READY_DEREF_OFFSET"
  sp_mode="${SP_READY_MODE:-1}"
  echo "[menu-ctl] readiness anchor: [$sp_addr] + $sp_deref_off (from the target manifest)"

  # The watch lane injects before SP finishes loading, so build the worker with the
  # context gate on: its render/getter natives stay dormant until the frame hook reports
  # live gameplay, which keeps the worker from crashing the SP load.
  WORKER_REQUIRE_CONTEXT_ENABLE=1
  # The ptrace-free route needs a worker that starts its own thread, because the loader will not.
  # The bootstrap re-runs per game instance, so this composes with --persist.
  local cave_args=""
  if [ "$CAVE_LANE_ENABLE" = "1" ]; then
    SELF_START_WORKER=1
    cave_args="PAYLOAD_LOADER_NOSTOP_STRICT=1 PAYLOAD_LOADER_VERIFY_WRITES=1 \
      PAYLOAD_LOADER_CAVE_BOOTSTRAP=1 ${CAVE_ADDR:+PAYLOAD_LOADER_CAVE_ADDR=$CAVE_ADDR} \
      PAYLOAD_LOADER_CAVE_ALLOC=$CAVE_ALLOC PAYLOAD_LOADER_CAVE_INJECT=1"
    echo "[menu-ctl] watch: ptrace-free, no-target-elevation lane (cave bootstrap + self-starting worker)"
  fi
  stage_worker_elf
  # Unquoted on purpose: cave_args is a pre-split list of make assignments, or empty.
  # shellcheck disable=SC2086
  build_payload_loader $cave_args ${BOOT_POOLS_ARG:+BOOT_POOLS=$BOOT_POOLS_ARG} \
    PAYLOAD_LOADER_WAIT_FOR_GAME=1 PAYLOAD_LOADER_PERSISTENT="$PERSIST_ENABLE" \
    PAYLOAD_LOADER_SP_READY=1 \
    PAYLOAD_LOADER_SP_READY_ADDR="$sp_addr" \
    PAYLOAD_LOADER_SP_READY_DEREF="$sp_deref" \
    PAYLOAD_LOADER_SP_READY_DEREF_OFFSET="$sp_deref_off" \
    PAYLOAD_LOADER_SP_READY_VALUE="${SP_READY_VALUE:-0}" \
    PAYLOAD_LOADER_SP_READY_MASK="${SP_READY_MASK:-0xFFFFFFFFFFFFFFFF}" \
    PAYLOAD_LOADER_SP_READY_SIZE="${SP_READY_SIZE:-8}" \
    PAYLOAD_LOADER_SP_READY_MODE="$sp_mode" \
    PAYLOAD_LOADER_SP_READY_TIMEOUT_SEC="${SP_READY_TIMEOUT:-0}" \
    PAYLOAD_LOADER_SP_READY_SETTLE_USEC="${SP_READY_SETTLE_USEC:-0}" \
    PAYLOAD_LOADER_SP_READY_CONFIRMATIONS="${SP_READY_CONFIRMATIONS:-3}" \
    PAYLOAD_LOADER_SP_READY_GENTLE="$GENTLE_POLL_ENABLE" \
    PAYLOAD_LOADER_SP_READY_POLL_USEC="${SP_READY_POLL_USEC:-2000000}" \
    PAYLOAD_LOADER_SP_READY_POLL_MAX_USEC="${SP_READY_POLL_MAX_USEC:-5000000}"
  if [ "$sp_deref" = "1" ]; then
    echo "[menu-ctl] SP-ready gate: inject when *([$sp_addr] + $sp_deref_off) $([ "$sp_mode" = "1" ] && echo '!=' || echo '==') ${SP_READY_VALUE:-0} (player ped exists), debounced x${SP_READY_CONFIRMATIONS:-3}"
  else
    echo "[menu-ctl] SP-ready gate: inject when [$sp_addr] $([ "$sp_mode" = "1" ] && echo '!=' || echo '==') ${SP_READY_VALUE:-0}, debounced x${SP_READY_CONFIRMATIONS:-3}"
  fi
  # The anchor + version signature are selected from the target manifest. If the console
  # auto-updated GTA, the pin is stale -- the loader will refuse to inject (version check) or,
  # worse, gate on a wrong address. Validate the anchor read-only (game in control => READY,
  # menus/loading => NOT READY) BEFORE trusting watch after any game update:
  echo "[menu-ctl] pinned to GTA target $GTAV_TARGET; after a game update re-validate first:"
  echo "[menu-ctl]   python3 tools/read_player_ped_anchor.py --host $PS5_HOST"
  if [ "$GENTLE_POLL_ENABLE" = "1" ]; then
    echo "[menu-ctl] gentle poll ENABLED: not-ready reads back off ${SP_READY_POLL_USEC:-2000000}->${SP_READY_POLL_MAX_USEC:-5000000}us (fewer game freezes during load); fast once the ped appears"
  fi

  archive_and_clear_payload_log  # clear it, but keep a copy: the resolver reads the base from it
  echo "[menu-ctl] launching parked payload on $PS5_HOST:$PS5_PORT via prospero-deploy ..."
  if [ "$PERSIST_ENABLE" = "1" ]; then
    # prospero-deploy's socat remains connected until the remote payload process exits. A persistent
    # daemon intentionally does not exit after injection, so a foreground deploy would block here
    # forever and never reach the result poll below. Keep that transport process alongside the
    # daemon; it exits naturally when daemon-stop completes.
    make deploy-built-payload-loader PS5_HOST="$PS5_HOST" PS5_PORT="$PS5_PORT" &
    local deploy_pid=$!
    sleep 2
    if ! kill -0 "$deploy_pid" 2>/dev/null; then
      if ! wait "$deploy_pid"; then
        echo "[menu-ctl] !! persistent payload deploy failed (is the payload server listening on $PS5_HOST:$PS5_PORT?)" >&2
        exit 1
      fi
    fi
    echo "[menu-ctl] persistent deploy transport pid=$deploy_pid (ends with the daemon)"
  elif ! make deploy-built-payload-loader PS5_HOST="$PS5_HOST" PS5_PORT="$PS5_PORT"; then
    echo "[menu-ctl] !! payload deploy failed (is the payload server listening on $PS5_HOST:$PS5_PORT?)" >&2
    exit 1
  fi

  if [ "$PERSIST_ENABLE" = "1" ]; then
    echo "[menu-ctl] loader deployed as a PERSISTENT daemon: it re-injects on every GTA relaunch."
  else
    echo "[menu-ctl] loader deployed and WAITING on the console (one-shot: injects once, then exits)."
  fi
  echo "[menu-ctl] >>> Launch GTA V and explicitly enter Story Mode; injection follows player readiness. <<<"
  echo "[menu-ctl] polling for the inject (up to ${WATCH_TIMEOUT}s; Ctrl-C to stop watching -- the loader keeps waiting) ..."

  local log waited=0
  while :; do
    log="$(ftp_cat "$PAYLOAD_LOG_REMOTE")"
    if printf '%s\n' "$log" | grep -q "inject: overall"; then
      break  # the loader found the game and ran the inject (OK or FAIL)
    fi
    if [ "$waited" -ge "$WATCH_TIMEOUT" ]; then
      echo "[menu-ctl] !! no inject after ${WATCH_TIMEOUT}s. The loader may still be waiting for GTA;" >&2
      echo "[menu-ctl]    re-run 'watch' once GTA is launching, or check the payload log." >&2
      printf '%s\n' "$log" | tail -20 | sed 's/^/  /'
      return 1
    fi
    sleep "$WATCH_POLL_INTERVAL"
    waited=$((waited + WATCH_POLL_INTERVAL))
  done

  echo "[menu-ctl] inject detected after ~${waited}s. payload log ($PAYLOAD_LOG_REMOTE):"
  printf '%s\n' "$log" | tail -20 | sed 's/^/  /'
  report_inject_result "$log"
  if [ "$PERSIST_ENABLE" = "1" ]; then
    echo "[menu-ctl] (persistent) the loader stays resident and will re-inject when GTA is relaunched."
  fi
}

do_spawn() {
  local index="${1:-0}"
  echo "[menu-ctl] sending feature-menu vehicle spawn command (index=$index)..."
  wait_running >/dev/null
  menu_command spawn_vehicle \
    --argument "$index" \
    --output "build/gtav-menu-command-menu-ctl-spawn-${index}.json" >/dev/null
  echo "[menu-ctl] spawn command accepted; the frame hook will drain it on the game thread."
}

# Retrieve logs. Default: the payload loader's on-console file over FTP (the injector's
# lifecycle + inject trace). --worker: the injected worker's in-memory log ring over ps5debug
# (init breadcrumbs by default; verbose once Telemetry is toggled on in the menu). FTP has no
# true follow, so the loader view is a one-shot tail, not -f.
do_logs() {
  if [ "${1:-}" = "--worker" ]; then
    shift
    # As above: hand the client the ring's address rather than letting it scan for the magic, which
    # it only does across small writable anonymous maps. An explicit --address in "$@" wins.
    local ring_arg=""
    if ! printf '%s\n' "$@" | grep -q '^--address$'; then
      ring="$(resolved_symbol_addr gtav_menu_log_ring)"
      [ -n "$ring" ] && ring_arg="--address $ring"
    fi
    run_client worker-log $ring_arg "$@"
    return
  fi
  # --kernel: stream the PS5 kernel log (ps5debug forwarder, port 3232) to a local file,
  # filtered to our worker lines by default. This is the crash-capture lane: the kernel log is
  # kernel-side, so it retains the breadcrumbs after GTA dies (the in-memory ring does not).
  # `--kernel --all` (or KLOG_FILTER= set empty) keeps every line: the kernel's own crash report
  # (signal, backtrace) does not carry the GTAVMenu tag. The stream reconnects across a crash or
  # reboot. Optional first arg = capture seconds (default ~24h = until Ctrl-C). Extra args pass
  # through to the client `klog` command.
  if [ "${1:-}" = "--kernel" ] || [ "${1:-}" = "--klog" ]; then
    shift
    local filter="${KLOG_FILTER-GTAVMenu}"
    if [ "${1:-}" = "--all" ]; then filter=""; shift; fi
    local secs="${KLOG_SECONDS:-86400}"
    if printf '%s' "${1:-}" | grep -qE '^[0-9]+$'; then secs="$1"; shift; fi
    local out="${KLOG_OUTPUT:-build/gtav-menu-klog.log}"
    local -a filter_args=()
    local shown_filter="unfiltered"
    if [ -n "$filter" ]; then
      filter_args=(--filter "$filter")
      shown_filter="filter '$filter'"
    fi
    echo "[menu-ctl] streaming PS5 kernel log ($shown_filter, ${secs}s) -> $out"
    echo "[menu-ctl] crash capture: survives GTA dying and reconnects after a reboot. Ctrl-C to stop."
    run_client klog --klog-port "${PS5_KLOG_PORT:-3232}" "${filter_args[@]}" --reconnect \
      --seconds "$secs" --output "$out" "$@"
    return
  fi
  local n="${1:-40}"
  echo "[menu-ctl] === loader log ($PAYLOAD_LOG_REMOTE, last $n lines) ==="
  ftp_cat "$PAYLOAD_LOG_REMOTE" | tail -n "$n"
}

# daemon-stop: retire a resident `watch --persist` installation as one transaction. This is not an
# OnionHEN plugin stop; disable GTAV00001 in Toolbox so its supervisor does not relaunch the daemon.
# The sentinel
# makes the daemon stop the worker, wait for STOPPED (including phase-slot restoration), exact-
# restore its loader-owned PLAYER_PED_ID prologue through the ptrace-free kernel-copy lane, verify
# the readback, and only then exit/release ownership. If GTA is backgrounded, the daemon stays alive
# until that exact instance is foreground again or demonstrably gone; it never writes through an
# ambiguous/recycled pid.
do_daemon_stop() {
  echo "[menu-ctl] note: OnionHEN users must disable GTAV00001 in Toolbox; daemon-stop controls watch --persist."
  local before log fresh listing waited=0 timeout="${DAEMON_STOP_TIMEOUT:-30}"
  # ftp_cat intentionally masks read errors for display commands. Here a complete baseline is
  # required: old exit records cannot acknowledge this stop request.
  if ! before="$(curl -s --max-time 10 "ftp://$PS5_HOST:$PS5_FTP_PORT$PAYLOAD_LOG_REMOTE" 2>/dev/null)"; then
    echo "[menu-ctl] !! cannot read the loader log baseline; no stop request sent." >&2
    return 1
  fi
  echo "[menu-ctl] asking the resident loader to stop the worker and exact-retire its hooks ..."
  if ! ftp_put /dev/null "$DAEMON_STOP_REMOTE"; then
    echo "[menu-ctl] !! could not write the stop sentinel over FTP (is FTP up on $PS5_HOST:$PS5_FTP_PORT?)" >&2
    exit 1
  fi
  # Require a newly appended terminal record and a successful listing without the lock marker.
  # The loader releases that marker before logging its exit; a replacement daemon may acquire it
  # again. FTP failures and rewritten/truncated logs never establish either condition.
  while :; do
    fresh=""
    if log="$(curl -s --max-time 10 "ftp://$PS5_HOST:$PS5_FTP_PORT$PAYLOAD_LOG_REMOTE" 2>/dev/null)"; then
      case "$log" in
        "$before"*) fresh="${log#"$before"}" ;;
      esac
    fi
    if printf '%s\n' "$fresh" | grep -q "persistent: daemon exited"; then
      if listing="$(curl -s --max-time 10 "ftp://$PS5_HOST:$PS5_FTP_PORT${DAEMON_STOP_REMOTE%/*}/" 2>/dev/null)" &&
          ! printf '%s\n' "$listing" | grep -Eq '(^|[[:space:]])daemon\.lock([[:space:]]|$)'; then
        echo "[menu-ctl] worker stopped, owned hooks retired, and daemon exited (fresh record; daemon.lock absent)."
        return 0
      fi
    fi
    if [ "$waited" -ge "$timeout" ]; then
      echo "[menu-ctl] !! exact retirement did not reach a fresh 'persistent: daemon exited' with daemon.lock absent within ${timeout}s." >&2
      echo "[menu-ctl]    The stop request was sent, but retirement is unconfirmed; inspect the log and daemon ownership." >&2
      return 1
    fi
    sleep 2
    waited=$((waited + 2))
  done
}


# cave-inject uses the validated ptrace-free bootstrap and production render-phase install.
do_cave_inject() {
  parse_start_args "$@"
  refuse_retired_custom_mount
  resolve_custom_packs
  klog_auto_start

  if [ "$PREFLIGHT_ENABLE" = "1" ]; then
    echo "[menu-ctl] pre-flight: confirming player-world readiness (read-only anchor check)..."
    if ! "$PY" tools/read_player_ped_anchor.py --host "$PS5_HOST" --port "$PS5DEBUG_PORT" --require-ready; then
      echo "[menu-ctl] !! pre-flight failed: player world not ready, wrong build, or ps5debug unreachable." >&2
      exit 1
    fi
    echo "[menu-ctl] pre-flight OK: player ped is live on the pinned build."
  fi

  # The worker starts its own thread on this lane; the loader deliberately does not. Keep this
  # local assignment alive for BOTH stage_worker_elf and build_payload_loader. Prefixing only the
  # first function call restores the old value before the loader build and embeds a non-starting
  # worker, which hardware caught as PARTIAL_BROKER_FAILED on PID 283.
  local SELF_START_WORKER=1
  stage_worker_elf
  echo "[menu-ctl] building the cave-inject loader (cave=$CAVE_ADDR alloc=$CAVE_ALLOC) ..."
  build_payload_loader \
    PAYLOAD_LOADER_NOSTOP_STRICT=1 \
    PAYLOAD_LOADER_VERIFY_WRITES=1 \
    PAYLOAD_LOADER_CAVE_BOOTSTRAP=1 \
    ${CAVE_ADDR:+PAYLOAD_LOADER_CAVE_ADDR="$CAVE_ADDR"} \
    PAYLOAD_LOADER_CAVE_ALLOC="$CAVE_ALLOC" \
    PAYLOAD_LOADER_CAVE_INJECT=1

  archive_and_clear_payload_log  # clear it, but keep a copy: the resolver reads the base from it
  echo "[menu-ctl] launching payload on $PS5_HOST:$PS5_PORT via prospero-deploy ..."
  if ! make deploy-built-payload-loader PS5_HOST="$PS5_HOST" PS5_PORT="$PS5_PORT"; then
    echo "[menu-ctl] !! payload deploy failed (is the payload server listening on $PS5_HOST:$PS5_PORT?)" >&2
    exit 1
  fi

  sleep 4
  echo "[menu-ctl] payload log ($PAYLOAD_LOG_REMOTE):"
  local log
  log="$(ftp_cat "$PAYLOAD_LOG_REMOTE")"
  printf '%s\n' "$log" | tail -30 | sed 's/^/  /'

  if printf '%s' "$log" | grep -q "falling back to ptrace"; then
    echo "[menu-ctl] !! the loader FELL BACK TO PTRACE -- the game was stopped; findings are void." >&2
    exit 1
  fi
  report_inject_result "$log"
}

# session: one hardware test session from a plan (plan.json: processes, their packs, steps and expectation files;
# tools/hw_session.py). stage uploads the plan's packs once; next selects a process's packs before GTA restarts;
# go waits for player control in single-player (the cave-inject pre-flight probe), starts the pack-notes follower
# (and the klog collector) in the background, injects with the process's target and prints the Load prompt;
# check stops the followers and checks the latest process's lines; stop stops them. Logs: build/sessions/<plan>/.
do_session() {
  local usage="usage: $0 session stage PLAN [--dry-run] | next PLAN NAME [SELECTION] [--dry-run]
       | go PLAN NAME [--klog] [--timeout S] [--poll S] [--dry-run] | check PLAN NAME [NOTES] [--keep]
       | stop | show PLAN [NAME]"
  case "${1:-}" in
    stage | next | go | check | stop | show) ;;
    *) echo "$usage" >&2; return 2 ;;
  esac
  # Plan and log paths are the caller's; the tool finds the checkout by its own path.
  (cd -- "$CALLER_DIR" &&
    PS5_HOST="$PS5_HOST" PS5_FTP_PORT="$PS5_FTP_PORT" PS5DEBUG_PORT="$PS5DEBUG_PORT" \
      "$PY" "$ROOT/tools/hw_session.py" "$@")
}

cmd="${1:-}"
shift || true
# Refuse before a build, connection or upload when a command always needs the console.
# Mixed host/console commands check at their optional console step instead.
case "$cmd" in
  watch|cave-inject|stop|daemon-stop|status|show|hide|spawn|map-upload|map-load|map-cancel|map-clear|\
  pack-register|pack-up|pack-load-archive|pack-inspect|pack-revert|pack-request|pack-load-data|\
  spawn-model|spawn-object|pack-load-typ|spawn-ped|give-weapon|pack-install|pack-list|pack-notes|\
  pack-upload|pack-uninstall|export-templates|pack-select|pack-autoload|pack-load-map|pack-load-bounds|\
  pack-unhide|pack-labels|pack-finish-map|pack-card-show|pack-card-release|doctor|logs|\
  nav|action|events|census|crash-pull)
    require_console_host || exit 2
    ;;
esac
case "$cmd" in
  watch)
    do_watch "$@"
    ;;
  cave-inject)
    do_cave_inject "$@"
    ;;
  stop)
    echo "[menu-ctl] sending stop command to the menu worker..."
    menu_command stop || {
      echo "[menu-ctl] stop command failed (menu may not be running)."; exit 0; }
    echo "[menu-ctl] stop sent. A persistent loader will now exact-retire its external frame hook."
    ;;
  daemon-stop)
    do_daemon_stop
    ;;
  restart)
    echo "[menu-ctl] same-process restart is unsafe/unsupported (external hook mapping persists)." >&2
    echo "[menu-ctl] Run 'stop', fully exit/relaunch GTA into Story Mode, then run 'cave-inject'." >&2
    exit 2
    ;;
  status)
    status_addrs="$(resolved_block_addrs)"
    status_block_arg=""
    [ -n "$status_addrs" ] && status_block_arg="--address ${status_addrs##* }"
    run_client status \
      --target-id "$TARGET_ID" \
      --hook-status-name "$HOOK_STATUS_NAME" \
      --require-running \
      --require-no-error \
      $status_block_arg \
      "$@"
    ;;
  show|hide)
    menu_command "$cmd"
    ;;
  spawn)
    do_spawn "$@"
    ;;
  map-upload)
    do_map_upload "$@"
    ;;
  map-load)
    [ "$#" -eq 0 ] || { echo "usage: $0 map-load" >&2; exit 2; }
    do_map_action LOAD_MAP
    ;;
  map-cancel)
    [ "$#" -eq 0 ] || { echo "usage: $0 map-cancel" >&2; exit 2; }
    do_map_action CANCEL_MAP_LOAD
    ;;
  map-clear)
    [ "$#" -eq 0 ] || { echo "usage: $0 map-clear" >&2; exit 2; }
    do_map_clear
    ;;
  pack-register)
    do_pack_register "$@"
    ;;
  pack-up)
    do_pack_up "$@"
    ;;
  pack-load-archive)
    do_pack_load_archive "$@"
    ;;
  pack-inspect)
    do_pack_inspect "$@"
    ;;
  pack-revert)
    do_pack_revert "$@"
    ;;
  pack-request)
    do_pack_request "$@"
    ;;
  pack-load-data)
    do_pack_load_data "$@"
    ;;
  spawn-model)
    do_spawn_model "$@"
    ;;
  spawn-object)
    do_spawn_object "$@"
    ;;
  pack-load-typ)
    do_pack_load_typ "$@"
    ;;
  spawn-ped)
    do_spawn_ped "$@"
    ;;
  give-weapon)
    do_give_weapon "$@"
    ;;
  pack-install)
    do_pack_install "$@"
    ;;
  author-labels | author-timecycle | author-ptfx)
    convert_command author-pack "${cmd#author-}" "$@"
    ;;
  convert-map)
    convert_command map "$@"
    ;;
  convert-replace)
    convert_command replace "$@"
    ;;
  convert-override)
    convert_command override "$@"
    ;;
  convert-clothing)
    convert_command clothing "$@"
    ;;
  convert-bounds)
    convert_command bounds "$@"
    ;;
  convert-model)
    convert_command model "$@"
    ;;
  convert-mlo)
    convert_command mlo "$@"
    ;;
  convert-mapmod)
    convert_command mapmod "$@"
    ;;
  convert-ped)
    convert_command ped "$@"
    ;;
  convert-weapon)
    convert_command weapon "$@"
    ;;
  convert-vehicle)
    convert_command vehicle "$@"
    ;;
  convert-wheels)
    convert_command wheels "$@"
    ;;
  pack-list)
    do_pack_list "$@"
    ;;
  pack-notes)
    do_pack_notes "$@"
    ;;
  pack-check)
    do_pack_check "$@"
    ;;
  pack-upload)
    do_pack_upload "$@"
    ;;
  pack-uninstall)
    do_pack_uninstall "$@"
    ;;
  pack-validate)
    do_pack_validate "$@"
    ;;
  fetch-templates)
    do_fetch_templates "$@"
    ;;
  export-templates)
    do_export_templates "$@"
    ;;
  index-archetypes)
    do_index_archetypes "$@"
    ;;
  pack-select)
    do_pack_select "$@"
    ;;
  pack-autoload)
    do_pack_autoload "$@"
    ;;
  pack-load-map)
    do_pack_load_map "$@"
    ;;
  pack-load-bounds)
    do_pack_load_bounds "$@"
    ;;
  pack-unhide)
    do_pack_unhide "$@"
    ;;
  pack-labels)
    do_pack_labels "$@"
    ;;
  pack-finish-map)
    do_pack_finish_map "$@"
    ;;
  pack-card-show)
    do_pack_card_show "$@"
    ;;
  pack-card-release)
    do_pack_card_release "$@"
    ;;
  doctor)
    do_doctor
    ;;
  nav)
    do_nav "$@"
    ;;
  action)
    do_action "$@"
    ;;
  events)
    do_events "$@"
    ;;
  census)
    do_census "$@"
    ;;
  klog-stop)
    "$PY" tools/crash_capture.py klog-stop
    ;;
  klog-status)
    "$PY" tools/crash_capture.py klog-status
    ;;
  crash-pull)
    do_crash_pull "$@"
    ;;
  session)
    do_session "$@"
    ;;
  logs)
    do_logs "$@"
    ;;
  *)
    cat >&2 <<EOF
usage: $0 COMMAND [OPTIONS]

Production commands:
  cave-inject [--show]       inject into a ready single-player session
  watch [--persist] [opts]   wait for readiness, then inject once or per relaunch
                             (--boot-pools / --no-boot-pools override the target's pool growth)
  stop                       stop the menu worker and restore owned hooks
  daemon-stop                retire a menu-ctl watch --persist daemon and worker
  status [--pid N]           read the live status block
  show | hide                change menu visibility
  spawn [index]              queue a vehicle spawn on the game thread
  map-upload [package-dir]   verify and upload a prepared custom-map package
  map-load                   load the uploaded map through the game-thread lane
  map-cancel                 stop an in-progress map load
  map-clear                  cancel loading and delete menu-owned map entities
  pack-register              register the active runtime pack's archive
  pack-up                    register + load archive + parse all data rows + request typ rows
  pack-load-archive          request only the pack archive streamable (TOC re-parse, no member)
  pack-inspect               read the pack archive/member streaming-info words (no request)
  pack-revert                put the loaded packs' stock overrides back (refuses while in use)
  pack-request N             request card N's texture dictionary once
  pack-load-data N           load data row N through its data-file mounter once
  spawn-model NAME           spawn a vehicle by model name (joaat; the game validates it)
  spawn-object NAME          spawn an object by model name (joaat; the game validates it)
  pack-load-typ N            request the pack's archetype definitions row N (.ptyp) once
  pack-load-map N            load and activate the pack's map data row N (.pmap) once
  pack-load-bounds N         load the pack's static collision bounds row N (.pbn) once
  pack-unhide                undo the loaded packs' applied hide rows (host debug)
  pack-labels                add the pack's text labels (vehicle names) to the game's text map
  spawn-ped NAME             spawn a ped by model name (e.g. a pack's add-on ped)
  give-weapon NAME           give the player a weapon by name (e.g. weapon_gmpistol)
  pack-install DIR [--activate|--activate-add] [--capacity-mode MODE]
                             validate and upload a built pack, then print the in-game step
                             (Custom Packs -> Manage Packs -> select it, then Load)
  convert-map MOD --id ID --template T.pmap [--teleport X,Y,Z[,TEXT]] [--archetype-index FILE]
      [--install|--activate]
                             convert a PC map mod that places stock models (dlc.rpf, .ymap,
                             .ymap.xml or folder) into build/custom-assets/ID, validate it and
                             optionally install it; mods with their own models are refused
  convert-replace MOD --id ID [--model NAME] [--repair NAME ...] [--game DIR] [...]
                             convert a PC "replace" vehicle mod (a car shipped under a stock
                             name) into a stock override pack (reviewed stock names)
  convert-override [MOD] --id ID [--only PATTERN ...] [--member STOCK=FILE ...] [--game DIR] [...]
                             convert a PC "replace" mod of a reviewed stock asset (textures, props,
                             weapons, ped clothing, vehicles) or loose files into a stock
                             override pack (reviewed stock names)
  convert-clothing MOD --ped PED --slot SLOT --id ID [--drawable N ...] [--game DIR|--stock-cache DIR] [...]
                             convert a PC clothing mod: a story character's stock drawable N
                             replaced, or new freemode drawables added (reviewed stock names)
  author-labels FILE --id ID [--carrier FILE.ptd] [--install|--activate]
                             build a pack of KEY=TEXT labels
  author-timecycle [FILE.xml] --id ID --like NAME --name NEW [--install|--activate]
                             clone one timecycle modifier from XML or the verified template cache
  author-ptfx [FILE.ppt] --id ID --name NEW --effect NAME [--install|--activate]
                             clone an existing PS5 particle dictionary with a declared effect
  convert-bounds MOD... --id ID [--only NAME ...] [--merge] [--translate DX,DY,DZ] [...]
                             convert a PC mod's static collision (.ybn, dlc.rpf or folder) into
                             bounds rows of a validated pack
  convert-model MOD --id ID [--archetype NAME ...] [--maps] [...]
                             convert a PC mod's own models (props, or a map mod's buildings; with
                             --maps also its placements) into a pack typ + .pdr + .ptd
  convert-mlo MOD --id ID --mlo NAME[=MAP] ... [--models] [--bounds] [...]
                             convert a PC map mod's interior (MLO + placement, optionally its own
                             models and collision) into a pack typ + interior maps
  convert-mapmod MOD --id ID [--dry-run] [--translate DX,DY,DZ] [--drawn-collision embedded|all] [...]
                             convert a whole PC map mod (maps, own models, collision, interiors)
                             into one or more packs within the pack caps; --dry-run prints the split
  convert-ped MOD --id ID --ped NAME --init-data FILE [...]
                             convert a whole PC add-on ped (.ydd/.ytd/.ymt/.yft, every component
                             and texture, props from <stem>_p.ydd) into a new pack ped
  convert-weapon MOD --id ID --weapon WEAPON_NEW --like WEAPON_DONOR [...]
                             convert a PC weapon model (.ydr/.ytd) into a new pack weapon
  convert-vehicle MOD --id ID --model NAME [--name TEXT] [--mod-kit] [--repair NAME ...] [...]
                             convert a PC add-on vehicle (dlc.rpf) into a pack vehicle (model,
                             textures, LSC parts, handling/carcols/layouts/vehicles/variations)
  convert-wheels MOD --id ID [--type TYPE] [--only NAME ...] [--label NAME=TEXT ...] [--list] [...]
                             convert the wheel models a PC car mod ships (its carcols <Wheels>)
                             into a wheel pack: <wheel>.pdr with embedded textures + a carcols row
                             (each convert-* command: --install|--activate; see its usage)
  pack-list                  show the console's installed packs (* = selected in packs/active)
  pack-notes [--follow [--out FILE] [--interval S] [--for S]]
                             print this session's pack lines (worker copy of the pack klog);
                             --follow keeps every line in a local log while a load runs
  pack-check EXPECT [NOTES]  check pack lines (the console's, or a followed log) against an
                             expectation file: PASS / MISSING / FAIL per rule
  pack-upload DIR [--activate|--activate-add]
                             upload a built runtime pack; --activate makes it the only active
                             pack, --activate-add adds it (max 16); otherwise select it in the menu
  pack-uninstall ID [--purge]
                             remove pack ID from packs/active and packs/installed (files stay);
                             --purge also deletes its directory on the console
  pack-validate DIR [--against DIR ...] [--capacity-mode MODE]
                             check a pack directory: files, sizes, hashes, row limits and the
                             merge rules for packs active together (host only)
  fetch-templates [--source URL] [--cache DIR]
                             fetch the PC vehicle converter's retail templates (verified, read-only)
                             from the game image: default the console over FTP while GTA V runs,
                             or --source file:///path/to/app0; cache default build/retail-templates
  export-templates [--cache DIR]
                             the injected menu reads the encrypted templates (vehiclelayouts.meta, audio)
                             through the running game and exports them; pulled into the cache, verified
  index-archetypes [--source URL] [--output FILE]
                             build the archetype index (stock archetypes -> typ, box) that convert-map,
                             convert-mapmod and convert-mlo read, from the game image's typs (read-only)
  pack-select N              toggle installed pack N (Custom Packs page order) in packs/active
  pack-autoload              run the Custom Packs one-press load from the host
  pack-finish-map ROW        retry finishing a pack map's load (bounds, reload, entities) for map ROW
  pack-card-show             draw the last requested pack card centred on screen (host debug)
  pack-card-release          hide the card and release the dict after the draw lists drain
  doctor                     run read-only target and worker checks
  nav CMD [N]                send a menu navigation command N times (next, prev, select, back, left,
                             right, home, end, page-next, page-prev, back-root, show, hide) and print
                             the row the cursor is on
  action NAME [PARAM]        run one menu action by name (GTAV_NATIVE_SHELL_ACTION_<NAME>, e.g. SAVE_MAP),
                             then print the worker's events for ACTION_WAIT seconds (default 4)
  events [--follow] [--all]  the worker's status events (heartbeats hidden unless --all)
  census [--json OUT]        read-only census of the store pools, model-info blocks and gameconfig pool
                             sizes the custom packs depend on
  klog-stop | klog-status    stop / show the background kernel-log follower that watch and cave-inject
                             start (KLOG_AUTO=0 skips it); the log is build/klog/<date>-<target>.log
  crash-pull                 copy new crash dumps from /devlog/system/sce_coredumps.0 to build/crash/
                             (read-only; the console's crash reporter deletes them after reporting)
  session stage|next|go|check|stop PLAN [NAME] [...]
                             a hardware test session from a plan (developer): stage its packs,
                             select a process's packs, wait for single-player and inject with the
                             pack-notes follower (go --klog: also the klog) running, check its lines
  logs [N|--worker|--kernel [--all]]
                             inspect loader or worker diagnostics (--kernel --all: every kernel line)

Set PS5_HOST=<console-ip> for console commands; offline conversion and validation do not need it.
Live-only commands (status, doctor, show/hide, stop, nav, action, events, census, spawn-*, give-weapon,
map-load/-cancel/-clear, pack-autoload, pack-revert) follow the running build when GTAV_TARGET is unset;
builds and injection keep the explicit target (default ppsa04264-01.010.002).
The menu starts hidden and opens with R1 + D-pad Left. Select an admitted target with
GTAV_TARGET; ppsa04264-01.010.002 remains the default. Historical measurement commands
are unavailable in this launcher. Set GTAV_AUTO_TARGET=1 for health/control commands against
an installed universal package; source injection and offline conversion still use GTAV_TARGET.
EOF
    exit 2
    ;;
esac
