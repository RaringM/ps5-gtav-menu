# Contributing

Thanks for helping with GTAV Menu. Bug reports, fixes, translations and converter improvements are
welcome.

## Report a problem

Open an issue and include:

- the console (PS5 or PS4), the game's title ID and version, and how you load the menu (standalone,
  OnionHEN, etaHEN or the PS4 plugin);
- what you did, what you expected, and what happened, with the exact notification text;
- the log: `/data/GTAVMenu/gtav-menu.log` on PS5, `/data/GTAVMenu/ps4-plugin.log` on PS4;
- for a custom pack, the output of `./menu-ctl.sh pack-notes`.

## Build and check a change

[Building from source](docs/building.md) lists the toolchains. Before you send a change:

- build what you touched: `make package-universal` for the PS5 menu, `make ps4-plugin-release` for
  the PS4 plugin (`make help` lists the other targets);
- check the packages: `python3 tools/release.py verify-packages`;
- after changing a target manifest or a table under `data/`, regenerate the headers made from it
  (`make target-headers`; `make target-headers-check` must pass);
- for a tool, run it on a real input and check its `--help`;
- if you can, run it on a console and say which game version and delivery you used.

## Rules for code

- Story Mode only. Nothing that touches online play.
- Game functions (natives) are called only from the hooked game thread, never from the menu's own
  thread.
- Anything that writes to game memory first checks the exact game build and stops if it does not
  match. New, unproven features stay off by default.
- C and C++: two-space indent and fixed-width integer types; functions return `0` on success and
  `-1` on failure. Python: standard library first, formatted with Black.

## Send a change

- Keep a pull request to one topic. Say what it changes and how you checked it.
- Never include game files, decrypted data, keys, or other people's mod assets.
- Write commit messages as one line that says what changed.
- The maintainer applies accepted changes by hand, so the merged commit may look different from
  your pull request.
