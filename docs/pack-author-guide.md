# Pack author guide

This guide is for people who make custom packs: converting PC mods with the `menu-ctl.sh convert-*`
commands, checking the result, and testing it on a console. To install and load packs as a player,
read the [user guide](user-guide.md).

This guide walks you through the process; the [pack reference](pack-reference.md) has the details:
the `pack.cfg` grammar ([pack.cfg rows](pack-reference.md#packcfg-rows)), the content tools
([Content tools](pack-reference.md#content-tools)), every convert option
([Converting PC mods](pack-reference.md#converting-pc-mods)) and the detail behind a refusal
([Troubleshooting](pack-reference.md#troubleshooting)). Every message the menu shows in game is in
the user guide's [When a load is refused](user-guide.md#8-when-a-load-is-refused).

## 1. The route

```text
mod as downloaded --convert-*--> build/custom-assets/<id>/ --pack-validate--> --pack-install--> console
      --Manage Packs: select--> Load --> use it in game --pack-notes / pack-check--> pass or fix
```

1. **Convert** the mod with one `convert-*` command (section 4). The pack is written to
   `build/custom-assets/<id>/` and checked.
2. **Validate** it alone and with the packs it will be loaded with (section 6).
3. **Install** it on the console, optionally selecting it (section 6).
4. **Test** it in a fresh GTA process and check the menu's pack lines (section 7).

## 2. Set up the host

- Linux is the tested host. You need Python 3.11 or newer, `curl`, and this repository.
- Run `export PS5_HOST=<console-ip>` before console commands, and set `PS5_FTP_PORT` if your FTP
  server does not use 2121. Offline conversion and validation work without a console address.
- The model, vehicle, stock replacement and clothing converters need NumPy and Pillow. Install them
  for the Python that `menu-ctl.sh` runs (the checkout's `.venv` if it has one, otherwise
  `python3`): `python3 -m pip install -r requirements.txt`. A command reports missing inputs before
  it converts anything. `convert-map`, `convert-bounds` and `convert-mlo` without `--models` need no
  extra package.
- Stock replacements (`convert-replace`, `convert-override`, `convert-clothing`) read the stock
  files from your own game copy (`--game DIR`, read only), and work only for a fixed catalog for
  PPSA04264 01.010.002: Combat Pistol, Police3, Franklin Torso 14 / Legs 6, and new MP Male Legs
  styles. Other names and slots refuse. 01.011.001 has no catalog.
  [Section 9](#9-supported-stock-inputs) has the details.
- `GTAV_HOST_BUILD_DIR` moves the work files, generated packs and default caches to another
  directory.
- **Mods for GTA V Enhanced (PC).** Every converter reads both texture dictionary builds: the
  "Legacy" PC `.ytd` and the "Enhanced" one. Enhanced models (`.ydr`, `.ydd`, `.yft`) are not read
  yet; most Enhanced mods also ship a Legacy build, so point the command at that one.

## 3. Templates come from your own game

The converters build PS5 resources on top of templates: game files of the same kind, taken from
your own copy of the game. No game file ships with these tools.

```sh
PS5_HOST=<console-ip> ./menu-ctl.sh fetch-templates          # GTA V running: reads the game over FTP
./menu-ctl.sh fetch-templates --source file:///path/to/app0  # or a local copy of the game files
```

`fetch-templates` reads each pinned template from the game image, checks its sha256 and stores it
in `build/retail-templates/`. The game image is mounted only while GTA V runs.

The map commands also use an archetype index of your game, which lists the stock objects with their
typ and size. `./menu-ctl.sh index-archetypes` builds it from the game's typ files in the same way,
with the same `--source` choices, and writes `build/archetype-index/<target>.json`.

**Game builds.** The template and index pins are for PPSA04264 01.010.002, the default
`GTAV_TARGET`.

- With `GTAV_TARGET=ppsa04263-01.010.002`, both commands read the EU game and check it against the
  same pins: archive sizes and every resource hash must match. The index keeps the EU output name
  and records that it was checked against the US pins.
- 01.011.001 has no template or index pins of its own, and other versions have no fallback: with
  `GTAV_TARGET=ppsa04264-01.011.001` both commands refuse. Fetch the templates with a 01.010.002
  target from a 01.010.002 game copy; the converters read that cache whatever the target.
- With the 01.011.001 target, the convert commands find no index by default. `convert-map` and
  `convert-mapmod` then keep stock objects unchecked and add no retail typ rows (`convert-mapmod`
  also leaves interiors out), and `convert-mlo` refuses unless `--archetype-index FILE` names one.
- Validation uses the selected target's game tables (section 6).

**Reuse.** Verified cache entries and a finished index are reused without reading the source again,
so a cached run does not check a different game image. To check another source, use a new empty
`fetch-templates --cache DIR` and run `index-archetypes --force` (or choose a new `--output FILE`).

**Encrypted templates.** Some templates are encrypted game files that the PC cannot read:

- the vehicle layouts (`vehiclelayouts.meta`) of `update.rpf`, which a vehicle mod that ships its
  own layouts needs;
- the game's audio data, against which `convert-vehicle --audio` checks a sound name;
- the four weapon XML metas (weapons, animations, archetypes and components);
- the timecycle XML that `author-timecycle` uses.

With the menu injected, have the game export them:

```sh
PS5_HOST=<console-ip> ./menu-ctl.sh export-templates
```

The menu writes them to `/data/GTAVMenu/custom/exports/`, so GTA must have access to the console's
shared `/data` through ShadowMountPlus or the HEN setup; otherwise the export is refused. The
command checks that the running menu uses that path, waits for each new export to succeed, and
checks the downloaded bytes even when the PC's cache already has them. Every convert command except
`convert-map` takes `--templates DIR` to use another cache.

**Inputs you extract yourself.** Some converters also take files that you extract from your game
yourself: a one-entity `.pmap` (`convert-map --template`) and a donor ped's `InitData`
(`convert-ped --init-data`; `tools/make_ped_initdata.py` writes one). `convert-replace`,
`convert-override` and `convert-clothing` read the stock files they replace or extend from a local
copy of your game (`--game DIR`, read only).

## 4. The convert commands

Pick the command that fits what the mod ships:

| The mod ships | Command |
| --- | --- |
| A map that places only stock objects | [`convert-map`](#convert-map-a-map-that-places-stock-objects) |
| A whole map mod: maps, its own models, collision, interiors | [`convert-mapmod`](#convert-mapmod-a-whole-map-mod) |
| Its own props or buildings | [`convert-model`](#convert-model-a-mods-own-models) |
| Collision files (`.ybn`) | [`convert-bounds`](#convert-bounds-static-collision) |
| An interior (MLO) | [`convert-mlo`](#convert-mlo-an-interior) |
| An add-on car, bike or emergency vehicle | [`convert-vehicle`](#convert-vehicle-an-add-on-car-bike-or-emergency-vehicle) |
| A car under a stock name (a "replace" mod) | [`convert-replace`](#convert-replace-a-car-shipped-under-a-stock-name) |
| Rims that come with a car mod | [`convert-wheels`](#convert-wheels-the-rims-a-car-mod-ships) |
| An add-on ped | [`convert-ped`](#convert-ped-an-add-on-ped) |
| A weapon model | [`convert-weapon`](#convert-weapon-a-weapon-model-as-a-new-weapon) |
| Clothing for a story character or a freemode ped | [`convert-clothing`](#convert-clothing-clothing-for-a-story-character-or-a-freemode-ped) |
| Another stock asset under its own name | [`convert-override`](#stock-replacements-other-than-cars) |
| Nothing: you want labels, a screen effect or a particle effect | [`author-labels`, `author-timecycle`, `author-ptfx`](#author-labels-timecycle-modifiers-and-particle-clones) |

Every command works the same way. It copies the mod and converts only that copy. It writes the
pack to `build/custom-assets/<id>/`, checks it and prints a summary of its members, sizes and
`pack.cfg` rows. Add `--install` to upload the pack, or `--activate` to upload and select it;
without either, the command prints the `pack-install` line to run. To rebuild a pack, run the
command again with the same `--id`.

Run a command without arguments for its usage. The pack reference's
[Converting PC mods](pack-reference.md#converting-pc-mods) gives every option and what it does.

`tools/convert.py` takes the same commands without the shell: `python3 tools/convert.py map MOD ...`
does what `./menu-ctl.sh convert-map MOD ...` does (`author-pack labels` for `author-labels`), and
`--help` after a command prints its usage.

### convert-map: a map that places stock objects

```sh
./menu-ctl.sh convert-map ~/Downloads/garage/dlc.rpf --id garage-v1 \
  --template work/template.pmap --teleport -205,-1310,31,"Garage"
```

Give it the mod as you downloaded it: a `dlc.rpf`, `.ymap`, CodeWalker `.ymap.xml` or mod folder.
`--template` is a one-entity `.pmap` from your game (section 3). Build the archetype index first
(`index-archetypes`, section 3): with it only stock objects are kept, and without it every entity
is kept unchecked. A mod that places its own models is refused; use `convert-mapmod` for it.
[Options](pack-reference.md#convert-map).

### convert-mapmod: a whole map mod

```sh
./menu-ctl.sh convert-mapmod ~/Downloads/villa --id villa-v1 --dry-run   # prints the split, writes nothing
./menu-ctl.sh convert-mapmod ~/Downloads/villa --id villa-v1 --name "Villa" \
  --map-teleport popolo=-2225,-95,1,"Villa: below the house" --drawn-collision embedded --activate
```

`convert-mapmod` looks at everything the mod ships (maps, its own models, collision, interiors) and
splits it into packs that respect the limits: a map pack `<id>`, an interior pack (`-int`), a
collision pack (`-col`) and, with `--archetypes-from MOD`, a props pack (`-props`).

1. Run it with `--dry-run` first. It prints the split, what each pack holds, what is left out and
   why, and the cap use, and writes nothing.
2. Convert. Own models, the props pack and `--drawn-collision` need NumPy; without it the split
   leaves them out and says so.
3. Install the packs and load them together.

Many villas and stunt maps are built from **another mod's props** that the map mod does not ship,
such as Map Builder's floors, walls and tiles. The dry run lists them as "neither stock nor
converted here". Give that mod as well, with `--archetypes-from`, and activate both packs together.
Map Builder ships no collision files: add `--drawn-collision embedded` to make the props' floors,
walls and roads walkable from their drawn shape.

```sh
./menu-ctl.sh convert-mapmod ~/Downloads/VillaJayWay --id villa-v2 --name "Villa" \
  --archetypes-from "$HOME/Downloads/MB PRO (SP) 2.23/MapBuilder/content/d9680616-8d4b-4d88-8d58-de9a7871d4b1/dlc.rpf" \
  --archetypes-id mbprops-v1 --drawn-collision embedded --dry-run
```

The props pack also gets an **Objects** spawn row per prop, so you can place the props by hand and
keep them with **Save Map**, which stores them by name with the pack id.
[Options](pack-reference.md#convert-mapmod).

### convert-model: a mod's own models

```sh
./menu-ctl.sh convert-model ~/Downloads/benches/dlc.rpf --id benches-v1 --archetype my_bench_01
./menu-ctl.sh convert-model ~/Downloads/villa/dlc.rpf --id villa-v1 --maps --activate
```

Props become **Objects** spawn rows. `--maps` also converts the mod's placements onto them; give
each pack you load together its own `--map-prefix`. Converted models get no collision of their
own: add it with `convert-bounds`, or use `convert-mapmod --drawn-collision`. Needs NumPy.
[Options](pack-reference.md#convert-model).

### convert-bounds: static collision

```sh
./menu-ctl.sh convert-bounds ~/Downloads/villa/dlc.rpf --id villa-col-v1 --only villa_col \
  --teleport -1200,500,80,"Villa terrace"
```

Each `.ybn` becomes one `bounds` row, at most 8 per pack, at the mod's own coordinates.
`fetch-templates` must have run first: the collision's class tags come from its bounds templates.
[Options](pack-reference.md#convert-bounds).

### convert-mlo: an interior

```sh
./menu-ctl.sh convert-mlo ~/Downloads/villa/dlc.rpf --id villa-int-v1 --mlo villa_shell=gmmlo_villa \
  --models --bounds --map-teleport gmmlo_villa=-1205,505,81,"Villa hall"
```

This converts the MLO archetype and its placement, with `--models` its own models and with
`--bounds` its room collision. It needs the archetype index of your game (section 3). The interior
and `--bounds` need no extra package; `--models` needs NumPy. With `--models`, give the texture
dictionaries unique names (`--rename-txd villa_textures=gm_villa_textures`), so they cannot clash
with other selected packs. [Options](pack-reference.md#convert-mlo).

### convert-vehicle: an add-on car, bike or emergency vehicle

```sh
./menu-ctl.sh convert-vehicle ~/Downloads/protopolice/dlc.rpf --id proto-v1 --model protopolice \
  --name "Prototipo Police" --make-label GMPROTO_MAKE=Grotti --mod-kit --siren-preset classic-wigwag
```

The command converts the model, its textures, its LS Customs parts (`--mod-kit`), and its handling,
carcols, layouts, vehicles and variations data files. A run takes a few minutes and needs NumPy.

1. If the mod ships its own `vehiclelayouts.meta`, run `export-templates` first (section 3).
2. Run the command. Exporter quirks are repaired by `--repair auto`, the default.
3. If a repair needs bone names, the run stops with one line naming the options to add. Rerun with
   the same `--id` and those options.
4. If the mod ships its own wheel models, the run is refused: add `--drop-wheels`, and convert the
   wheels with `convert-wheels`.
5. Read the `audio:` line. The car gets a stock engine sound; `--audio NAME` picks another, and
   `--audio-engine NAME` gives the car its own sound with the engine of base-game car `NAME`. The
   mod's own sound recordings are not converted.
6. In game, check the liveries under **LS Customs > Plates & Livery > Livery**: texture liveries
   first, then the kit liveries by name.

[Options and exact behaviour](pack-reference.md#convert-vehicle).

### PS4 packs (GTA V Legacy CUSA00411 01.57)

The PS4 plugin loads vehicle packs (models, textures and the five vehicle data files) and stock
replacements. It refuses maps, typs, collision, ped and clothing data, weapon components, custom
wheels and mod kits. Convert a car for the PS4 with
`tools/convert_vehicle.py ... --target cusa00411-01.57 --drop-wheels`. This needs:

- PowerShell 7 (`pwsh`) and CodeWalker's `CodeWalker.Core.dll` (`--codewalker`, or
  `$CODEWALKER_DLL`), which re-saves the models in the PS4 form (`tools/ps4_fragment_convert.ps1`);
- the stock 1.57 `vehicles.rpf` members `adder.otd`, `asea.otd` and `vehshare.otd` from your own
  game, in one folder (`--ps4-templates`, or `$GTAV_PS4_TEMPLATES`). This repository has no tool
  that reads the PS4 game's archives; extract them with your own.

Before creating a job directory, vehicle conversion checks for `pwsh`, the DLL file,
and readable PS4 texture donors. The texture writer and preflight share checks for
the required BC1/BC3/BC5 donor names, formats, tiling and mip layouts; symlink and
special-file donors are refused. `vehshare.otd` must parse as a nonempty PS4 dictionary.
A dry run reports these problems but still prints the plan without writing files.
These checks do not verify DLL compatibility or exact retail donor hashes.

The direct `tools/convert_vehicle.py` workflow builds its pack in a private
temporary directory beside the requested output and publishes the final directory
only after target validation succeeds. Existing destinations, including empty
directories and symlinks, are never replaced. Failed writes or validation remove
only that job's temporary pack; intermediate conversion files remain under
`build/assets/convert-<id>` for diagnosis. Use a new ID for a retry, or inspect and
remove your failed job's work directory yourself. Same-ID jobs cannot share that
work directory. Dry runs create neither directory.

`build_runtime_pack.py` also stages complete pack writes before publication, but
its standalone output still needs `validate_runtime_pack.py --target ...`.
Publication requires native atomic no-replace rename support and refuses if it is
unavailable. This is not power-loss durability or automatic resume: a killed
process can leave hidden staging directories. After confirming the job has stopped,
inspect its log before removing its exact `.gtavmenu-pack-*.tmp` directory.
The shell launcher's existing rebuild policy is unchanged; these protections do
not add rollback of a pack that the launcher already removed for a rebuild.

Additional PS4 targets in development checkouts still use this donor path. The
converter warns when the selected target differs from CUSA00411 01.57: target
selection and a successful structural pack check do not qualify those templates
or the converted vehicle on another build. Preserve the exact donor/input files
and qualify the output on that target before treating the workflow as supported.

The pack checks (`pack-validate`) also check PS4 resources: the skinned vertex layout of `.oft`
models and the tiling of `.otd` textures, which a broken conversion gets wrong. `convert-replace`
and `convert-override` write PS5 packs. A stock replacement for the PS4 names the `.o*` members
(`adder.oft`, `adder_hi.oft`, `adder.otd`) and is built with
`tools/build_runtime_pack.py --override-archive ... --plain-toc`. Install PS4 packs as the
[PS4 plugin guide](ps4-plugin.md#custom-packs) describes.

### convert-replace: a car shipped under a stock name

```sh
./menu-ctl.sh convert-replace ~/Downloads/PoliceReplace --id replace-police3-v1 \
  --name "Police3 (replace)" --game /path/to/app0 --repair texture-stride --repair fragment-quirks
```

This makes an override pack: after Load, every car of that name has the mod's body and textures.
The handling, carcols and sirens stay stock. Give it your game copy with `--game` (read only).
Only one pack per replaced car can be active, and only the
[supported stock names](#9-supported-stock-inputs) convert. The command prints where the stock car
may already be loaded (traffic, police dispatch, a character's own car): load the pack before one
appears. [Options](pack-reference.md#convert-replace).

### convert-wheels: the rims a car mod ships

```sh
./menu-ctl.sh convert-wheels ~/Downloads/carpack.oiv --list
./menu-ctl.sh convert-wheels ~/Downloads/carpack.oiv --id carpack-wheels-v1 \
  --only wheel_spt_forgelineGA1R --label wheel_spt_forgelineGA1R="Forgeline GA1R"
```

Start with `--list`: it prints the mod's wheels and writes nothing. Then convert the ones you want.
Each wheel becomes one `<wheel name>.pdr` with its textures inside, and a carcols row gives each
wheel a shop label. `fetch-templates` must have fetched `wheels/wheel_loride_01.pdr`. Needs NumPy.
The wheels appear only in the menu's **Vehicles > LS Customs > Cosmetics**; the user guide's
[What works](user-guide.md#9-what-works) says how to pick them.
[Options](pack-reference.md#convert-wheels).

### convert-ped: an add-on ped

```sh
./menu-ctl.sh convert-ped ~/Downloads/hero/hero.ydd --id hero-v1 --ped gm_hero_01 \
  --init-data work/donor_peds.meta --label "Hero (PC ped)"
# parts of several mods in one ped, on the stock cop's variation layout
./menu-ctl.sh convert-ped ~/Downloads/suit/suit.ydd --id kit-v1 --ped gm_kit_01 \
  --init-data work/donor_peds.meta --variations retail \
  --drawable head_001_r="$HOME/Downloads/goose/BigGoose.ydd:head_000_r" --strict-variations
```

1. Get a donor ped's InitData XML for `--init-data`, from your game or your ped mod;
   `tools/make_ped_initdata.py` writes one. The new ped copies the donor's behaviour. For a female
   ambient ped, choose a female donor, such as `--like A_F_Y_Topless_01`.
2. Convert the mod's PC Legacy model files; Enhanced model conversion is not supported. The
   command converts every component drawable of the `.ydd` with its textures, and the props of
   `<stem>_p.ydd` (hats, glasses) beside the ped or in its sibling `props/` folder. Needs NumPy.
3. Read the variation round trip at the end of the summary; `--strict-variations` refuses a gap.
4. In game, wear the ped from **Self > Appearance > Skin Changer > Custom**.

[Options and exact behaviour](pack-reference.md#convert-ped).

### convert-weapon: a weapon model as a new weapon

```sh
./menu-ctl.sh convert-weapon ~/Downloads/glock/w_pi_combatpistol.ydr --id glock-v1 \
  --weapon WEAPON_GMGLOCK --like WEAPON_COMBATPISTOL --weapons-meta work/weapons.meta \
  --animations-meta work/weaponanimations.meta --archetypes-meta work/weaponarchetypes.meta \
  --text "Glock 17"
# a rifle mod folder with its magazine and attachments (w_ar_carbinerifle_mag1, w_at_scope_medium,
# w_at_ar_afgrip, w_at_ar_supp), each converted as a pack component of the new weapon
./menu-ctl.sh convert-weapon ~/Downloads/m4a1/ --id m4a1-v1 --weapon WEAPON_GMM4A1 \
  --like WEAPON_CARBINERIFLE --text "Colt M4A1" --attachments \
  --components-meta work/weaponcomponents.meta ...   # same metas
```

1. Run `export-templates` (section 3). It fills the cache with your game's decrypted weapon metas,
   so you can leave out the meta options for base-game donors.
2. Choose the donor with `--like`: it decides how the new weapon behaves. Donors that cannot work
   (unarmed, gadgets, vehicle weapons) are refused with the reason.
3. Convert. Add `--attachments` to convert the mod's magazine and attachment models too. Needs
   NumPy.
4. In game, the weapon is in the **Weapon Browser** (Custom). **Weapons > Attachments > Component**
   fits its parts, and **Weapon Tint** recolours it unless the pack's `tints` row says `none`.

[Options and exact behaviour](pack-reference.md#convert-weapon).

### convert-clothing: clothing for a story character or a freemode ped

```sh
./menu-ctl.sh convert-clothing ~/Downloads/joggers --ped player_one --slot legs --drawable 6 \
  --id franklin-joggers-v1 --game /path/to/game
./menu-ctl.sh convert-clothing ~/Downloads/suits --ped mp_m_freemode_01 --slot legs \
  --id fm-suits-v1 --game /path/to/game
```

`--slot` takes the Wardrobe names (legs, torso, and so on). Only the Franklin and MP Male slots
[listed below](#9-supported-stock-inputs) convert. Give your game copy with `--game`, or a verified
`--stock-cache`. `--dry-run` prints what would be built without writing a pack.

- **Story characters** (`player_zero`, `player_one`, `player_two`: Michael, Franklin, Trevor): the
  mod's drawable **replaces** the character's stock style `--drawable N`. The pack is an override
  pack, so it must load before the character wears it.
- **Freemode** (`mp_m_freemode_01`, `mp_f_freemode_01`): the mod's drawables are **added** as new
  styles after the game's own, which Wardrobe lists.

Freemode clothing mods may use slots that are not covered yet: check the mod's rig and the
[supported slots](#9-supported-stock-inputs) before converting.
[Options](pack-reference.md#convert-clothing).

### Stock replacements other than cars

`convert-override` turns a supported PC "replace" mod into an override pack. It looks up each file
in the [stock catalog](#9-supported-stock-inputs), refuses names outside it, converts each file and
writes one `override` row per member:

```sh
./menu-ctl.sh convert-override "$HOME/Downloads/Glock17Gen5/Combat Pistol replace" --id ovr-glock-v1 --game /path/to/game
./menu-ctl.sh convert-override ~/Downloads/franklin-hoodie --id ovr-hoodie-v1 --only 'uppr_*' --folder player_one --game /path/to/game
```

Load the pack before the game uses the stock asset: before you draw the weapon, wear the clothing
or go near the replaced object. `--member STOCK=FILE` adds a loose file under a stock name. A model
still in use cannot be reverted at once: **Manage Packs > Revert overrides** waits until it is
unloaded (up to 3 minutes; move away). The rows themselves are described in the
[pack.cfg rows](pack-reference.md#packcfg-rows); [options](pack-reference.md#convert-override).

### Author labels, timecycle modifiers and particle clones

Three commands make small packs without a PC mod:

```sh
./menu-ctl.sh author-labels work/labels.txt --id my-labels-v1
./menu-ctl.sh author-timecycle --like BlackOut --name gm_my_dark --id my-dark-v1 --text "My dark screen effect"
./menu-ctl.sh author-ptfx --name gm_my_sparks --effect scr_indep_firework_fountain \
  --id my-sparks-v1 --text "My spark fountain"
```

They run `tools/author_runtime_pack.py` (`labels`, `timecycle`, `ptfx`), which you can also call
directly with the same options.

- **Labels** come from a text file with one `KEY=TEXT` per line. They supply text when another
  game or pack feature looks up their keys; they do not make menu rows of their own.
- **Timecycle modifiers** (screen effects) are clones of one of your game's modifiers under a new
  name. The menu row toggles the effect on and off. The default source is the timecycle XML that
  `export-templates` fetches; pass an XML file right after the command for another one.
- **Particle clones** copy an existing PS5 particle dictionary under a new name, and the menu row
  plays the effect you name at the player's feet. The tool only checks that the name is well
  formed; test the effect in game. It does not convert PC `.ypt` files.

Each command builds the pack, validates it and prints its install command; `--install` uploads it,
and `--activate` also selects it. Existing outputs are refused: choose a new id for a revised
pack. The pack reference's [Small packs without a mod](pack-reference.md#small-packs-without-a-mod)
gives the options and input rules.

## 5. Ids and names

A pack is loaded next to the other active packs, and everything in it lives in the game's own
tables. `pack-validate --against` and the menu's clash check catch a repeat, but choose names that
cannot clash in the first place. The [pack.cfg rows](pack-reference.md#packcfg-rows) give the
characters each name may hold.

- **Pack id:** end it with a version (`villa-v1`, `villa-v2`), so that a changed pack under a new
  id can sit next to the old one on the console.
- **Archive names:** the convert commands name archives after the id (for example
  `gmveh_<id>.rpf`); `--archive` overrides it. Archive, data file, typ, map and collision file names
  must be unique across active packs.
- **New content needs new names.** A new model, weapon, component or screen effect must not use a
  name the game has. Only `override` rows replace game content.
- **Mod kit, light and siren ids** must lie above the game's own ids (the
  [Building content](pack-reference.md#building-content) section lists them) and must not repeat
  across packs loaded together. `convert-vehicle` picks the lowest ids that no pack under
  `build/custom-assets` uses. It cannot see packs built on another computer, so give packs that
  will be shared or combined distinct `--kit-id`, `--light-id` and `--siren-id`.
- **Wheel names** must not repeat across active packs.
- **Label keys** should carry a prefix of your own (`GM_<id>_...`); a key the game already has keeps
  the game's text.
- **Weapon data files** are named per weapon (`--meta-prefix`, default the model name), and each
  converted weapon gets slot order numbers right after its donor's. Give two weapons of one class
  distinct `--orders`.
- **Add-on peds:** every loaded pack shares the game's few free ped model slots, and on 01.011.001
  without boot-time pool growth no ped or clothing pack loads; the user guide's
  [Known limits](user-guide.md#10-known-limits) gives the numbers per build. Load refuses a
  selection that does not fit (`Ped model slots full (<n> free, need <m>): deselect <packs>`) before
  anything loads. Plan ped packs with that in mind. Clothing packs do not take ped model slots, but
  their `.pmt` takes a ped metadata slot.

## 6. Validate and install

```sh
./menu-ctl.sh pack-validate build/custom-assets/villa-v1
./menu-ctl.sh pack-validate build/custom-assets/villa-v1 --against build/custom-assets/villa-int-v1
PS5_HOST=<console-ip> ./menu-ctl.sh pack-install build/custom-assets/villa-v1 --activate
PS5_HOST=<console-ip> ./menu-ctl.sh pack-install build/custom-assets/villa-int-v1 --activate-add
./menu-ctl.sh pack-list
```

`pack-validate` checks rows, limits, sizes, hashes and carcols ids, and with `--against` the merge
rules (names, caps, cross-pack typ dependencies). It also counts the game tables of `GTAV_TARGET`,
so set it to the build the packs are for. Without a target, each table takes its strictest known
build, where 01.011.001's stock ped metadata refuses any ped pack. For 01.011.001 the count includes
boot-time pool growth; `BOOT_POOLS=0` checks its stock tables instead.

For an explicit offline budget, use `--capacity-mode stock`, `model-only`, `full`
or `unknown` with an exact `--target` (or `GTAV_TARGET`). Both the Python validator
and uploader accept it; `pack-validate` and `pack-install` forward it too:

```sh
GTAV_TARGET=<target> ./menu-ctl.sh pack-validate PACK_DIR --capacity-mode model-only
GTAV_TARGET=<target> ./menu-ctl.sh pack-install PACK_DIR --capacity-mode model-only --activate
```

`model-only` adds the reviewed policy's model slots while keeping stores stock;
`full` assumes both model and store growth. Growth modes require a matching,
hash-checked boot-pool input for the target, including targets under
`data/targets/ps4/`. `unknown` uses the stock fallback. Every explicit mode prints
its assumption: it is not a boot result or a measurement of current free slots.
The runtime's live checks remain authoritative. Unknown individual tables still
refuse positive usage, even with full growth selected. Without this option,
existing defaults stay unchanged. In particular, newer development PS4 targets
can default to stock even when their plugin requests growth.

The uploader's existing checks cover engine tables; run the standalone validator
for store budgets and the other complete pack checks before installing. Capacity
mode cannot be combined with the uploader's `--no-validate`, listing or uninstall
modes.

`pack-install` validates the pack again, uploads it with readback and updates the console's
installed list. `--activate` and `--activate-add` set the selection the next Load uses.
`pack-uninstall ID [--purge]` removes a pack. The reference's
[menu-ctl.sh pack commands](pack-reference.md#menu-ctlsh-pack-commands) lists every option.

## 7. Test on a console

Packs load once per GTA process, so test each change in a fresh GTA process.

1. Select the packs from the host before GTA starts (`pack-install --activate` / `--activate-add`,
   or `pack-select N`).
2. Start GTA V, load Story Mode, and inject: `./menu-ctl.sh cave-inject`. On 01.011.001, run
   `./menu-ctl.sh watch` before you start GTA instead, so the larger tables apply.
3. Start following the pack lines **before** you press Load. The console keeps only the last 128
   lines, and a busy load can push early lines out:

   ```sh
   ./menu-ctl.sh pack-notes --follow --out build/pack-notes/villa-v1.log
   ```

4. In game, press **Custom Packs > Load N selected packs**, then use the content: spawn it, walk to
   it, wear it.
5. Check the log against an expectation file:

   ```sh
   ./menu-ctl.sh pack-check villa-v1.expect build/pack-notes/villa-v1.log
   ```

An expectation file holds one rule per line, and `#` lines are comments:

```text
title: villa-v1 map and collision
pass: pack map 0 entities=
pass>=5: pack bounds [0-9]+ loaded
fail: pack load failed
```

`pass: REGEX` needs at least one matching line, `pass>=N: REGEX` at least N, and `fail: REGEX` none.
`pack-check` prints PASS, MISSING or FAIL per rule and exits non-zero unless every rule holds. A
`# GAP:` line in a followed log means lines were lost between two polls.

When a load is refused, stop there. Read `pack-notes`: its `GTAVMenu pack load failed: <step>:
<reason>` line names the step that refused and its numbers. Fix the pack, and retry in a new GTA
process.

## 8. Sharing packs

A converted pack holds data built from your own game's templates and from the mod you converted.
Share only what the mod's licence and the game's terms allow. A versioned format for distributing
packs is not defined yet; for now a pack is its folder (`resources/` with `pack.cfg`).

## 9. Supported stock inputs

`convert-override`, `convert-replace` and `convert-clothing` work only for a fixed catalog of stock
assets. The catalog says which game files own each asset; the resources themselves come from your
own matching game copy. The commands do not read an executable, decrypt archive tables or need game
keys. Texture conversion needs NumPy and the ordinary template cache.

The catalog covers PPSA04264 01.010.002:

| Route | Stock inputs |
| --- | --- |
| Weapon override | Combat Pistol models, magazine and textures, including the HD texture dictionary |
| Vehicle replacement | Police3 low/high fragments and base/HD texture dictionaries |
| Story clothing | Franklin (`player_one`), Torso drawable 14 and Legs drawable 6; matching textures and the alternate legs rig |
| Freemode apparel | MP Male (`mp_m_freemode_01`), new Legs drawables |

Other stock names and ped/slot combinations refuse; the tools report them as not reviewed. Within
these slots, the converters take any mod whose formats and rigs they support. The catalog is a fixed
list, not a scan of whatever the game holds. For a vehicle under a new name, use `convert-vehicle`.

Pass `--game /path/to/app0` and `--templates build/retail-templates` to the command. It fetches each
stock resource it needs by its pinned archive offset and length, rewraps it as RSC7, and checks its
size and SHA256. It opens the game copy read only, and never rewrites game files, archives or mod
inputs.

The fetched resources are cached under `build/stock-members/ppsa04264-01.010.002`;
`--stock-cache DIR` selects another cache. A later run can leave out `--game` when every resource it
needs is cached, and the cached bytes must match the same pins. `--target TARGET` selects the
catalog (`ppsa04264-01.010.002` is the only one). `--stock-manifest FILE` accepts a relocated copy
of the catalog's metadata only: a copy with other owner paths, coverage or resource pins fails its
identity check.

For example, running the tools directly:

```sh
python3 -I tools/convert_override.py --source /path/to/combat-pistol-mod \
  --id my-pistol --game /path/to/app0 --templates build/retail-templates
python3 -I tools/convert_pc_clothing.py --source /path/to/clothing-mod \
  --ped player_one --slot legs --drawable 6 --id my-legs \
  --game /path/to/app0 --templates build/retail-templates
python3 -I tools/convert_vehicle_replace.py --source /path/to/police3-mod \
  --id my-police --game /path/to/app0 --templates build/retail-templates \
  --repair texture-stride --repair duplicate-bones --repair fragment-quirks
```

The source can be a loose folder, an unencrypted (OPEN) PC RPF, or an OIV/ZIP package; export the
files of an encrypted PC mod archive first. The tools collect a bounded set of resources, refuse
symbolic links and conflicting duplicate names, and never run an archive's installer instructions.

The catalog keeps the stock folders and every base and patch copy of each asset. Optional HD
companions outside the catalog are reported as unknown and are not guessed; if the mod supplies an
unknown member itself, the command refuses. Shared vehicle dictionaries are refused. In game, the
menu still checks which files own each asset and whether it is in use before it loads the pack:
load before you see the replaced vehicle, draw the weapon or wear the replaced clothing. A
replacement pack never changes a stock vehicle's handling values.

For story clothing, the converter tries the target skeleton and the alternate one, and refuses a rig
that fits neither. Freemode clothing adds new styles after the game's own. Read the printed
residency and Wardrobe instructions before you test the pack.

Freemode clothing was tested with full-body suit inputs in the MP Male Legs slot; typical downloaded
freemode clothing mods may use slots that are not covered yet.
