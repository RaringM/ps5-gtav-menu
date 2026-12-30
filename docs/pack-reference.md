# Custom pack reference

The format, command options and host-side messages of custom packs on PPSA04263 / PPSA04264
01.010.002 and PPSA04264 01.011.001. To install and load packs, start with the
[user guide](user-guide.md); it also lists every message the menu shows in game. To convert and
build packs, start with the [pack author guide](pack-author-guide.md). Run the commands from the
repository root.

## Limits

These are the pack format's limits. The game's own tables usually bind first. The user guide's
[Known limits](user-guide.md#10-known-limits) gives how many packs can be active and installed, and
how many add-on vehicles, peds and weapons fit on each game build, with and without boot-time pool
growth (the loader growing the tables when it starts before GTA). [Store slots](#store-slots) says
what a load counts against those tables.

- Together the active packs may hold at most 32 archives (512 MiB), 64 data files (128 MiB),
  16 texture cards, 64 archetype rows, 32 maps, 32 collision files, 32 weapon wheel icons,
  256 labels, 96 spawn rows, 32 teleport rows, 64 hide rows and 64 stock overrides: the bracketed
  numbers in the [row table](#packcfg-rows). `pack-validate --against` checks a set before you
  select it.
- Names (archives, data files, archetype and map files, labels, spawn models) must not repeat
  across active packs, and new models, weapons and screen effects must not reuse a game name.
  Only `override` rows replace existing game content (see below).

## What a pack is

A pack is one `resources/` directory: `pack.cfg`, one to four `.rpf` archives and any `.meta` data
files. `build_runtime_pack.py` writes all of it, including every size and sha256 in `pack.cfg`, so
you normally never edit `pack.cfg` by hand. The content (models, textures, archetypes, maps,
collision) is PS5 RSC7 resources that you convert or take from your own game; the tools below build
new ones from such templates.

## pack.cfg rows

`pack.cfg` is ASCII text with LF line endings and one tab between fields, at most 8192 bytes.

- It starts with `GTAVPACK,1` and `pack <id>`. The id is `[a-z0-9-]`, starts and ends with a letter
  or digit, and has up to 64 characters.
- The rows follow in the order of the table: every row of one kind comes before any row of the
  next. The first three rows are optional and appear at most once; older menu builds refuse a
  `pack.cfg` that has them.
- File and model names are lowercase `[a-z0-9_]` plus the extension, under 64 characters. The stock
  member of an `override` row may also hold `+`, as in `adder+hi.ptd`.
- Coordinates are whole metres, at most 16000 from the origin on each axis.
- Menu texts (map teleports, spawn and place rows) are printable ASCII without `~`, under 40
  characters.

The limit column gives the rows one pack may hold, then, in brackets, all active packs together.

| Row | Fields | Limit per pack [all active] | Builder option |
| --- | --- | --- | --- |
| `description` | what the pack is, printable text without `~`, up to 80 characters (**Manage Packs** shows it) | 0 or 1 | `--description` |
| `author` | who made it, printable text without `~`, up to 32 characters | 0 or 1 | `--author` |
| `version` | `[A-Za-z0-9._+-]`, up to 16 characters | 0 or 1 | `--version` |
| `archive` | size, sha256, `<name>.rpf`, optional `overlay` | 1 to 4 [32]; 64 MiB each, 512 MiB together | `--archive`, `--extra-archive`, `--override-archive` |
| `override` | overlay archive of this pack, stock `<stem>.ptd`, `.pft`, `.pdr` or `.pdd` it replaces (PS4: `.otd`, `.oft`, `.odr` or `.odd`; in its game folder, if any: `player_one/uppr_014_u.pdd`) | 16 [64] | `--override-archive` |
| `card` | texture dictionary, texture (host texture preview) | 8 [16] | `--card` |
| `typ` | `<name>.ptyp`, optional `retail` (a game typ to keep resident, not in the archive) | 16 [64] | `--typ`, `--retail-typ` |
| `typdep` | pack typ (not `retail`), the game typ it depends on (the game streams it with the pack typ) | one per typ row | `--typ-dep` |
| `map` | `<name>.pmap`, optional x, y, z and a menu text (a **Locations** teleport) | 8 [32] | `--map`, `--map-place` |
| `mapdep` | map, the typ it needs, optional `interior` or `retail` (forms below) | one per map row | `--map-dep` |
| `bounds` | `<name>.pbn` static collision (composite of world-space boxes) | 8 [32] | `--bounds` |
| `data` | type (list below), size, sha256, `<file>.meta` (`AUDIO_GAMEDATA`: `<chunk>_game.rel`) | 16 [64]; 4 MiB each, 128 MiB together | `--data TYPE=PATH` |
| `wicon` | pack weapon, game weapon in the same wheel slot whose weapon wheel icon it shows (a weapon without one shows the wheel's last drawn icon) | 8 [32] | `--wheel-icon WEAPON=DONOR`; added by default for every pack weapon without an icon (the wheel slot's default donor; `--no-default-wheel-icons`) |
| `label` | key `[A-Za-z0-9_]`, printable text without `~` under 64 characters | 128 [256] | `--label KEY=TEXT` |
| `spawn` | kind (list below), model, menu text | 24 [96] | `--spawn KIND:MODEL=TEXT` |
| `tints` | a `spawn weapon` row's weapon, `palette` (its model reads a tint palette: **Weapon Tint** recolours it) or `none` (**Weapon Tint** says `no tint palette` and changes nothing) | one per weapon spawn row | `--tints WEAPON=palette` or `WEAPON=none`; added from the `<!-- gtavmenu tints=... -->` line `convert-weapon` writes into the weapons meta |
| `place` | x, y, z, menu text: a **Locations** teleport without a map | 8 [32] | `--place` |
| `hide` | stock model, x, y, z, radius 1 to 200 | 32 [64] | `--hide MODEL=X,Y,Z,RADIUS` |

One example line per row, in the required order (`build_runtime_pack.py` writes the sizes and
hashes; the archive and data sha256 values here are placeholders):

```text
GTAVPACK,1
pack	my-props
description	Benches for the Davis lot
author	Ann
version	1.0
archive	4194304	9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08	myprops.rpf
archive	262144	60303ae22b998861bce3b28f33eec1be758a213c86c93c076dbe9f558c11c752	myovr.rpf	overlay
override	myovr.rpf	prop_bench_01a.pdr
card	myprop	myprop_diffuse
typ	myprop.ptyp
typ	gm_int_22.ptyp
typ	int_retail.ptyp	retail
typdep	gm_int_22.ptyp	v_int_22.ptyp
map	mymap.pmap	-90	-1792	29	My props
map	gmmap_gun2.pmap	-266	-1658	31	My gun shop
map	gmmap_gun2x.pmap
map	mymap_extra.pmap
mapdep	mymap.pmap	myprop.ptyp
mapdep	gmmap_gun2.pmap	gm_int_22.ptyp	interior
mapdep	gmmap_gun2x.pmap	koreatown_metadata_005_strm.ptyp	retail
mapdep	mymap_extra.pmap	otherprops.ptyp
bounds	mycol.pbn
data	HANDLING_FILE	2048	fd61a03af4f77d870fc21e05e7e80678095c92d808cfb3b5c279ee04c74aca13	handling.meta
wicon	weapon_mypistol	weapon_pistol
label	MYCAR	My Car
spawn	vehicle	mycar	My car
spawn	object	myprop	My prop
spawn	ped	myped	My ped
spawn	weapon	weapon_mypistol	My pistol
spawn	timecycle	my_tint	My screen tint
spawn	ptfx	my_fx:scr_my_fountain	Fountain
spawn	component	weapon_mypistol:component_mypistol_supp	My pistol: suppressor
tints	weapon_mypistol	palette
place	-72	-1778	28	Gas station
hide	prop_streetlight_01	-67	-1787	27	3
```

The three `mapdep` forms, tried in this order:

- the typ is a `typ` row of this pack: the map's archetypes come from it; with `interior` the map
  places that typ's MLO (an interior), as `gmmap_gun2.pmap` above;
- with `retail`, a game typ that no row of this pack lists: the game streams it with the map, as
  for a retail map (never an interior), as `gmmap_gun2x.pmap` above;
- otherwise a typ row of another active pack: it binds once both packs are loaded, so keep both
  selected and check them with `pack-validate --against`, as `mymap_extra.pmap` above.

Data types: `HANDLING_FILE`, `CARCOLS_FILE`, `VEHICLE_METADATA_FILE`, `VEHICLE_VARIATION_FILE`,
`VEHICLE_LAYOUTS_FILE`, `PED_METADATA_FILE`, `WEAPON_METADATA_FILE`, `WEAPONINFO_FILE`,
`WEAPONCOMPONENTSINFO_FILE`, `WEAPON_ANIMATIONS_FILE`, `SHOP_PED_APPAREL_META_FILE` (clothing for
an existing ped), `TIMECYCLEMOD_FILE` (screen effects) and `AUDIO_GAMEDATA` (vehicle sound
settings). Data files are XML meta, except `AUDIO_GAMEDATA`: an audio game-data chunk named
`<chunk>_game.rel`, where `<chunk>` (`[a-z0-9]`, up to 31 characters) is a name no game chunk has.
`tools/make_audio_gamedata.py car` writes one from your game's `game.dat151.rel`: a copy of a car's
sound settings under a new name, optionally with another vehicle's engine sound. A pack vehicle
uses it through `<audioNameHash>NEW_NAME</audioNameHash>` in its vehicles meta; list the
`AUDIO_GAMEDATA` row after that file and spawn the vehicle after loading.

Spawn kinds, each a row on the Custom Packs page once the pack is loaded:

- `vehicle`, `object`, `ped`: spawn the model next to you;
- `weapon`: give the pack's weapon (from its weapon data files, optionally with its own model);
- `timecycle`: apply or clear a screen-effect modifier from a `TIMECYCLEMOD_FILE`;
- `ptfx`: play a particle effect once; the model is `<asset>:<effect>`, where `<asset>.ppt` is a
  particle dictionary in the pack;
- `component`: toggle a weapon component on a weapon, giving the weapon first; the model is
  `<weapon>:<component>`.

Labels name things in game: a vehicle's make and model, LS Customs part names. An `overlay`
archive holds only the stock members its `override` rows replace (model, fragment, drawable or
texture dictionary), and every overlay archive needs at least one `override` row; everything else
in a pack is added under new names. A stock member that its game archive files in a folder keeps
that one folder in the row and in the overlay archive: the game names it by that path (character
clothing: `player_one/uppr_014_u.pdd`, `player_one/uppr_diff_014_a_uni.ptd`).

## Building content

Templates and inputs always come from your own game; none ship with these tools. The resource
writers read their output back before writing it and refuse to overwrite an existing file.

- `tools/make_addon_ptyp.py` makes a one-archetype add-on `.ptyp` by renaming a template typ's
  archetype. It refuses a drawable archetype without a physics dictionary (it would have no
  collision) unless you pass `--allow-no-collision`.
- `tools/make_pmap.py` writes map placements from a JSON spec (template: a one-entity `.pmap`).
  Add the map with `--map`, a teleport row with `--map-place`, and its archetypes with `--typ`
  (a stock archetype from a streamed game typ: `--retail-typ`). Each entity draws until the camera
  is its `lod` (lodDist, default 150 m) away; give a tall or far-seen object a large `lod` and its
  archetype's `bbox` so the map's extents cover it.
- `tools/convert_ymap.py` turns a PC map mod that places stock props and buildings (a binary
  `.ymap`, a CodeWalker `.ymap.xml` or the mod's `dlc.rpf`) into pack maps, and with `--pack-id`
  into a whole pack, in one command. It reads the mod as untrusted data. It drops what pack maps
  cannot hold (custom models, LOD and MLO entities, car generators, occluders, LOD lights, grass)
  and lists it in `report.json`. With `--archetype-index` (an index of your game's archetypes,
  which `menu-ctl.sh index-archetypes` builds), it keeps only stock archetypes, sizes the map
  extents from their bounding boxes and adds the `--retail-typ` rows; without an index,
  `--keep-unresolved` keeps every entity. Run it as `python3 -I tools/convert_ymap.py ...`, never
  from inside the mod's folder.
- A map may place archetypes from another pack's typ: every typ row of every active pack is
  requested before any map loads. Keep both packs active and check them together with
  `validate_runtime_pack.py MAP_PACK --against TYP_PACK`, which notes where each map's archetypes
  come from.
- `tools/make_static_pbn.py` writes static collision: axis-aligned boxes from a JSON spec
  (`{"name": ..., "boxes": [{"centre": [x, y, z], "half_extents": [hx, hy, hz]}]}`, heading a
  multiple of 90, optional material). `--template` is required: a composite `.pbn` from your
  game, a drawable that embeds one, or a `.pbn` the tool wrote before. Add the file with
  `--member` and `--bounds`.
- `tools/make_addon_mlo.py` clones an interior `.ptyp` under a new MLO name, and
  `tools/make_addon_mlo_pmap.py` moves its `*_milo_.pmap` placement (optionally with a
  `tools/make_pmap.py` spec for the exterior building). They print the dependency rows the pack
  needs: `--typ-dep NEW.ptyp=SOURCE.ptyp` (the clone uses the source typ's room props, so the game
  streams the source typ with it) and `--map-dep SHELL.pmap=TYP.ptyp:retail` (the exterior's game
  typ), with `--retail-typ` rows as the fallback; bind the interior map with
  `--map-dep MAP.pmap=TYP.ptyp:interior`.
- `tools/prepare_carcols.py` prepares a converted car's carcols:
  - it assigns mod kit, light and siren ids and shop labels (one id per kit and light, numbered up
    from `--kit-id` / `--light-id`);
  - it writes a siren setting from a pattern preset or a JSON spec
    (`--siren-preset classic-wigwag|fast-strobe|rotating-beacon`, `--siren-spec FILE`,
    `--list-siren-presets`): lamp groups with a 32-step rhythm, a colour as RGB, and flash or
    rotate; `--siren-lamps` maps the car's 20 siren lamps to groups;
  - it keeps only the custom wheels whose model the pack ships (`--ship-wheel NAME`, a `NAME.pdr`
    member);
  - it writes livery names from the mod's text table as label rows.
- `tools/make_gxt2.py` writes or checks GXT2 text tables.
- Kit, light and siren ids must lie above the game's own (kits 0-613 and 999, lights 0-211,
  sirens 0-20) and must not repeat across packs loaded together. `validate_runtime_pack.py` and the
  uploader's `--activate-add` check this, and that every car's light and siren setting names an item
  that exists.

`build_runtime_pack.py` writes plain-table archives, which the menu keys on the console.
Override packs require `--plain-toc` with this tool.

## Content tools

Every tool prints its full reference with `--help`. They need only Python's standard library,
except the PC model converters at the end of the table: those need NumPy for their texture
encoders, and Pillow for BC7 textures (`python3 -m pip install -r requirements.txt`).

| Tool | Purpose |
| --- | --- |
| `tools/build_runtime_pack.py` | Build a pack (`resources/`: archives, `pack.cfg`, data files) from loose RSC7 resources and data files; every row has an option. |
| `tools/validate_runtime_pack.py` | Check a pack directory on the host: rows, limits, file sizes and hashes, carcols ids, the game's fixed tables (custom vehicles, peds, weapon models, weapon components and weapon files), PS4 resources (skinned vertex declarations of `.oft` fragments and the GCN Thin1D tiling of `.otd` textures, which a broken PC conversion gets wrong), and with `--against` the merge rules and those tables for packs active together. |
| `tools/upload_runtime_pack.py` | Upload a pack over FTP with readback, select it (`--activate`, `--activate-add`), list (`--list`) or uninstall (`--uninstall ID [--purge]`); `menu-ctl.sh pack-*` wraps it. |
| `tools/make_pmap.py` | Write a map placement `.pmap` of any size from a JSON spec of entities and grids; `--check` reads a `.pmap` back. |
| `tools/make_addon_ptyp.py` | Make a one-archetype add-on `.ptyp` by renaming a template typ's archetype. |
| `tools/make_addon_mlo.py` | Clone an interior `.ptyp` under a new MLO name and print its `--typ-dep` row. |
| `tools/make_addon_mlo_pmap.py` | Move and rename an interior placement (`*_milo_.pmap`), optionally with a spec for its exterior building and the `--map-dep ...:retail` row. |
| `tools/make_mlo_ptyp.py` | Write a whole interior `.ptyp` from a JSON description (`decode`, `import-xml`, `import-pc`, `edit`, `build`, `compare`, `check`). |
| `tools/make_static_pbn.py` | Write static collision (`.pbn`): axis-aligned world-space boxes from a JSON spec. |
| `tools/convert_ymap.py` | Turn a PC map mod that places stock models into pack maps, and with `--pack-id` into a whole pack (`menu-ctl.sh convert-map` runs it). |
| `tools/fetch_retail_templates.py` | Fetch and verify the pinned retail templates of `data/retail_templates/` from your own game image (for the PC converters behind the `menu-ctl.sh convert-*` commands). |
| `tools/index_game_archetypes.py` | Build the archetype index of your own game (stock archetype -> typ, bounding box, lodDist) from its typ files, read at the offsets pinned in `data/archetype_index/` and checked by sha256 (no game keys); `convert_ymap.py`, `convert_pc_mlo.py` and `menu-ctl.sh convert-map/-mapmod/-mlo` read it. |
| `tools/extract_mod_files.py` | Copy files of given types (for example `.ybn` collision) out of a PC mod's `dlc.rpf`, nested archives included, as loose files. |
| `tools/make_ped_initdata.py` | Write a one-ped `peds.meta` for a new pack ped, cloned from a donor ped's InitData under the new model name. |
| `tools/convert_pc_mlo.py` | Turn a PC map mod's own interior (an MLO archetype in its `.ytyp` and the `.ymap` placing it) into an interior typ and map, keeping the stock props an archetype index knows (`menu-ctl.sh convert-mlo` runs it). |
| `tools/make_weapon_model_pack.py` | Clone a weapon model under a new name and a stock weapon onto it (weapon, archetype and animation metas from your game's decrypted files), optionally building the pack (`menu-ctl.sh convert-weapon` runs it). |
| `tools/prepare_carcols.py` | Give a converted car's `carcols.meta` and `carvariations.meta` free mod kit, light and siren ids, new shop labels, a siren setting from a pattern preset or spec, and only the custom wheels the pack ships. |
| `tools/make_gxt2.py` | Write or check a GXT2 text table. |
| `tools/convert_pc_drawable.py` | Convert a PC drawable (`.ydr`) onto a retail PS5 drawable of your game: the weapon route (`menu-ctl.sh convert-weapon` runs it, through `tools/weapon_tint_drawable.py` for the tint shader) and the prop route the other model converters use; `--ytd` converts its textures. Its layouts come from `data/drawable_contracts/`. |
| `tools/convert_pc_map_models.py` | Convert a PC mod's own models (`.ydr`, textures, `.ytyp` definitions) into pack members and one pack typ (`menu-ctl.sh convert-model`, `convert-mlo --models` and `convert-mapmod` run it). |
| `tools/drawable_collision.py` | Static collision from the drawn geometry of placed models without collision, class tags from your game's bounds (`--template`; `convert-mapmod --drawn-collision` runs it). |
| `tools/convert_pc_ped.py` | Convert a PC add-on ped (`.ydd`, textures, `.ymt`, props) onto your game's retail ped dictionaries (`menu-ctl.sh convert-ped` runs it). |
| `tools/convert_pc_wheel.py` | Convert the wheel models a PC car mod ships into a wheel pack (`menu-ctl.sh convert-wheels` runs it). |
| `tools/check_worker_span.py` | Build time: fail the build when the menu worker no longer fits the injected memory region (`make` runs it). |

One example each, in the same order (`work/` holds files taken from your own game):

```sh
python3 tools/build_runtime_pack.py --id my-props --archive myprops.rpf \
  --member myprop.ptyp=work/myprop.ptyp --member myprop.pdr=work/myprop.pdr --typ myprop.ptyp \
  --spawn "object:myprop=My prop"
python3 tools/validate_runtime_pack.py build/custom-assets/my-map --against build/custom-assets/my-props
PS5_HOST=<console-ip> python3 tools/upload_runtime_pack.py build/custom-assets/my-props --activate-add
python3 tools/make_pmap.py work/mymap.json --template work/template.pmap --output work/mymap.pmap
python3 tools/make_addon_ptyp.py --template work/icons13.ptyp --new-name myprop --output work/myprop.ptyp
python3 tools/make_addon_mlo.py work/v_int_22.ptyp --typ-name gm_int_22 --mlo-name gm_gun2 \
  --output work/gm_int_22.ptyp
python3 tools/make_addon_mlo_pmap.py work/kt1_11_interior_v_gun2_milo_.pmap --name gmmap_gun2 \
  --mlo-name gm_gun2 --position -90 -1792 28.0 --output work/gmmap_gun2.pmap
python3 tools/make_mlo_ptyp.py build work/interior.json --template work/v_int_22.ptyp \
  --output work/gm_int_x.ptyp
python3 tools/make_static_pbn.py work/mycol.json --template work/template.pbn --output work/mycol.pbn
python3 -I tools/convert_ymap.py mod/dlc.rpf --keep-unresolved --template work/template.pmap \
  --out build/ymap-garage --prefix gmymap_garage --pack-id ymap-garage
PS5_HOST=<console-ip> ./menu-ctl.sh fetch-templates   # runs tools/fetch_retail_templates.py
PS5_HOST=<console-ip> ./menu-ctl.sh index-archetypes  # runs tools/index_game_archetypes.py
python3 -I tools/extract_mod_files.py mod/dlc.rpf --suffix .ybn --out work/ybn
python3 tools/make_ped_initdata.py work/donor_peds.meta --name gm_hero_01 --like S_M_Y_Cop_01 \
  --output work/peds_hero.meta
python3 -I tools/convert_pc_mlo.py mod/dlc.rpf --archetype-index work/index.json \
  --typ-template work/v_int_22.ptyp --milo-template work/template_milo_.pmap --typ-name gm_villa_int \
  --mlo villa_shell=gmmlo_villa --out work/villa-int
python3 tools/make_weapon_model_pack.py --pdr work/w_pi_pistol.pdr --ptd work/w_pi_pistol.ptd \
  --weapons work/weapons.meta --animations work/weaponanimations.meta \
  --archetypes work/weaponarchetypes.meta --source-model w_pi_pistol --source WEAPON_PISTOL \
  --model w_pi_gmpistol --weapon WEAPON_GMPISTOL2 --tint none --out work/gmpistol
python3 tools/prepare_carcols.py --carcols mod/carcols.meta --variations mod/carvariations.meta \
  --prefix GTAVMENU_ --kit-id 4609 --light-id 251 --siren-preset classic-wigwag --siren-id 242 \
  --out-carcols work/carcols.meta --out-variations work/carvariations.meta
python3 tools/make_gxt2.py --entry MYCAR="My Car" --output work/mycar.gxt2
python3 -I tools/convert_pc_drawable.py --source mod/w_pi_combatpistol.ydr --template work/w_pi_combatpistol.pdr \
  --output work/w_pi_combatpistol.pdr --ytd mod/w_pi_combatpistol.ytd --ptd-output work/w_pi_combatpistol.ptd
python3 -I tools/convert_pc_map_models.py mod/dlc.rpf --report work/classify/report.json \
  --template work/ch3_03_ss_cb.pdr --typ-template work/v_int_22.ptyp --typ-name gm_mymod --out work/models
python3 -I tools/drawable_collision.py work/mymap.ymap --drawables work/ydr --archetype 'mymod_*' \
  --template work/hut05_closed_1.pbn --output work/mymod_drawn.pbn
python3 -I tools/convert_pc_ped.py ped --help   # menu-ctl.sh convert-ped passes every retail template
python3 -I tools/convert_pc_wheel.py pack --source mod/carpack.oiv --work work/wheels --list
python3 tools/check_worker_span.py build/ps5/<target>/<profile>/<delivery>/gtav-menu-feature-menu.elf \
  --limit 0x200000
```

## menu-ctl.sh pack commands

These are the commands you run on the PC. `export PS5_HOST=<console-ip>` selects the console for
the session; console commands refuse when it is unset. Offline conversion and validation do not
need it. Run `./menu-ctl.sh help` for every command.

| Command | What it does |
| --- | --- |
| `pack-validate DIR [--against DIR ...]` | Check a pack directory on the host (files, sizes, hashes, row limits, merge rules, stock vehicle names in spawn rows and `<handlingName>`, and the game tables of `GTAV_TARGET`: without a target each table's strictest known build; for 01.011.001 including boot-time pool growth unless `BOOT_POOLS=0`); nothing is uploaded. |
| `pack-install DIR [--activate\|--activate-add]` | Validate, upload with readback, add the pack to the installed list and print the in-game step; `--activate` makes it the only selected pack, `--activate-add` adds it to the selection, up to the [active-pack limit](user-guide.md#10-known-limits). |
| `pack-upload DIR [--activate\|--activate-add]` | The same validated upload without the summary. |
| `convert-map MOD --id ID --template T.pmap [...]` | Convert a PC map mod that places stock models into a validated pack, optionally installed ([convert-map](#convert-map)). |
| `convert-replace MOD --id ID [--model NAME] [--repair NAME ...] [--game DIR] [...]` | Convert a PC "replace" vehicle mod (a car shipped under a stock name) into a stock override pack (supported stock names only; [convert-replace](#convert-replace)). |
| `convert-override [MOD] --id ID [--only PATTERN ...] [--member STOCK=FILE ...] [--game DIR] [...]` | Convert a supported PC "replace" mod or loose files into a stock override pack (supported stock names only; [convert-override](#convert-override)). |
| `convert-bounds MOD... --id ID [...]` | Convert a PC mod's static collision (`.ybn`) into bounds rows of a validated pack (class tags from the `fetch-templates` cache; [convert-bounds](#convert-bounds)). |
| `convert-model MOD --id ID [...]` | Convert a PC mod's own models (props, or a map mod's buildings with `--maps` placing them) into a pack typ, `.pdr` and `.ptd` members ([convert-model](#convert-model)). |
| `convert-mlo MOD --id ID --mlo NAME[=MAP] [...]` | Convert a PC map mod's interior (MLO archetype and placement) into a pack; `--bounds` adds its collision, `--models` its own models ([convert-mlo](#convert-mlo)). |
| `convert-mapmod MOD --id ID [--dry-run] [...]` | Convert a whole PC map mod as downloaded (stock-model maps, its interiors, collision, its own models and drawn collision) into as many validated packs as the limits need; `--dry-run` prints the split and writes nothing ([convert-mapmod](#convert-mapmod)). |
| `convert-ped MOD --id ID --ped NAME --init-data FILE [...]` | Convert a whole PC add-on ped (every component, its textures and props) into a new pack ped ([convert-ped](#convert-ped)). |
| `convert-weapon MOD --id ID --weapon WEAPON_NEW --like WEAPON_DONOR [...]` | Convert a PC weapon model into a new pack weapon ([convert-weapon](#convert-weapon)). |
| `convert-vehicle MOD --id ID --model NAME [...]` | Convert a PC add-on vehicle (`dlc.rpf`) into a pack vehicle with its textures, LSC parts and data files, using your verified game templates ([convert-vehicle](#convert-vehicle)). |
| `convert-wheels MOD --id ID [--list] [...]` | Convert the custom wheels a PC car mod ships into a wheel pack (one `.pdr` per wheel and a `CARCOLS_FILE` row; `--list` shows the mod's wheels; [convert-wheels](#convert-wheels)). |
| `convert-clothing MOD --id ID --ped PED --slot SLOT [...]` | Convert clothing for the supported story and freemode slots ([convert-clothing](#convert-clothing)). |
| `author-labels FILE --id ID [...]` | Build labels from `KEY=TEXT` lines ([Small packs without a mod](#small-packs-without-a-mod)). |
| `author-timecycle [XML] --like DONOR --name NAME --id ID [...]` | Clone a screen-effect modifier from your game's XML ([Small packs without a mod](#small-packs-without-a-mod)). |
| `author-ptfx [PPT] --name NAME --effect EFFECT --id ID [...]` | Clone an existing PS5 particle dictionary ([Small packs without a mod](#small-packs-without-a-mod)). |
| `pack-list` | Show the console's installed packs; `*` marks the selected ones, the number is the menu row. |
| `pack-select N` | Toggle installed pack N (Custom Packs page order) in the selection. |
| `pack-autoload` | Run the Custom Packs one-press load from the host. |
| `pack-uninstall ID [--purge]` | Remove a pack from the installed list and the selection; `--purge` also deletes its files on the console. |
| `pack-notes` | Print this session's detailed `GTAVMenu pack ...` lines (the reasons behind a refusal). |
| `pack-notes --follow [--out FILE]` | Keep every pack line in a local log while you load (the console keeps only the last 128); run it before pressing Load. |
| `pack-check EXPECT [NOTES]` | Check the pack lines (the console's, or a followed log) against an expectation file of `pass:` / `pass>=N:` / `fail:` regex rules; prints PASS / MISSING / FAIL per rule. |
| `pack-unhide` | Bring back the stock entities the loaded packs' `hide` rows hid. |
| `pack-revert` | Put the loaded packs' stock overrides back (in game: **Manage Packs > Revert overrides**); while an overridden asset is still in use it waits (asks again every 2 s for up to 3 min). |
| `fetch-templates [--source URL] [--cache DIR]` | Fetch the retail templates from the game image (default: the console over FTP while GTA V runs; `--source file:///path/to/app0` reads a local copy) into `build/retail-templates`, verified. EU 01.010.002 sources are checked against the US 01.010.002 resource pins; 01.011.001 has no pins of its own. Existing verified cache entries are reused. The `convert-*` commands read their templates from there. |
| `export-templates [--cache DIR]` | Export the encrypted layout, audio, weapon and timecycle templates through the running game; verify fresh exports from `/data/GTAVMenu/custom/exports`. Requires console `/data` shared with GTA. |

The remaining `pack-*` commands (`pack-register`, `pack-up`, `pack-load-archive`, `pack-inspect`,
`pack-request`, `pack-load-data`, `pack-load-typ`, `pack-load-map`, `pack-finish-map`,
`pack-load-bounds`, `pack-labels`, `pack-card-show`, `pack-card-release`) and `spawn-model`,
`spawn-object`, `spawn-ped` and `give-weapon` run single load steps, for debugging. A session
loaded that way shows **Loaded by host commands** on the Custom Packs page.

## Converting PC mods

The pack author guide's [convert commands](pack-author-guide.md#4-the-convert-commands) say which
command fits a mod and walk through a conversion. This section gives each command's options and
exact behaviour. Run a command without arguments for its full usage.

### What every convert command does

- It reads the mod as untrusted data: it copies the mod into a fresh
  `build/convert-<kind>/<id>/input` (symbolic links are refused) and converts only that copy.
- It builds the pack into `build/custom-assets/<id>`, checks it with `tools/validate_runtime_pack.py`
  and prints a summary of the pack's members, sizes and `pack.cfg` rows.
- Rerunning with the same `--id` rebuilds the pack. A pack directory that another command made is
  left alone.
- The templates it converts onto come from your own game: run `./menu-ctl.sh fetch-templates` once
  (see the [template setup](pack-author-guide.md#3-templates-come-from-your-own-game)).
- `GTAV_HOST_BUILD_DIR` puts the copied inputs, work files, template cache and generated packs
  under a separate host build directory; a relative path is resolved against the checkout.

| Option | Effect |
| --- | --- |
| `--id ID` | The pack id (required). |
| `--install` | Upload the pack like `pack-install`. |
| `--activate` | Upload the pack and make it the only selected pack. Without `--install` or `--activate`, the command prints the `pack-install` line to run. |
| `--templates DIR` | Read the templates from another cache (default `build/retail-templates`). Every command but `convert-map` takes it. |

The model converters need NumPy, and Pillow for BC7 textures: run
`python3 -m pip install -r requirements.txt` for the Python that `menu-ctl.sh` runs. Without
NumPy such a command refuses before it writes anything; `convert-mapmod` instead leaves out the
parts that need it and says so.

| Command | Converter | Needs NumPy |
| --- | --- | --- |
| [`convert-map`](#convert-map) | `tools/convert_ymap.py` | no |
| [`convert-mapmod`](#convert-mapmod) | `tools/convert_map_mod.py`, with the bounds, model and drawn-collision converters | for the mod's own models, a props pack and drawn collision |
| [`convert-model`](#convert-model) | `tools/convert_pc_map_models.py` | yes |
| [`convert-bounds`](#convert-bounds) | `tools/convert_pc_bounds.py` | no |
| [`convert-mlo`](#convert-mlo) | `tools/convert_pc_mlo.py`, with the model and bounds converters | with `--models` |
| [`convert-vehicle`](#convert-vehicle) | `tools/convert_vehicle.py` | yes |
| [`convert-wheels`](#convert-wheels) | `tools/convert_pc_wheel.py` | yes |
| [`convert-ped`](#convert-ped) | `tools/convert_pc_ped.py` | yes |
| [`convert-weapon`](#convert-weapon) | `tools/convert_pc_drawable.py` (through `tools/weapon_tint_drawable.py` for the tint shader) and `tools/make_weapon_model_pack.py` | yes |
| [`convert-clothing`](#convert-clothing) | `tools/convert_pc_clothing.py` | yes |
| [`convert-replace`](#convert-replace) | `tools/convert_vehicle_replace.py` | yes |
| [`convert-override`](#convert-override) | `tools/convert_override.py` | yes |

### convert-map

Converts a PC map mod that places stock objects and buildings. The input is the mod's `dlc.rpf`, a
binary `.ymap`, a CodeWalker `.ymap.xml` or an unpacked mod folder. The command runs
`tools/convert_ymap.py` ([Building content](#building-content)) on the copy with `python3 -I`.

| Option | Effect |
| --- | --- |
| `--template T.pmap` | A one-entity `.pmap` from your own game (required). |
| `--archetype-index FILE` | An index of your game's archetypes (schema `gtavmenu-archetype-index-v1`, which `./menu-ctl.sh index-archetypes` builds; default `build/archetype-index/<target>.json` when present). With it only stock archetypes are kept; without one every entity is kept unchecked. |
| `--teleport X,Y,Z[,TEXT]` | The Custom Packs teleport row (default: next to the converted entities). |

- A mod that places its own models (custom archetypes, from its `.ytyp`, `.ydr`, `.yft` or `.ydd`
  files) is refused before anything is written: use `convert-mapmod` or `convert-model --maps`.
- The summary lists the entities converted and dropped, the custom and unknown archetypes and the
  `typ` rows. The details are in `build/convert-map/<id>/maps/report.json`.

### convert-mapmod

Converts a whole PC map mod as downloaded: its maps of stock objects, its own models, collision and
interiors. The input is the mod's `dlc.rpf`, a folder holding its one `dlc.rpf`, or a folder of
loose `.ymap`/`.ytyp`/`.ydr`/`.ytd`/`.ybn` files. The command splits the mod into as many packs as
the [limits](#limits) need:

| Pack | Id | Holds |
| --- | --- | --- |
| map | `<id>` | The placements (as `convert-map`), the mod's own models they place (as `convert-model --maps`) and its outdoor collision (one `bounds` row per `.ybn`, as `convert-bounds`). |
| interiors | `<id>` with `-int` before the version | The mod's interiors (MLOs) with their own models and room collision (as `convert-mlo --models --bounds`). |
| collision | `<id>` with `-col` before the version | The collision rows past the map pack's 8. |
| props | `--archetypes-id`, default `<id>` with `-props` before the version | With `--archetypes-from MOD`: the models of another mod (a prop pack such as Map Builder) that the maps place. |

| Option | Effect |
| --- | --- |
| `--dry-run` | Print the plan and write nothing: what the mod ships; each pack with its maps, entities per map, models, collision rows and teleports; what is left out and why (other mods' models, occluders, grass, car generators, Map Editor object lists); and the cap use per pack and for the set (maps, typ rows, bounds rows, places, archive size). |
| `--write-plan FILE` | Save the plan as JSON. |
| `--plan FILE` | Convert an edited plan (other names, rows moved between packs or left out). |
| `--name TEXT` | The teleport and description text (default: the mod's name). |
| `--translate DX,DY,DZ` | Move the maps and collision. Interiors do not move: add `--no-interiors`. |
| `--no-interiors` | Leave the interiors out. |
| `--bounds merge` | Put the collision files into merged rows instead of companion packs (the default is `rows`). |
| `--drawn-collision embedded` | Give the mod's own props whose PC collision lives inside the model (benches, gates, railings: the model route drops it) a collision row made from their drawn shape. |
| `--drawn-collision all` | Do the same for every placed own model, for mods that ship no collision for their buildings. |
| `--teleport X,Y,Z[,TEXT]` | Add a teleport row. |
| `--map-teleport NAME=X,Y,Z[,TEXT]` | Set the teleport of a map. NAME is a `.ymap` name without `.ymap`, or an interior map the dry run lists. A Z below the ground lands on the highest surface there. |
| `--archetypes-from MOD` | Convert the props of another mod that the maps place: its `dlc.rpf` or folder (for Map Builder PRO, the `MapBuilder/content/<…>/dlc.rpf` of the unpacked download). Only the placed props are converted, into one more pack with their models, textures and typ and no maps. |
| `--archetypes-from PACK_DIR` | Use a props pack you built before. Nothing is converted, and its props get no collision rows. |
| `--archetypes-id ID` | The props pack's id. |
| `--archetype-index FILE` | As for `convert-map`. Without an index, stock entities are kept unchecked and interiors are left out. |
| `--install`, `--activate` | Install the packs together, after checking them against each other. |

- A map pack's maps hold at most 300 entities each, or 1024 when 300 would need more than 8 maps;
  past that, the mod's `.ymap` files are spread over more map packs.
- Typ rows go to the pack's own models first, then to the stock typs most entities need.
- Members past a 64 MiB archive move to further archives.
- Collision rows use the `convert-bounds` converter.
- Every converted interior gets a **Locations** teleport just inside it, unless `--map-teleport`
  names one.
- The props pack gets an **Objects** spawn row per prop, named after the model (for example
  `Black Tiles`).
- A mod that places only stock objects needs no extra package.

### convert-model

Converts a PC mod's own models (props, or a map mod's buildings) into a pack typ with `.pdr` and
`.ptd` members. The input is the mod's `dlc.rpf` or an unpacked mod folder (its `.ytyp`, `.ydr` and
`.ytd` files).

| Option | Effect |
| --- | --- |
| `--archetype NAME` | Convert this prop (repeatable; default: every `.ydr` of a folder). Props become **Objects** spawn rows on the Custom Packs page. |
| `--maps` | Also convert the mod's placements onto these models (as `convert-map`). |
| `--map-prefix NAME` | With `--maps`, name the maps `NAME_0.pmap`, `NAME_1.pmap`, and so on (default: from the pack id). Use a different prefix for each pack loaded together. |

Converted models get no collision of their own: convert the mod's `.ybn` files with
`convert-bounds`, or use `convert-mapmod --drawn-collision`.

### convert-bounds

Converts a PC mod's static collision into `bounds` rows. The inputs are `.ybn` files, the mod's
`dlc.rpf` or a mod folder; give several if you like.

| Option | Effect |
| --- | --- |
| `--only NAME` | Pick and order the files (repeatable). |
| `--merge` | Make one row of all the files. |
| `--translate DX,DY,DZ` | Move the collision (default: the mod's own coordinates). |
| `--teleport X,Y,Z[,TEXT]` | Add a teleport row. |

- It writes one `bounds` row per `.ybn`, at most 8 per pack. The summary lists each row's box.
- The PS5 class tag of each bound type comes from the bounds templates that `fetch-templates`
  caches (`bounds-templates/`: a small static `.pbn` and a prop drawable).

### convert-mlo

Converts a PC map mod's own interior: the MLO archetype that its `.ytyp` defines and the placement
its `.ymap` gives. The input is the mod's `dlc.rpf`.

| Option | Effect |
| --- | --- |
| `--mlo NAME[=MAP]` | The MLO archetype to convert and the name of its interior map, for example `villa_shell=gmmlo_villa` (repeatable). |
| `--archetype-index FILE` | The index of your game's archetypes, which this command needs (default `build/archetype-index/<target>.json`, which `index-archetypes` writes). The interior keeps the stock props the index knows. |
| `--models` | Add the interior's own models (needs NumPy). |
| `--bounds` | Add its room collision (from the bounds templates of `fetch-templates`). |
| `--rename-txd OLD=NEW` | With `--models`, rename a texture dictionary and the models' archetype references to it, to avoid dictionary-name clashes with other selected packs (repeatable; for example `villa_textures=gm_villa_textures`). |
| `--map-teleport MAP=X,Y,Z[,TEXT]` | Put the Custom Packs teleport inside the interior. |

### convert-vehicle

Converts a PC add-on vehicle into a pack vehicle: its model (`<model>.yft` and `_hi.yft`), textures,
LS Customs parts and its handling, carcols, layouts, vehicles and variations data files. The input
is the add-on's `dlc.rpf`, its `.oiv`/`.zip` package (the command unpacks the `dlc.rpf` inside), or a
folder holding exactly one `dlc.rpf`.

A run takes a few minutes; the converter's work files go to `build/assets/convert-<id>`. It rebuilds
the material, shader and dictionary data from your verified game templates on every run. Retail
inputs come only from your game: `fetch-templates` fills the cache, and for a mod that ships its own
`vehiclelayouts.meta`, `export-templates` (menu injected) adds the game's `update.rpf` copy, together
with the game's base car sounds that `--audio` is checked against.

The direct Python vehicle converter publishes its final pack only after target
validation; the runtime-pack builder also stages complete writes. See the
[publication and retry boundaries](pack-author-guide.md#ps4-packs-gta-v-legacy-cusa00411-0157).
The launcher's same-ID rebuild policy remains as described above.

| Option | Effect |
| --- | --- |
| `--model NAME` | The add-on's model name (its `<model>.yft`). Model files match in any letter case (`Prowler.yft` for `--model prowler`). |
| `--name TEXT` | The spawn row and vehicle name (default: the model name). |
| `--make-label KEY=TEXT` | A new label for the make; a PC mod's make usually has none on the console. The key must start with `GM` and should have at most 11 characters, e.g. `GMA80_MAKE`: the game keeps a vehicle's name and make keys in 11 characters, and a longer make key shows no make in the game's own name popup and shops. |
| `--make NAME` | Use a stock make (`KARIN`). |
| `--mod-kit` | Also convert the LS Customs parts: the mod's `vehiclemods/<model>_*.yft` and every part its kits list, whatever archive holds them. PS5 targets only: the PS4 plugin refuses pack mod kits (it cannot grow the game's full kit table), so a PS4 target refuses `--mod-kit`, and the validator refuses a PS4 pack whose carcols adds kits. |
| `--kit-id N`, `--light-id N`, `--siren-id N` | The first mod kit, light and siren id (default: the lowest that no pack in `build/custom-assets` uses). |
| `--drop-sirens` | Drop the mod's own sirens; stock siren references stay. |
| `--siren-preset NAME` | Replace the mod's sirens with one pattern: `test-white-slow`, `classic-wigwag`, `fast-strobe` or `rotating-beacon` (`tools/prepare_carcols.py --list-siren-presets`). |
| `--siren-spec FILE.json` | Replace them with your own pattern. |
| `--siren-lamps KEYS` | Map the car's 20 siren lamps (siren1..siren20) to the pattern's groups, `-` for unused, e.g. `LLRR------------LRLR`. Without it each lamp is placed on its side of the car from the model's siren bones, and a lamp the model lacks stays off. |
| `--drop-wheels` | Leave out the mod's own wheel models, to convert them with `convert-wheels`. |
| `--max-texture-size N` | Drop texture mips above N (e.g. 1024), for mods with very large textures. |
| `--part-texture-size N` | Limit only the textures LS Customs parts carry themselves (e.g. `512` for a car with 19 livery parts: about 6 MiB instead of 100 MiB). |
| `--lower-lods auto\|copy\|empty` | How a heavy model fills its lower detail levels (below; default `auto`). |
| `--audio NAME` | Pick a stock sound. It is checked against your game's base-game car sounds once `export-templates` has fetched them. |
| `--audio-unchecked` | Skip that check, for a DLC car's sound (it is not in that list). |
| `--audio-engine NAME` | Give the car its own sound: its stock sound with the engine of base-game car `NAME` (e.g. `--audio-engine SANCHEZ`, a dirt-bike engine), loaded as an extra audio data row of the pack. |
| `--driveby NAME` | Put stock first-person drive-by layouts in place of undefined ones. |
| `--repair NAME[=BONE,...]` | Exporter-quirk repairs (default `auto`; `none` converts without repairs). |
| `--parts-repair NAME[=BONE,...]` | The same for the LS Customs parts (default `auto`), e.g. `inverse-precision=BONES`. |
| `--archive NAME.rpf`, `--parts-archive NAME.rpf` | The archive names (default `gmveh_<id>.rpf` and `gmvehp_<id>.rpf`). |
| `--dry-run` | Print the steps without writing. |

**Names.** A pack label never replaces a text the game already has, so the car's name label goes
under its own key. The mod's `gameName` stays only when it is the model name itself (`GTR` for
`gtr`); otherwise it becomes `GM<MODEL>`, and the run prints a `vehicles.meta: gameName ... ->` line.
For example, the LaFerrari mod's `TURISMOR` is the stock Turismo R's key, so its car would otherwise
show "Turismo R". LS Customs part, wheel and livery names get `GM<MODEL>_...` keys too.

**Engine sound.** The mod's `audioNameHash` stays when it names another car's sound. When it names
the car itself, nothing, or a sound the mod ships (its sound banks are not converted), a stock sound
of the vehicle class is used: `BANSHEE` for sports cars, `ADDER` for supercars, `BATI` for
motorbikes, `VOLTIC` for electric cars, and so on. The run prints one `audio:` line with the choice.

**Repairs.** `--repair auto` (and `--parts-repair auto` for the parts) runs unless you name repairs.
It applies each repair that needs no bone list, and only where its check finds the quirk:
`select-model`, `texture-stride`, `texture-names`, `nonfinite-texcoords`, `duplicate-bones`,
`triangle-counts`, `pose-precision`, `fragment-quirks`. A quirk that needs bones ends the run with
one line naming them, for example
`add --repair seat-mirror=seat_dside_f,seat_pside_f --repair auto and rerun` (`--parts-repair` for
the parts); rerun with the same `--id` and those options. Naming a repair replaces the default, so
keep `--repair auto` beside it.

**Ids.** A mod that ships a carcols file gets mod kit ids and light ids, and siren ids when it ships
sirens: one kit id per kit and one light id per light setting of the file. They default to the
lowest ids that no pack in `build/custom-assets` uses, counting kits from 4609 and lights and sirens
from 224 to 254, which the game itself does not use. Packs built on another computer are not seen:
give packs you load together distinct `--kit-id`, `--light-id` and `--siren-id`.

**Sirens.** A preset or spec becomes one siren setting (id `--siren-id`, default the lowest free
one) that every siren of the car uses. Without one, the mod's own siren settings are kept under free
siren ids.

**Wheels.** Carcols wheels whose models the mod does not ship are left out. A mod that ships its own
wheel models is refused: convert the car with `--drop-wheels` and the wheels with `convert-wheels`.

**Liveries.** Texture liveries (`<prefix>_sign_1..N` textures) come with the car's textures, and the
menu lists them under **LS Customs > Plates & Livery > Livery** (`Livery N/M`). The mod kit's livery
parts (`VMT_LIVERY_MOD`) are LS Customs parts like any other (**LS Customs > Part Type: Livery**), and
the same Livery row lists them after the texture liveries, by name. Part and livery names come from
the mod's own English text table when it has one. The run prints `liveries:` lines with how many of
each kind there are and their names. Each kit livery part carries its own livery texture only in
packs converted with v0.2.0 or later tools; convert an older pack again if its kit liveries draw
nothing.

**Embedded textures.** Textures that a model or an LS Customs part embeds (livery parts carry their
livery texture, often 2048x2048 each) are moved into the car's texture dictionary, which the car and
all its parts use. A part texture whose name another texture of the car already has, with other
pixels, is renamed for that part (a `textures:` line). A part whose own dictionary is malformed is
left out (a `parts:` line). So are parts with unskinned (rigid) models, or with a shader type the
converter has no reference for; a `parts:` line names them.

**Heavy cars.** A model above 16 MiB, up to the 64 MiB / 128-page limit of one game resource, is
written in retail-style pages. When copies of the detailed model into the lower detail levels would
pass that limit, those levels stay empty (a log line says so), and a texture set above 16 MiB is
spread over 4 MiB pages. `--lower-lods empty` keeps those levels empty for any car: the detailed
model is drawn at every distance, and the car then needs about a quarter of the memory (the 14 MiB
Prowler bike model instead of 60 MiB). `--lower-lods copy` refuses instead of leaving them empty;
`auto`, the default, copies when it fits. Keep such cars' textures at `--max-texture-size 512`
(retail cars stay under about 24 MiB of textures). A texture set over the converter's budget is
refused with the size to pass.

**Mod shapes handled.** Model files in any letter case. Motorbikes: an undefined first-person
drive-by becomes the drive-by of a stock bike with the same seat layout (e.g. `BIKE_BAGGER_FRONT` for
`LAYOUT_BIKE_FREEWAY`). A car on a stock handling (`handlingId` `POLICE`) keeps the game's handling.
Texture dictionaries the mod ships as parents of the car's (`txdRelationships`, e.g. an interior
dictionary) are converted into the pack too; one named like a game dictionary, such as a copy of
`vehicles_race_generic`, goes in under a pack-owned name `gm<model>_<name>`, so the game's stays
untouched.

**Not handled yet.** New engine sound samples, and a model whose own detailed level passes one game
resource (64 MiB / 128 pages). A 19 MB PC Mercedes-AMG A45 converts (18 MiB, lower levels empty).

### convert-wheels

Converts the wheel models that a PC car mod lists in its carcols `<Wheels>` items into a wheel pack:
one `<wheel name>.pdr` per wheel with its textures inside, and a `CARCOLS_FILE` row with the wheels.
The textures go inside the model because the game gives a wheel model the shared vehicle texture
chain, which a separate `.ptd` would not reach. Each wheel gets a new shop label
(`GM_<id>_WHEEL_<n>`), whose text is the mod's own wheel name when its text table has one. The input
is the mod as downloaded: its `.oiv`/`.zip` package, `dlc.rpf` or folder.

| Option | Effect |
| --- | --- |
| `--list` | Print the mod's wheels with their wheel type and model, and write nothing. |
| `--type TYPE` | Put every wheel in one wheel type: `sport`, `muscle`, `lowrider`, `suv`, `offroad`, `tuner`, `bike`, `highend`, `bennys-original`, `bennys-bespoke`, `open-wheel`, `street` or `track` (default: the type the mod gives it). |
| `--only NAME` | Convert only this wheel (repeatable). |
| `--label NAME=TEXT` | Set one wheel's shop name. |
| `--max-texture-size N` | Drop larger texture mips. |

- Exporter quirks of wheel models are repaired on the way: zero triangle counts, and rims exported
  as one-bone skinned meshes, which are made rigid as the game's own wheels are.
- A wheel shipped only as `.yft` is not converted yet.
- `fetch-templates` must have fetched `wheels/wheel_loride_01.pdr`.
- Packs loaded together must not add wheels of the same name; `pack-validate --against` refuses that.

### convert-ped

Converts a whole PC add-on ped into a new pack ped, on the standard 98-bone ped skeleton: every
component drawable of the `.ydd` (head, uppr, lowr, hair, hand, feet, accs, task, decl, jbib, ...)
with its textures, and the props of `<stem>_p.ydd` / `<stem>_p.ytd` (hats, glasses). The input is the
ped's `.ydd`, with its `.ytd`, `.ymt` and `.yft` next to it, or a folder holding one ped's files.

| Option | Effect |
| --- | --- |
| `--ped NAME` | The new ped's model name, e.g. `gm_hero_01`. Its PropsName becomes `gm_hero_01_p`. |
| `--init-data FILE` | The donor ped's InitData: `CPedModelInfo__InitDataList` XML from your game or your ped mod. The new ped copies the donor's behaviour. |
| `--like NAME` | The donor, when the InitData lists several. |
| `--label TEXT` | The spawn row text (default `<ped> (PC ped)`). |
| `--strict-variations` | Refuse a gap in the variation round trip. |
| `--drawable KEY=FILE[:ENTRY]` | Put another `.ydd`'s entry under KEY, its textures renamed for that slot, to combine parts of several mods in one ped. A map object `.ydr` given as `--drawable p_head_000=FILE.ydr` stands upright on top of the head, with its own texture and the stock props' vertex colours. |
| `--prop-transform KEY=RX,RY,RZ,DX,DY,DZ` | Turn a prop (degrees) and move it (metres: X up the head, Y forward, Z to the ped's left) instead. |
| `--variations retail` | Keep the stock cop's variation layout (3 faces, 2 shirts, 3 accessories, ..., a cap and 4 sunglasses) wherever no PC part replaces a slot. |

- Props are found beside the ped or in its sibling `props/` directory, by the ped's exact stem in
  any letter case. Links, competing copies, and a dictionary/texture pair split between the two
  directories are refused. The command does not search further or use unrelated prop files.
- The summary ends with the variation round trip: every drawable, texture and prop the `.ymt`
  lists, checked against the written members.
- Hair and cut-out shaders (`ped_hair_cutout_alpha`, `ped_hair_spiked`: most hair and some suits)
  convert like the others; their strands are cut out where the texture is transparent. The pack
  then includes `long_hair_noise` from your fetched game templates.
- A female ambient ped (its `.yft` is the 100-bone `a_f_y` rig) is converted on your game's
  `a_f_y_topless_01`, which `fetch-templates` fetches. Give it a female donor, e.g.
  `--like A_F_Y_Topless_01`.
- Textures whose sides are not powers of two (e.g. 1000x1000) are resampled to the nearest power of
  two; a cut-out DXT1 texture keeps its holes as DXT5 alpha.
- Use the mod's PC "Legacy" files (`.ydd` v165); its "Enhanced" (Gen9) copy is not read yet.
- The game's `update:/ps5/data/peds.pmt` is binary PSO, and the tools cannot turn PSO into donor
  XML. An exported PSO file alone is not a usable donor, and per-ped `.pmt`/`.ymt` variation
  resources cannot replace InitData.
- In game, a converted ped is worn from **Self > Appearance > Skin Changer > Custom**, and
  **Self > Appearance > Wardrobe** steps its drawables and textures. **Slot** picks the component
  (Face = head, Mask = berd, Hair = hair, Torso = uppr, Legs = lowr, Hands/Bags = hand,
  Shoes = feet, Neck = teef, Undershirt = accs, Armor = task, Decals = decl, Tops = jbib; Hat =
  p_head and Glasses = p_eyes props), and **Style** and **Texture** step the selected one.

### convert-weapon

Converts a PC weapon model (the `.ydr` and `.ytd` of the weapon it replaces on PC) into a new
weapon cloned from a game weapon. The input is the model's `.ydr`, with its `.ytd` next to it, or a
folder holding them.

| Option | Effect |
| --- | --- |
| `--weapon WEAPON_NEW` | The new weapon's name. |
| `--like WEAPON_DONOR` | The donor weapon. It decides how the new weapon behaves: a pistol, SMG, machine gun, rifle, shotgun, sniper, heavy weapon, melee weapon or throwable, with that weapon's class, stats, ammo, animations, attachment points, wheel icon and slot order. |
| `--weapons-meta F`, `--animations-meta F`, `--archetypes-meta F` | The decrypted `weapons.meta`, `weaponanimations.meta` and `weaponarchetypes.meta` of your game (default: the copies in the cache's `retail-metas/`). |
| `--text TEXT` | The weapon's menu text. |
| `--orders NAV1,NAV2,BEST` | Slot order numbers (default: right after the donor's). Give two weapons of one class distinct `--orders`. |
| `--meta-prefix NAME` | Name the data files `NAME_weapons.meta` and so on (default: the model name, so packs coexist). |
| `--template F.pdr` | The retail drawable to convert onto, for a weapon the fetched templates do not cover. |
| `--attachments` | Also convert the folder's magazine and attachment models as pack components (below). |
| `--components-meta F` | With `--attachments`: your game's decrypted `weaponcomponents.meta` (default: the cache's `retail-metas/weaponcomponents.meta`). |
| `--no-tints` | Keep the mod's own shaders, without a tint palette. |

- `export-templates` fills `retail-metas/{weapons,weaponanimations,weaponarchetypes,weaponcomponents}.meta`
  in the verified cache; the meta options above remain for other donors. These cached metas hold
  the donor files of the base game (`common.rpf`): a DLC weapon whose donor is absent needs explicit
  XML for that donor. The standalone `tools/make_weapon_model_pack.py --templates DIR` also takes
  omitted meta inputs from the verified cache and checks them before using them.
- Donors that cannot work are refused with the reason: unarmed, gadgets, vehicle weapons, the
  petrol can and fire extinguisher, and a donor whose default attachment needs a bone the model
  lacks (a sniper rifle's scope on a pistol model). Attachments on missing bones are left out.
- Thrown and launched weapons keep the donor's projectile model.
- The model is converted onto the retail drawable of its own name. The fetched templates cover the
  pistol, combat pistol, SMG, carbine and assault rifle, pump shotgun, sniper rifle, RPG, minigun,
  knife, bat and grenade (with their `_hi` and magazine models) and the rifle scope, grip and
  suppressor. A mod model with another name converts onto the donor's model, which needs the same
  skeleton (bones); for any other weapon pass its retail drawable with `--template`.
- A mod folder may hold attachment models (`w_at_*`, never taken as the weapon) and, for mods that
  replace only the close-up model, just `<model>_hi.ydr`, which is converted as the weapon's model.
- With `--attachments`, every model in the folder named like a component of the donor (its
  magazine, a scope, grip, suppressor or flashlight) becomes a new component on the weapon. The
  magazine replaces the default magazine; the others get a Custom Packs row each
  (`<text>: scope on/off`), and **Weapons > Attachments > Component** fits them. The game has room
  for only a few more weapon components and weapon files, on every build (boot-time pool growth does
  not raise them; the user guide's [Known limits](user-guide.md#10-known-limits) gives the numbers):
  load at most a few converted weapons with attachments at a time (`Too many weapon components` /
  `Too many weapon files loaded` otherwise).
- A converted weapon gets the weapon wheel icon of its slot's stock weapon (a `wicon` row).
- Tints: the opaque body materials of the model take the game's tint-palette shader, so
  **Weapon Tint** recolours the weapon like a stock one. The pack gets a `tints` row per weapon:
  `palette`, or `none` when no material could take the shader, with `--no-tints`, or for a donor
  family without the shader such as the bat. With `none`, the menu's Weapon Tint shows
  `no tint palette`. A pack with a `tints` row needs the current menu build; an older one refuses
  its `pack.cfg`.
- Mods drawn with shaders no stock weapon uses (`default`, a scope lens exported as vehicle glass)
  take the schema of the first stock weapon model that has it, or a stand-in weapon shader; the
  command says which.
- Several converted weapons can be active together: each gets its own data file names and, unless
  you give `--orders`, slot order numbers right after its donor's.

### convert-clothing

Converts a PC clothing mod for a story character or a freemode ped. The input is a folder,
`dlc.rpf` or `.oiv` with `<comp>_<nnn>_<u|r>.ydd` drawables and their
`<comp>_diff_<nnn>_<x>_<race>.ytd` textures.

| Option | Effect |
| --- | --- |
| `--ped PED` | `player_zero`, `player_one` or `player_two` (Michael, Franklin, Trevor: the mod replaces a stock style), or `mp_m_freemode_01` or `mp_f_freemode_01` (the mod adds new styles). |
| `--slot SLOT` | The Wardrobe slot: face, mask, hair, torso, legs, hands, shoes, neck, undershirt, armor, decals or tops. |
| `--drawable N` | For a story character, the stock style that the mod's drawable replaces. For freemode, the mod's drawables to add (default: every one of the slot). |
| `--texture-letter X=Y,...` | For a story character, map the mod's texture variants onto the stock ones (`c=a,b`). |
| `--game DIR` | Your game copy, read only. |
| `--stock-cache DIR` | A verified cache of stock inputs, in place of `--game`. |
| `--target TARGET`, `--stock-manifest FILE` | As for [`convert-override`](#convert-override). |
| `--dry-run` | Print what would be built without writing a pack. |

- Only the supported Franklin and MP Male slots are enabled
  ([stock inputs](pack-author-guide.md#9-supported-stock-inputs)). Stock clothing, skeletons and
  variation files come from your `--game` copy or verified `--stock-cache`.
- For a story character, the converter picks the stock drawable whose skeleton fits the mod, and
  refuses with one `skeleton mismatch: ...` line when none does.
- For freemode, the mod's own `.ymt` data, props (hats, glasses), alternate open/closed versions and
  cloth physics are not converted, and a pack holds one slot.

### convert-replace

Converts a PC "replace" vehicle mod: a car shipped under a stock name, which on PC is installed over
the game's own `<model>.yft`, `<model>_hi.yft`, `<model>.ytd` and `<model>+hi.ytd`. It writes a pack
whose overlay archive replaces the stock car's members, one `override` row each (`<model>.pft`,
`<model>_hi.pft`, `<model>.ptd`, `<model>+hi.ptd`), plus a `vehicle` spawn row. The input is the
mod's folder, a `dlc.rpf` holding those files, or an `.oiv` package.

| Option | Effect |
| --- | --- |
| `--game DIR` | A local copy of the game files, read only. |
| `--stock-cache DIR` | A verified cache of stock inputs, in place of `--game`. |
| `--model NAME` | The stock model the mod replaces (default: the mod's one `<model>.yft`). |
| `--name TEXT` | The spawn row text (default `<model> (replace pack)`). |
| `--repair NAME` | The exporter-quirk repairs the car needs, in order (as for `convert-vehicle`). |
| `--target TARGET`, `--stock-manifest FILE` | As for [`convert-override`](#convert-override). |

- It checks the override rules first. Each member must be a stock vehicle member of your game. A
  `+hi` texture dictionary is kept only when the stock car has one. Cars that patch updates re-ship
  are reported (the menu handles them), and shared dictionaries (`vehshare`) are refused.
- It prints where the stock car may already be loaded (traffic, police dispatch, a character's own
  car): load the pack before one appears, or the menu refuses with `<member> in use; restart GTA`.
- A `handling.meta` in the mod is reported but not applied, because pack handling files only add
  new names; other metas are ignored. The handling, carcols and sirens stay stock.
- After Load, every stock vehicle of that name has the mod's body: spawn it from the Vehicle
  Browser or the pack's row.
- Only one pack per replaced car can be active (`pack-validate --against` refuses a repeated
  `override`). **Manage Packs > Revert overrides** puts the stock car back once no such car is
  loaded.
- This release covers Police3 ([stock inputs](pack-author-guide.md#9-supported-stock-inputs)). It
  writes PS5 packs; for a PS4 replacement see
  [PS4 packs](pack-author-guide.md#ps4-packs-gta-v-legacy-cusa00411-0157).

### convert-override

Converts any other PC "replace" mod: a stock asset shipped under its own name. That can be texture
dictionaries (`.ytd`), drawables and props (`.ydr`, with their `_hi` models), weapon models
(`w_*.ydr` with `+hi.ytd`), ped clothing (`<comp>_<nnn>_<u|r>.ydd` with its
`<comp>_diff_<nnn>_<x>_<race>.ytd`) or vehicles (`.yft`). The input is the mod's folder, a `dlc.rpf`
holding the files or an `.oiv` package; with `--member` it is optional.

| Option | Effect |
| --- | --- |
| `--game DIR` | A local copy of the game files, read only, in which the command finds each file's stock owner. |
| `--stock-cache DIR` | Verified stock inputs, in place of `--game`. |
| `--only PATTERN` | Keep the stock names matching PATTERN (e.g. `'uppr_*'`), to split a mod of more than 16 rows into packs. |
| `--member STOCK=FILE` | Add a loose file under a stock name: a PC file, or a converted PS5 resource under any name (e.g. `w_pi_stungun.pdr=donor.pdr`). |
| `--folder NAME` | The ped folder, when several peds share the name (`--folder player_one` for Franklin). |
| `--like STOCK.pdd=OTHER.pdd` | Convert onto another stock drawable of the same ped whose skeleton matches the mod's. |
| `--max-texture-size N` | Drop larger texture mips (default 1024; 0 keeps every mip). |
| `--target TARGET` | The stock catalog; `ppsa04264-01.010.002` is the only one. |
| `--stock-manifest FILE` | A relocated copy of that catalog's exact metadata. |

- It writes one `override` row per stock member (models first, at most 16 rows per pack), and a
  spawn row for a weapon, vehicle or prop.
- Names that patch updates re-ship are reported; the menu handles them.
- A stock `_hi` model the mod does not ship is converted from its base model. A `_hi`/`+hi` file
  whose stock asset has none is left out.
- A stock vehicle's `.yft` goes through `convert-replace`'s converter. A PC fragment (`.yft`) of a
  non-vehicle model is refused (there is no converter for it yet).
- It prints where the stock asset may already be loaded (a drawn weapon, worn clothing, nearby map
  objects): load the pack before it is, or the menu refuses with `<member> in use; restart GTA`.
- Only the supported stock names are enabled: Combat Pistol, Police3, Franklin Torso 14 / Legs 6 and
  MP Male Legs apparel ([stock inputs](pack-author-guide.md#9-supported-stock-inputs)). Other names
  refuse.
- Packs that replace the same stock member cannot be active together. **Manage Packs > Revert
  overrides** puts the stock assets back; while one is still in use, the row reads
  `Waiting: <member> in use` and the revert goes through by itself once you have moved away.
- It writes PS5 packs; for a PS4 override pack see
  [PS4 packs](pack-author-guide.md#ps4-packs-gta-v-legacy-cusa00411-0157).

## Small packs without a mod

`author-labels`, `author-timecycle` and `author-ptfx` build small packs from your own inputs with the
normal builder and validator. They run `tools/author_runtime_pack.py labels`, `timecycle` and
`ptfx`. The pack author guide's
[walkthrough](pack-author-guide.md#author-labels-timecycle-modifiers-and-particle-clones) shows them
in use.

- The tool stages the pack and validates it, then creates it under `build/custom-assets/<id>`. It
  refuses an existing output directory and never removes one: choose a new id for a revised pack.
- The `menu-ctl.sh` commands print the pack's install command; `--install` uploads the pack, and
  `--activate` also selects it.

| Option | Commands | Effect |
| --- | --- | --- |
| `--id ID` | all | The pack id. |
| `--templates DIR` | all | The verified template cache. |
| `--archive NAME.rpf` | all | The archive filename (default: from the pack id). |
| `--against PACK` | all | Check that the pack can be active next to this existing pack. |
| `--description`, `--author`, `--version` | all | The pack's **Manage Packs** text. |
| `--output-root DIR` | `tools/author_runtime_pack.py` only | Another destination than `build/custom-assets`. |
| `--carrier FILE.ptd`, `--carrier-name NAME.ptd` | labels, timecycle | Another existing PS5 texture dictionary as the archive filler, and its new member name. |
| `--text TEXT` | timecycle, ptfx | The Custom Packs row text: at most 39 printable ASCII characters, without `~`. |
| `--like NAME`, `--name NAME` | timecycle | The modifier to clone, and its new name. |
| `--meta NAME.meta` | timecycle | The data filename. |
| `--name NAME`, `--effect EFFECT` | ptfx | The new dictionary name, and the existing effect the row plays. |

**Labels.** The input is an ASCII text file with one `KEY=TEXT` per line; blank lines and `#`
comments are ignored. Each key and text is 1–63 characters. Keys use `[A-Za-z0-9_]`, and text cannot
contain tabs or `~`. Up to 128 labels fit a pack. Duplicate name hashes are refused, including
differently spelled keys with the same hash. These labels supply text when another game or pack
feature looks up their keys; they do not create menu rows themselves.

**Timecycle modifiers.** The command clones only the selected modifier and changes its name; its
menu row toggles it on and off. The default input is the verified
`retail-metas/timecycle_mods_4.xml` from `export-templates`. To use another source, pass an XML file
right after `timecycle` (or `author-timecycle`). It must have the retail `timecycle_modifier_data`
root and version, and a nonempty modifier whose `numMods` matches its scalar variable count. DTDs
and entities, duplicate modifier hashes, malformed values and a new name already present in that
source are refused. The menu also checks in game for names already loaded.

**Archive filler.** Labels and timecycle packs need an archive even though their content is in
descriptor and data rows. The default filler is your verified `corpus/tornado6.ptd` template under a
new member name, with no card row or streaming request. No retail or demonstration image is bundled
with the tool.

**Particle clones.** The command copies an existing PS5 `.ppt` dictionary under a new name. The
default source is the verified `ptfx/scr_indep_fireworks.ppt` from `fetch-templates`; to use another
source, pass a `.ppt` file right after `ptfx` (or `author-ptfx`). `--effect` names an existing
effect, and the menu row plays it at the player's feet. The tool only checks that the name is well
formed: it does not check that the dictionary holds that effect or that it renders, so test it in
game. It does not convert PC `.ypt` files. Dictionary and effect names together, including `:`, must
fit 63 characters.

## Troubleshooting

The user guide's [When a load is refused](user-guide.md#8-when-a-load-is-refused) lists every
message the menu shows in game and what to do about it. This section describes the detail behind
those messages.

### pack-notes lines

`./menu-ctl.sh pack-notes` prints the session's `GTAVMenu pack ...` lines, which the menu saves on
the console about once a second. The console keeps only the last 128 lines; `pack-notes --follow`
keeps every line in a local log. These lines explain a refusal:

| Line | What it gives |
| --- | --- |
| `GTAVMenu pack load failed: <step>: <reason>` | The step that refused, with its numbers. |
| `pack census ...` | The game's free slots, as the **Load** row's footer shows them. |
| `pack store free ...` | Every store's `free/size` before the descriptor. |
| `pack store need frag=<need>/<free> ...` | What the selected packs need in each store, against its free slots. |
| `pack <store> store headroom gate refused free=<n> need=<m>` | The store that refused the load at registration. |

### Store slots

Before anything loads, the menu counts what the selected packs add to each of the game's stores.
A store refuses when it has fewer free slots than the packs add plus a margin it keeps for what the
game adds itself. The message names the store:

| Store | What counts | Margin |
| --- | --- | --- |
| `Fragment` | `.pft` members | 16 |
| `Drawable` | `.pdr` members | 16 |
| `Texture` | `.ptd` members | 16 |
| `Archetype` | `.ptyp` members | 8 |
| `Map data` | `.pmap` members | 8 |
| `Collision` | `.pbn` members | 8 |
| `Ped metadata` | `.pmt` members | 1 |
| `Ped drawable` | `.pdd` members | 16 |
| `Particle` | `.ppt` members | 2 |
| `Vehicle`, `Ped model`, `Weapon model`, `Component`, `Weapon file` | The models the packs' data files declare, in the game's model and file tables. | |

- The members of every archive count, overlay archives included: before it loads, the menu cannot
  be sure that each member only replaces a stock file.
- Vehicle and ped rows also add texture, drawable and ped metadata slots by name.
- When it registers the packs, the menu counts again from the staged archives (the bytes it will
  register). The load stops at once, with `Load failed: <Store> slots full`, when a store has fewer
  free slots than they add plus its margin, or when a vehicle or ped row's by-name texture and
  drawable slots, or a ped row's model count in `Ped metadata`, do not fit after earlier rows loaded.

### Host refusals

`pack-validate --against` and `pack-install --activate-add` count the game tables for the
whole set and refuse it before anything is uploaded, for example
`engine table: weapon components: 471 > 470 (465 retail + 6 in these packs: ...)`.

Both commands also accept `--capacity-mode stock|model-only|full|unknown` with an
explicit `GTAV_TARGET`. This chooses a labeled offline assumption, not a measured
boot result: model-only retains stock store budgets, full assumes the reviewed
model/store deltas, and unknown falls back to stock. Defaults are unchanged when
omitted; live runtime checks remain authoritative. See the
[capacity planning examples](pack-author-guide.md#6-validate-and-install).

Licensed under the [MIT License](../LICENSE). GTA V, PlayStation, the PS5 payload SDK, and third-party
catalog inputs are not covered by that license. See `THIRD_PARTY_NOTICES` for catalog attribution.
