# Changelog

What changed for players and pack authors in each release. The release page of each tag has the
downloads and checksums.

## Unreleased

- **PS5 firmware 14.40 and 14.42 (experimental):** not tested on a console with this firmware yet.
  The same route worked on 10.01 in a test build that imitates it. The game or the console may crash
  or switch off, so back up your saves first. The menu now starts there; before, it ended without
  a message on every firmware above 13.60. Official copies have their code locked by the console:
  there the menu needs a running kstuff with its remote system call, hooks the game through one
  pointer in its data, and leaves custom packs and the larger asset pools off. Without kstuff it says
  so and does not touch the game. On 14.00 to 14.23 it says the firmware is not supported.
- **PS4:** the plugin ZIP is now `GTAVMenu-PS4-plugin.zip`, with one folder per supported game
  version. Install the PRX from your game's folder; existing `plugins.ini` lines for CUSA00411 keep
  working.
- 01.005.000 is listed as experimental: it has not been tested on a console with this release's
  packages.
- PPSA04264 01.011.001: the universal packages' automatic selection of this version, with the
  larger asset-pool limits, has now been tested on a console.
- Pack tools: every converter that takes `--target` accepts each game version that has pack
  support; the converters' `--help` works without NumPy; tools that take `--out` also take
  `--output`, except the three where `--output` already meant `--output-root`.
- `requirements.txt` lists the converters' Python packages (NumPy and Pillow).
- `menu-ctl.sh help` gives the right active-pack limit (16) and lists `pack-finish-map`.
- Building from source: `make help` is the default target; `make target-headers` regenerates the
  headers made from the target data; the pinned toolchains install with `tools/ci/install-*.sh`,
  and the container includes the PS4 toolchain.
- Rewritten user guide, pack author guide and pack reference; a contributing guide.
- `menu-ctl.sh` no longer stops silently after a successful injection when ps5debug does not answer
  or the loader log lacks a tick count; it reports the worker state and finishes.
- Pack tools: every tool's `--help` works when run as `python3 -I tools/<tool>.py`;
  `patch_inject_skip_sdk_patch.py --help` and `weapon_tint_drawable.py --help` print their usage;
  `convert_vehicle.py` refuses an unreadable `--source` archive and `convert_pc_map_models.py` an
  unreadable `--report` with a message instead of a Python traceback.
- Pack tools: the `menu-ctl.sh convert-*` and `author-*` commands now run `tools/convert.py`, which
  also works without the shell (`python3 tools/convert.py vehicle …`); options and messages are
  unchanged. A conversion whose log has no summary line no longer stops before building or
  installing the pack.
- **Save Map** refuses a scene whose entities come from more than 8 packs, the most a saved map can
  name, with a message saying how many it uses; before, it failed with "map write failed".
- `menu_client.py` no longer has the `load-module` command, which never loaded anything.
- Building from source: make reads each target's settings from one generated file instead of
  running the target tools on every call, so `make` starts faster.

## v0.3.0 (2026-11-05)

- Support for PPSA04264 01.011.001.
- The experimental PS4 Legacy plugin for CUSA00411 01.57, for GoldHEN 2.3+ and nexHEN PS4 v1.00:
  the menu, profiles and custom packs, including stock car replacements.
- Up to 16 active and 128 installed packs (was 8 and 64).
- Revert on stock replacements unloads replaced models that are no longer used right away, instead
  of after several minutes.
- A menu vehicle that could not be deleted on replace stays on the Clear Vehicles list.
- Rewritten user, pack and build guides.

## v0.2.0 (2026-10-09)

- Universal packages: one package per delivery (standalone, OnionHEN, etaHEN) selects the title and
  game version at runtime.
- Experimental custom packs on both 01.010.002 titles, with shared `/data` support
  (ShadowMountPlus 1.7beta4 or newer).
- Versioned startup notifications and safer startup authorization.

## v0.1.6 (2026-10-04)

- Fixed saving and loading the menu profile.

## v0.1.5 (2026-10-04)

- Support for the EU edition, PPSA04263 01.010.002.

## v0.1.4 (2026-10-01)

- Development support for PPSA04264 01.005.000, next to 01.010.002.

## v0.1.3 (2026-09-27)

- First public release: PPSA04264 01.010.002, as standalone, OnionHEN and etaHEN archives.
