# User guide

This guide is for players on a PS5: installing, updating and removing the menu, fixing common
problems, and loading custom packs in game. On a PS4, install the plugin as the
[PS4 plugin guide](ps4-plugin.md) describes; its custom packs work as sections 5 to 11 describe.
To make packs, read the [pack author guide](pack-author-guide.md). The
[pack reference](pack-reference.md) covers the `pack.cfg` format and the host commands.

## 1. What you need

- A jailbroken PS5 with a payload launcher, or OnionHEN or etaHEN, and GTA V at one of the
  versions in the README's [supported games](../README.md#supported-games) table.
- For custom packs only:
  - ShadowMountPlus or a HEN setup that shares the console's `/data` folder with GTA, whether the
    game is installed from an exFAT image or a native `.pkg`.
  - A PC on the same network (Linux is the tested host) with Python 3.11 or newer, `curl` and a
    copy of this repository: the pack tools are in the repository, not in the release ZIPs.
  - The console's FTP server. Run `export PS5_HOST=<console-ip>` once in your shell; `PS5_FTP_PORT`
    defaults to 2121.

Custom packs are **experimental**. They work on 01.010.002 (PPSA04263 and PPSA04264) and
01.011.001 (PPSA04264); 01.005.000 runs the ordinary menu with custom packs off.

## 2. Install the menu

Download one PS5 package from the release (the README's [download](../README.md#download) table
lists them). To check the download on a PC, put `SHA256SUMS` next to the ZIP and run
`sha256sum --ignore-missing -c SHA256SUMS`. Every package supports all the PS5 builds in the table
and picks the right one at launch.

| Delivery | Steps |
| --- | --- |
| Standalone | Send `gtav-menu-daemon.elf` with your payload launcher **before** starting GTA. The worker for every build is embedded; nothing else is uploaded. |
| OnionHEN | Copy `GTAV00001.elf` to `/data/OnionHEN/plugins/`. In Toolbox, open **Payloads & Kernel > Plugins > GTAV Menu** and enable **Running** (and **Auto-start** to start it with the launcher). Targets OnionHEN v0.0.13. |
| etaHEN | Copy `GTAV00001.plugin` to `/data/etaHEN/plugins/` (only that file; its helper is embedded). Enable **Running** under **Toolbox > Plugins**. Targets the etaHEN 2.5B plugin interface. |

Start GTA and load Story Mode. After the **GTAVMenu injected** notification, press
**R1 + D-pad Left**. The loader keeps watching and injects again after every GTA
relaunch, so you install once per console boot (or never again, with **Auto-start**).

**Bigger tables on 01.011.001.** When the loader is running before GTA starts, it enlarges the
game's vehicle, ped and asset tables at launch, which leaves room for many more add-on vehicles
and peds (section 10). Started after GTA, it keeps the stock tables. If the loader cannot undo its
startup patch cleanly, it does not inject the menu into that GTA process; restart GTA. The
01.010.002 and 01.005.000 builds keep their stock tables.

**Tested setups.** Standalone and OnionHEN are tested on 01.010.002 (US and EU), and standalone on
01.011.001 (including relaunches and the bigger tables). Not yet tested on a console: automatic
selection of 01.005.000 and 01.011.001 by a package, and OnionHEN and etaHEN on 01.011.001. The
etaHEN package was tested on etaHEN Beta2.6A only, not on stock 2.5B.

To build the menu yourself or inject it from a PC, see [Building from source](building.md).

## 3. Update, stop or uninstall

- **Stop a plugin:** turn **Auto-start** and **Running** off in its Toolbox, then wait until
  `/data/GTAVMenu/daemon.lock` disappears. **Stop the standalone loader:** create an empty file
  `/data/GTAVMenu/daemon.stop`. Run only one loader at a time.
- **Update:** stop the loader, replace the file you installed with the new release's, and start it
  again. After replacing an etaHEN plugin, reboot and reload etaHEN before enabling it: Toolbox can
  keep the previous plugin's code in memory. The startup notification names the running release.
- **Uninstall:** stop the loader and delete the file you installed (`GTAV00001.elf` or
  `GTAV00001.plugin`); for standalone, stop sending the ELF. `/data/GTAVMenu/` holds the menu's
  settings, saved vehicles and scenes, installed packs and its log; delete it too to remove
  everything.

## 4. Troubleshooting

| Problem | What to do |
| --- | --- |
| No **GTAVMenu injected** notification | Make sure the loader runs (plugin **Running** on, or the standalone ELF sent) and that your game is a supported title and version: other builds are refused. Then restart GTA. |
| "needs kstuff for this copy" | The console locks the code of official copies on firmware 14.40 and newer. Start kstuff (kstuff-ng or kstuff-lite), then restart GTA. |
| "cannot read the game's code" | The same lock, and the menu could not work around it. Send the log when you report it. |
| "does not support firmware 14.00 to 14.23" | Nothing you can change: on these versions, checking the game could switch the console off. |
| The notification appeared but the menu does not open | Press **R1 + D-pad Left** in Story Mode free roam; the menu starts hidden. |
| Injection failed or was partial | Close GTA and start a fresh Story Mode session. Do not inject twice into the same game process. |
| **Custom Packs** shows `Custom packs unavailable` | Share `/data` with GTA (section 5), then restart GTA. The rest of the menu works without it. |
| **Custom Packs** says the console locks this copy's code | Packs cannot load into an official copy on firmware 14.40 and newer. The rest of the menu works. |
| Anything else | The loader writes `/data/GTAVMenu/gtav-menu.log`; include it when you report a problem. |

## 5. Custom packs: shared game storage

Packs live at `/data/GTAVMenu/custom/packs/<id>/` on the console. GTA must see that same `/data`
folder through ShadowMountPlus or the HEN setup; the loader does not mount or copy pack files into
the game.

If GTA cannot access shared `/data`, the regular menu still starts. **Custom Packs** shows
`Custom packs unavailable`, and loading packs and exporting templates are refused. Saved maps and
profiles also need writable game access to their `/data` paths. Enable the shared folder in your
HEN or mount setup and restart GTA before retrying. Installed packs stay installed.

## 6. Install a pack

A pack is a folder whose `resources/` subfolder holds a `pack.cfg` file, one to four `.rpf` archives
and sometimes `.meta` data files. To install one from the PC:

```sh
PS5_HOST=<console-ip> ./menu-ctl.sh pack-install path/to/my-pack            # install only
PS5_HOST=<console-ip> ./menu-ctl.sh pack-install path/to/my-pack --activate-add
```

`pack-install` checks the pack first and refuses a damaged or invalid one. It then uploads every
file, reads each one back to check it, adds the pack to the console's installed list and prints the
in-game step. `--activate` makes it the only selected pack. `--activate-add` adds it to the
selection, and refuses if it clashes with packs already selected.

Other host commands:

| Command | What it does |
| --- | --- |
| `./menu-ctl.sh pack-list` | Lists the installed packs in menu order. `*` marks selected packs, and the number is the menu row. |
| `./menu-ctl.sh pack-select N` | Selects or deselects installed pack N. |
| `./menu-ctl.sh pack-validate DIR --against OTHER` | Checks whether two packs can be selected together, without uploading anything. |
| `./menu-ctl.sh pack-uninstall ID [--purge]` | Removes a pack from the installed list and the selection. `--purge` also deletes its files. |
| `./menu-ctl.sh pack-autoload` | Presses Load from the PC. |
| `./menu-ctl.sh pack-notes` | Prints the detailed `GTAVMenu pack ...` lines behind a refusal. |

The full list is in the reference's
[menu-ctl.sh pack commands](pack-reference.md#menu-ctlsh-pack-commands).

## 7. Select and load packs in game

1. Load Story Mode, wait for the menu, and stay in free roam.
2. Open **Custom Packs > Manage Packs**. Its first rows are the controls (**Load N selected
   packs**, **Uninstall**, and **Revert overrides** once overrides are loaded). Below them,
   **Installed packs** lists the installed packs (section 10 gives the limits). Press Cross on a
   pack to select or deselect it. The line below the list describes the highlighted pack: its
   description, version and author, what it adds (for example `Adds 2 vehicles, 1 map, 4 labels`),
   and whether it clashes with the packs already selected.
3. Press **Load N selected packs** (the first row of Manage Packs, or of **Custom Packs**). All
   selected packs load together. A toast reports `Custom packs ready: ...` when they have loaded.
   Before a load, the line below the Load row shows the game's free slots for packs.
4. The loaded content then appears in folders on **Custom Packs**: **Vehicles**, **Weapons**,
   **Peds**, **Objects**, **Effects** (screen effects and particles) and **Locations** (teleports to
   the packs' maps). Each folder groups its rows by pack. The same rows appear in the **Custom**
   category of the Vehicle Browser, the Weapon Browser, **Spawn > Peds** and **Spawn > Objects**.

Things to know:

- **Loading cannot be undone.** Each pack loads once per GTA process and stays until GTA closes.
- **You can add packs later.** After a load, select more packs and press **Add N selected packs**
  (the same row): only the new packs load, and the loaded ones stay usable meanwhile. This works for
  vehicle, ped, weapon and effect packs. Packs with texture cards, maps, archetypes (typ),
  collision, stock overrides or hides load only with the first Load of a game. Once one of those is
  loaded, or to add one, the list row reads **Installed, next launch** and the selection applies to
  the next GTA launch.
- **Stock replacements** (a pack that replaces a game car, texture or piece of clothing) must load
  before the game loads the original. If one is already in use, the load says
  `<member> in use; restart GTA`. **Manage Packs > Revert overrides (N)** puts the stock content back
  once nothing is using it: the menu unloads the replaced files the game only keeps cached, so it
  finishes within seconds once the car is deleted (**Spawn > Spawned Entities > Clear Vehicles**),
  the weapon put away or the clothing changed. While something still uses them it waits and tries
  again every 2 seconds for up to 3 minutes.
- **Clothing for a story character or ped** must load before that ped is spawned.
- **Uninstall in game:** the last row of **Manage Packs**, **Uninstall: <pack>**. Pick the pack with
  Left/Right, then press Cross twice. The files stay on the console, and `pack-install` restores
  the pack.

### Saving a scene with pack props

**Spawn > Spawned Entities > Save Map** saves the vehicles, peds and objects you spawned with the
menu, and **Load Map** places them again in a later session. A prop from a loaded pack is saved by
its name together with its pack's id. Load Map then refuses the file with `Load pack <id> first`,
and places nothing, until **Custom Packs > Load** has loaded a pack that has that prop. So after a
restart: select and load the packs first, then press Load Map. A saved map holds at most 32
entities of each kind and props of up to 8 packs; Save Map refuses a scene with props of more packs
and writes nothing.

Props of a converted map mod's props pack are listed under **Spawn > Objects** (Category: Custom)
and **Custom Packs > Objects**, so you can place them yourself and save the result.

### Waiting for a tuned car

Packs that add mod kits or custom wheels change a game table that cars with LS Customs parts use.
Loading that data file while such a car is near you would free parts or wheels the car is drawing,
so the load waits on that file instead of failing:

- At Load, the toast `Tuned car nearby (parked ones count): the load may wait` warns you.
- While it waits, the load row reads `Waiting: tuned car nearby; move away`. Any car with LS Customs
  parts counts: your own car, parked cars, and the character's personal car outside their house
  (Franklin's, for example).
- Walk or drive away. When no tuned car is streamed in, the toast `Custom packs: tuned car gone,
  loading on` appears and the load continues by itself.
- After 3 minutes it stops with `Tuned car nearby (parked ones too)`. Restart GTA, then load
  somewhere without tuned cars (the Maze Bank roof works).

## 8. When a load is refused

A refused load shows on the first row of **Custom Packs** (`Load failed: <reason>`) and as a toast.
When one pack's file or row refused, the toast starts with that pack's id (`<pack>: <reason>`), and
so does the line below the list while that row is highlighted. Other refusals (selecting,
uninstalling, spawn rows) show only as a toast.

The toast gives a short reason; `./menu-ctl.sh pack-notes` on the PC shows the full one. It prints
the session's `GTAVMenu pack ...` lines, which the menu saves on the console about once a second.
Messages that say "see notes" or "see klog" are explained there. The pack reference's
[Troubleshooting](pack-reference.md#troubleshooting) section describes those lines.
`./menu-ctl.sh pack-list` shows what the console has installed and selected.

### Selecting and loading

| Message | What to do |
| --- | --- |
| `Custom packs unavailable`, `Custom packs unavailable: share /data via ShadowMountPlus/HEN, restart GTA` | GTA cannot reach the console's shared `/data`. Enable it in ShadowMountPlus or your HEN setup (section 5), then restart GTA. The rest of the menu works; until then the **Custom Packs** page shows only this message. |
| `Load packs (none selected)` | Select a pack under **Installed packs** in **Manage Packs** first. |
| `16 packs selected; deselect one first` | The selection is full ([section 10](#10-known-limits)). Deselect a pack first. |
| `packs/active is invalid`, `packs/active is invalid; fix it on the host` | The console's selection file is damaged. Select the packs again from the PC with `pack-install --activate` or `pack-select N`. |
| `Pack selection invalid; reselect`, `A pack.cfg is invalid; reinstall`, `Selected packs clash or too big` | The game could not read the selection or a `pack.cfg`, or the selected packs do not fit together. Reinstall or reselect, then restart GTA. |
| `Could not save the selection; retry`, `<id> still listed; uninstall on the host` | The menu could not write the console's pack folder. Retry, or use `pack-select` or `pack-uninstall` on the PC; `pack-notes` has the error numbers. |
| `Pack list changed; press again`, `Pack load is running; retry` | The list changed, or a load is running. Press the row again. |
| `Menu busy; press Load again` | The menu was checking the selection at that moment. Press Load again. |
| `Load in Story mode, then retry` | Load packs once Story Mode is running. |
| `Game busy; retry in free roam`, `Game busy loading; retry later`, `Game still starting; retry later` | The game was not at a safe point for that step. Retry in free roam in Story Mode. |
| `Wait for the pack load to finish` | Uninstall waits until the load ends. |
| `Packs already loaded; restart GTA`, `Packs already loading or loaded`, `Load failed; restart GTA to load again`, `Loaded by host commands`, `Loaded by host commands; restart GTA` | Packs load once per GTA process. Restart GTA to load a different set. A Load refused before its first archive went to the game (a clash, full slots, a stock model name such as `Model name already used`, a bad archive) left nothing behind: deselect the named pack or fix the selection, and press Load again without a restart. |
| `Add N selected packs`, `Selected packs are loaded`, `Loaded packs have maps or overrides; restart GTA to load more`, `<pack> has maps or overrides; restart GTA to load it`, `Deselect <pack>: <what>` | After a finished load, the Load row adds only the newly selected packs (section 7). They are checked against the loaded packs and the game's free slots, then registered, streamed and loaded from where the last load stopped, while the loaded packs stay usable. A refused add changes nothing. Adding works only while neither the loaded packs nor the new ones have texture cards, typs, maps, collision, overrides or hides, whose steps run once per game: in practice vehicle, ped, weapon and effect packs. Select a pack that is not loaded yet, or restart GTA to load a pack with those rows. |
| `Load the packs first`, `Map is not active yet` | The row works once the load reaches **Ready**. |
| `Player not ready; retry in free roam`, `Map has no teleport point` | The row needs a player in free roam, or the map row has no teleport coordinates. |
| `Load pack <id> first` (from **Load Map**) | The saved map uses props of that pack. Load the pack from **Custom Packs** first ([Saving a scene with pack props](#saving-a-scene-with-pack-props)). |
| `a saved map can name at most 8 packs; these entities use <n>` (from **Save Map**) | Up to 16 packs can be loaded, but a map file names at most 8. Nothing was saved. Clear the spawned entities and place props of at most 8 packs, then save again. |

### Clashes, limits and free slots

| Message | What to do |
| --- | --- |
| `Deselect <pack>: same <kind> <name>`, `Clashes with <pack>: same <kind> <name>.`, `Load blocked: packs clash`, `<pack> and <pack>: same <kind> <name>; deselect one` | Two packs use the same name: the same archive, map, typ, data file, collision file, label, override target or wheel icon, or the same vehicle, weapon, ped, prop, effect or attachment name. Only one of them can be selected: deselect the named pack. A pack author can rename the content instead and check the set with `pack-validate --against`. |
| `Limit reached: too many <rows>; deselect a pack`, `Over the limit with the others: too many <rows>.`, `Load blocked: over a limit` | Together the selected packs exceed a shared limit: a row cap, or the archive or data byte total, in the pack reference's [Limits](pack-reference.md#limits). Deselect a pack. |
| `Load blocked: <Store> slots full`, `Load blocked: <Store> slots full (<n> free, need <m>).`, `<Store> slots full (<n> free, need <m>): deselect <packs>`, `<Store> slots full (<n> free, need <m>): not selected`, `Load blocked: Vehicle slots full`, `Load blocked: Ped metadata slots full`, `Ped model slots full (<n> free, need <m>): deselect <packs>` | Before anything loads, the menu counts what the selected packs add (archive files, texture or drawable slots, models, weapon components or weapon files) and checks it against the game's free slots ([section 10](#10-known-limits)). Deselect the named packs, or restart GTA if packs already loaded. **Manage Packs** marks each of them with `Load blocked`, and a toast that cannot fit every id gives their count (`deselect 2 vehicle packs`). Each pack's line starts with what it needs (`Needs 12 frag, 31 txd, 1 vehicle.`, with `(estimated)` for a keyed archive or a data file the menu cannot count). While nothing blocks the load, the **Load** row's footer shows the game's free slots: `Free: frag 564, ...` in a fresh 01.010.002 game, and on 01.011.001 `frag 2284` with the bigger tables (section 2) or `frag 284` without. `pack-notes` shows the same as `pack census ...`. The pack reference's [Store slots](pack-reference.md#store-slots) lists what each store counts. |
| `Load failed: <Store> slots full`, `<Store> slots full (<n> free, need <m>); restart GTA`, `<pack>: <Store> slots full (<n> free, need <m>)` | The game used up slots between the check and the load, or a data file declared more models than expected. The load stops at once, without waiting. Deselect the named packs, or restart GTA and load again. `pack-notes` shows each store's need and free slots (`pack store need ...`). |
| `Too many custom vehicles loaded`, `Too many custom peds loaded`, `Too many custom weapon models`, `Too many weapon components`, `Too many weapon files loaded`, `Too many models; load fewer packs`, `Too many interiors; restart GTA` | The game's fixed table for that kind is full ([section 10](#10-known-limits) gives the sizes). Load fewer packs, or restart GTA. The menu checks the selection before Load (`Load blocked: Vehicle slots full`), so these texts appear only when a data file holds more models than its pack declared. On the PC, `pack-validate --against` and `pack-install --activate-add` count the set and refuse it first. |
| `Out of memory; load fewer packs`, `Game slots full; load fewer packs` | The game has too little free memory, or too few free slots in its archive table, for the selected packs. Load fewer packs. |

### Pack files and archives

| Message | What to do |
| --- | --- |
| `<id>: pack.cfg invalid; reinstall it`, `Load blocked: bad pack.cfg`, `pack.cfg invalid; reinstall it.`, `pack.cfg unreadable; reinstall it` | That pack's `pack.cfg` is missing, damaged or from a newer builder. Reinstall the pack with `pack-install`; `pack-validate` names the bad row. A pack made with newer tools can need the current menu (section 11). |
| `Pack files damaged; reinstall it`, `Pack file missing; reinstall it` | A file on the console differs from `pack.cfg` or is missing. Reinstall the pack with `pack-install`, which checks every upload by reading it back. |
| `Pack path too long; shorten it`, `Could not prepare archive; retry` | The pack or cache path is too long, or the PS4 could not make its verified keyed-archive cache. Shorten the pack or archive name and retry. |
| `Pack archive is not a valid RPF`, `Pack archive format not supported`, `Pack archive has no usable files` | An archive is not a PS5 RPF7 archive, its table cannot be read, or it holds nothing the game can use. Rebuild it with `build_runtime_pack.py`. |
| `Pack archive did not load`, `Game could not open archive`, `Game refused the pack archive`, `Packs not registered; restart GTA`, `Packs did not register; see notes` | The game did not take or could not open the pack's archives. Restart GTA and load again; if it happens again, read `pack-notes`. |

### Game version and game state

| Message | What to do |
| --- | --- |
| `Wrong game version (data loader)`, `Wrong game version (file device)`, `Wrong game version (archives)`, `Wrong game version (overrides)`, `Wrong game version (maps)`, `Wrong game version (collision)`, `Wrong game version (interiors)`, `Wrong game version (labels)`, `Wrong game version (clothing)`, `Wrong game version (components)`, `Wrong game version (audio)`, `Wrong game version (game code)` | A code check for that area failed: the game build is not the one the menu was built for. The menu refuses rather than guess. Custom packs work on 01.010.002 and 01.011.001. |
| `Pack rows out of step; restart GTA`, `Game state unexpected; restart GTA`, `Game state unreadable; restart GTA` | The menu could not read a game table it checks first, or its own state is out of step. Restart GTA; `pack-notes` names the table. |
| `timed out in <step>` | The step never finished. Restart GTA before retrying; `pack-notes` shows the last state. |
| `... see notes`, `... see pack-notes` | The step stopped without its own reason. Run `./menu-ctl.sh pack-notes` on the PC; it shows the last state. |
| `Needs a newer menu build` | This menu build lacks a game function the row needs (effects, attachments). Update the menu. |

### Data files and names

| Message | What to do |
| --- | --- |
| `Data file type not supported`, `Data file name too long`, `Data type not supported on PS4` | The pack needs a data type that the selected game build supports, and a shorter file name. |
| `Data file empty or not XML`, `Data file is not valid XML`, `Data file layout not supported` | The data file lists nothing, is not plain XML meta (no DOCTYPE, no `&lt;` or numeric references, no `--` in comments, no `<` or `>` in attribute values), or names an entry outside its `<InitDatas>` list. |
| `Data file in use; restart GTA`, `Game refused the data file`, `Data file did not load fully`, `Game did not queue the data file`, `A data file was refused; see notes` | The game did not take a data file; `pack-notes` names it. Restart GTA before retrying. |
| `Model name already used`, `Weapon name already used`, `Component name already used`, `Screen effect name already used` | New content must use a name that the game and the other packs do not use. On PS4 a Load refuses a vehicle or ped whose model name the game already has (stock, or another pack's) before copying anything, and the toast names the pack: deselect it; a restart does not help. |
| `Component name repeated in file`, `Screen effect name repeated`, `Each screen effect needs a name`, `Screen effects: none or over 64` | The data file must list each component or screen effect once, with a name, and hold 1 to 64 screen effects. |
| `Weapons did not register`, `Components did not register` | The weapon or component file loaded, but its entries did not appear; `pack-notes` names them. |

### Vehicles, clothing, audio, labels and effects

| Message | What to do |
| --- | --- |
| `Waiting: tuned car nearby; move away`, `Tuned car nearby (parked ones too)` | The load waits for tuned cars to leave; see [Waiting for a tuned car](#waiting-for-a-tuned-car). After the second text, restart GTA. |
| `Custom wheels are not supported`, `Custom wheels unsupported on PS4` | The selected build cannot add custom wheels. Remove them from the pack's `carcols.meta` (the PS4 converter requires `--drop-wheels`). |
| `Carcols kits unavailable on PS4` | The PS4 menu cannot grow the game's carcols render pool. Remove the mod kits and custom wheels, or add fewer vehicles. |
| `Clothing file lacks ped/dlc names`, `fullDlcName must be ped_dlcName`, `Clothing ped model not found` | The clothing file needs one `pedName` (an existing ped), `dlcName` and `fullDlcName`, with `fullDlcName` set to `<pedName>_<dlcName>`. |
| `Clothing already added`, `Clothing archive not registered`, `Clothing did not attach to the ped` | The clothing loaded before, its archive is not in the pack, or the ped did not take it. Restart GTA and check `pack-notes`. |
| `Ped in use; restart and load first` | Clothing must load before that ped is spawned. |
| `Audio file damaged or wrong format`, `Audio file has a reserved object` | An `AUDIO_GAMEDATA` file is not a game-data chunk the game can take (`make_audio_gamedata.py check` names the problem), or it defines the audio object the game re-initialises on every load (copy only the objects you need with `make_audio_gamedata.py car`). |
| `Audio name in use; rename it` | The game, or a pack loaded earlier in this GTA process, already has an audio chunk of that name. Rename the file's `<chunk>`, or restart GTA. |
| `Game refused some text labels`, `Pack has no labels` | The game refused some `label` rows (`pack-notes` gives the counts; a key the game already has keeps the game's text and is not refused), or the pack has no `label` rows (host `pack-labels`). |
| `Screen effect did not load; see notes`, `Screen effect did not apply`, `Effect file not found in pack`, `Effect did not load; see notes`, `Effect did not start; retry` | A pack screen effect or particle effect did not play: its file is missing from the pack or did not stream in. `pack-notes` has the details. |
| `Attachment did not come off`, `Weapon refused the attachment` | The weapon did not take or drop the pack component. The component must match the weapon; `pack-notes` has the details. |

### Stock replacements

| Message | What to do |
| --- | --- |
| `Override target not found`, `Override target not supported`, `Stock file overlaid by another mod`, `Override archive has extra files` | An `override` row names no stock member the menu can replace, the member is already replaced by another mod, or the overlay archive holds files that no `override` row names. |
| `Stock asset in use; restart GTA`, `<member> in use; restart GTA` | A stock model or texture the pack replaces is already loaded. Restart GTA and load the packs before using it. |
| `Override did not apply` | The stock member was not replaced; `pack-notes` names it. |
| `No overrides loaded`, `Overrides already reverted`, `Revert failed; see pack-notes` | **Revert overrides** (`pack-revert`) has nothing to put back, already did, or could not. Read `pack-notes`. |
| `Waiting: <member> in use; move away`, `Revert gave up: <member> still in use`, `Revert stopped; see pack-notes`, `<member> changed since load; restart GTA` | **Revert overrides** waits while the stock model is in use, tries again every 2 seconds, and reverts by itself once nothing uses it (`Overrides reverted after <n>s`). Delete the car (**Spawn > Spawned Entities > Clear Vehicles**), put the weapon away or change the clothing, and move far away; a removed weapon's model unloads about 2 minutes later. After 3 minutes it gives up (press it again). It also stops on another refusal, or when the game replaced the asset after the load. |

### Maps, collision and interiors

| Message | What to do |
| --- | --- |
| `Stock typ not found in the game` | A `retail` typ row, a `typdep` row or a `mapdep ... retail` row names a typ the game does not have. |
| `Typ already bound; restart GTA`, `Stock typ failed; see pack-notes`, `Timed out waiting for archetypes` | A typ or its dependency did not load. Restart GTA and read `pack-notes`. |
| `Map archetype file not in pack`, `Map file not found in pack` | A `map` row's file or its `mapdep` typ is in no loaded archive. Add it to the pack, or select the pack that holds the typ. |
| `Map file already in use`, `Map file not supported`, `Game refused the map file`, `Map did not activate`, `Map dependency failed; see notes`, `Map was refused; see pack-notes` | The map did not load. Restart GTA; if it happens again, rebuild the map with `make_pmap.py`. |
| `Collision file not found in pack`, `Collision file already in use`, `Collision file did not load`, `Collision did not load; see notes` | A `bounds` row's file is missing from the archives or did not load. Rebuild it with `make_static_pbn.py`. |
| `Interior data freed; restart GTA`, `Interior map lacks its proxy`, `Interior collision not loaded yet`, `Interior collision did not attach` | The interior did not set up. Restart GTA and load again, and check the `mapdep ... interior` row. |

### PS4 only

| Message | What to do |
| --- | --- |
| `Maps and typs unsupported on PS4`, `Not a PS4 pack (no .o* files)` | The PS4 menu loads vehicles, their data files and stock overrides only. A pack with `typ`, `map` or `bounds` rows, or an archive with PS5 (`.p*`) resources instead of PS4 (`.o*`) ones, is refused before anything loads. Deselect it, or convert the pack for the PS4. |
| `Overrides not supported on PS4` | Older PS4 plugin builds refused every `override` row. Current builds replace the PS4 forms of stock members (`.otd`, `.oft`, `.odr`, `.odd`) and put them back with **Revert overrides**. A PS4 pack whose rows name PS5 forms (`.p*`) is refused when its `pack.cfg` is read. |
| `Model already in game; restart GTA` | Older PS4 plugin builds gave this for a model the game already had. Current builds say `Packs already loaded; restart GTA` when an earlier Load in this GTA process (also before a plugin reload) has the pack, and `Model name already used` for a stock or another pack's model name. |

## 9. What works

Each item says which menu rows to use.

- **Vehicles.** Converted PC add-on cars and motorbikes, including emergency vehicles with their own
  sirens and a wheelchair. Each has its make and model name, handling, mod kit and LS Customs parts
  with their real names, and its own engine-sound settings built from the game's sounds. Spawn them
  from the Vehicle Browser's **Custom** category or **Custom Packs > Vehicles**. **LS Customs > Part
  Type / Part** reaches every kit slot of the car, and **Vehicles > Spawn Options > Spawn Upgraded**
  fits the top part of every slot. Liveries are under **LS Customs > Plates & Livery > Livery**:
  Left/Right steps through the car's texture liveries and then its kit liveries (shown by name, or
  `Kit Livery N/M`).
- **Custom wheels.** Rims from a car mod, chosen in the menu's **Vehicles > LS Customs >
  Cosmetics**. Load the pack on foot, away from modded cars. Then, in a car, set **Wheel Type** to
  the wheels' type (Cross applies it; a car's default type may be another one, such as High End on
  supercars), and step **Wheels**: the pack's wheels are the last designs of that type, shown with
  their position and name (for example `51/54 Chiron Classique`).
- **Replacing a stock car.** A PC "replace" mod becomes the body of a game car (for example every
  Adder, traffic included), with its textures. Its handling and sirens stay stock.
- **Props and maps.** New props with collision, map placements of up to several hundred objects
  each, whole PC map mods (villas, parks) split into several packs, new interiors (each with a
  **Locations** teleport inside), collision converted from PC mods, and stock world objects hidden
  around a spot.
- **Peds and clothing.** Add-on peds, including multi-part peds with hats and glasses, hair, and
  female peds, worn from **Self > Appearance > Skin Changer > Custom** and dressed with
  **Self > Appearance > Wardrobe** (Cross applies the highlighted style). New clothing for story
  characters (replacing one of their outfits) and new styles for the online characters' freemode
  peds, which Wardrobe lists after the game's own.
- **Weapons.** New weapons with their own models and attachments, each cloned from a game weapon
  that decides its class (pistols, SMGs, rifles, a knife and a katana have been tested), with a
  weapon wheel icon borrowed from a game weapon in the same slot. Pack weapons are in the **Weapon
  Browser** (Custom). Its footer names the weapon wheel slot, the borrowed icon, how many
  components the weapon takes and whether it can be tinted (`Tints: 8` or `Tints: none`).
  **Weapons > Attachments > Component** works on the weapon in hand, pack or stock: Left/Right
  picks one of the parts it takes (a default part reads `(default)`), and Cross fits or removes it.
  The older per-slot rows for stock weapons are under **Attachments > Quick Slots (retail)**.
  **Weapon Tint** recolours converted weapons like stock ones (a weapon without a tint palette
  shows `no tint palette`), and **Give Max Ammo** also fills pack weapons.
- **Textures, screen effects and particles.** Texture replacements, new screen-effect (timecycle)
  modifiers and copies of existing particle effects.
- **Saved scenes with pack props** (section 7).

## 10. Known limits

- **16 active packs, 128 installed.** You can select at most 16 packs at once, and **Manage Packs**
  lists up to 128 installed packs. The active packs also share limits on archives, maps, collision
  files, labels and spawn rows; the pack reference's [Limits](pack-reference.md#limits) lists them.
- **No unload.** Each pack loads once per GTA process. Restart GTA to change the loaded packs.
- **Add-on vehicles, peds and weapons per GTA process.** The game's model tables and asset stores
  have a fixed size per build, and the model tables are nearly full. Load refuses a selection that
  does not fit (`Load blocked: Vehicle slots full`) before anything loads. In a fresh game, across
  all selected packs, about this many fit:

  | Game | Add-on vehicles | Add-on peds | Weapon models | Weapon components | Weapon files |
  | --- | --- | --- | --- | --- | --- |
  | 01.010.002 | 7 | 4 | 63 | 5 | 6 |
  | 01.011.001, loader started before GTA | 203 | 105 | 63 | 5 | 6 |
  | 01.011.001, loader started after GTA | 3 | 5 | 63 | 5 | 6 |

  A loader running before GTA starts grows the 01.011.001 vehicle table from 640 to 840 models and
  the ped table from 440 to 540 (section 2). It also grows the fragment, texture, archetype, ped
  metadata, ped drawable and particle stores, once per launch, before the game reads its pool sizes.
  Ped metadata, which every ped and clothing pack needs, then has 1001 free slots. A loader that
  joins a running game keeps the stock tables, where ped metadata has 1 free slot, so ped and
  clothing packs do not load. The 01.010.002 ped table holds 430 models. No build grows the weapon
  tables (610 weapon models and 470 weapon components). The active-pack limit and the store slots
  apply on top of these numbers.
- **Custom wheels only in the menu's LS Customs.** The real LS Customs shop lists a fixed set of
  designs per wheel type (Sport ends at Split Six) and never shows pack wheels.
- **Pools made from props are not swimmable.** Many map mods build their pools from water-surface
  props. They look right, but the game treats them as solid props, not as water.
- **Not every mod converts.** The converters do not take the models of GTA V Enhanced mods, a
  vehicle mod's own engine recordings, models larger than one game resource (64 MiB), or every
  freemode clothing slot yet. The [pack author guide](pack-author-guide.md) says what each
  converter takes.
- **Not supported:** streaming large city-scale content from disk instead of memory, new vehicle
  sound recordings, brand-new particle effects, new weapon wheel artwork, whole replacement maps (a
  full city, level or water swap), game versions other than those in the README, and peds with
  non-standard skeletons (animals, extra bones).

## 11. Known issues

- **Kit liveries need cars converted with v0.2.0 or later tools.** A car converted earlier shows
  its kit liveries in the list, but they draw nothing on the car. Convert the car again.
- **Packs with a `tints` row need a current menu.** Weapons converted with the current tools carry
  that row, and an older menu refuses their `pack.cfg` (`<id>: pack.cfg invalid; reinstall it`).
  Install the current release.
