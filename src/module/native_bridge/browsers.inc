// The spawn and pick lists: vehicles, weapons, emotes, peds, objects and scenarios, with their
// category filters, favorites and recents, and the Quick pins they share.
//
// Source fragment of native_bridge.cpp, included inside namespace gtavmenu::bridge.

// The Vehicles root holds the maintenance toggles plus a "Vehicle Spawner" submenu;
// the (large) spawn list lives in that submenu so it doesn't clutter the root. The
// spawner's first row is a "Category" cycler and the rest are one spawn row per
// catalog entry MATCHING the selected class -- rebuilt whenever the class changes.
#ifndef GTAV_MENU_VEHICLE_ROWS_MAX
#define GTAV_MENU_VEHICLE_ROWS_MAX 1024u
#endif
// Seven submenus (Browser, LS Customs, Controls, Autopilot, Garage, Spawn Options, Handling) +
// four maintenance one-shots + four upkeep toggles + Delete Vehicle.
static const uint32_t kVehicleRootRows = 16;
static const uint32_t kSpawnerItemsCap = 25u + GTAV_MENU_VEHICLE_ROWS_MAX;
// Plain statics. In the PRX build -fno-zero-initialized-in-bss places these in
// file-backed .data (the PRX loader only maps ~4 KB of BSS, so large NOBITS arrays would
// be unmapped and fault on hardware); the ps5debug build maps the whole payload.
static ShellItem g_vehicle_items[kVehicleRootRows];
static ShellItem g_spawner_items[25 + GTAV_MENU_VEHICLE_ROWS_MAX];
static uint32_t g_spawner_item_count;
static int g_vehicle_classes_seen;
// Selected vehicle-class filter: 0 = All; 1..22 = GTA V vehicle class 0..21.
static uint32_t g_spawner_class_index;

// Class names indexed so that [0] = "All" and [n] = GTA V class (n-1). Order matches
// the game's GET_VEHICLE_CLASS ids 0..21.
// Inline char arrays (not const char*) so no relocation is needed (the etaHEN fake-self
// PRX loader does not reliably apply R_X86_64_RELATIVE). See feature_catalog.h.
// The last four entries are synthetic filters (Unknown/Custom/Favorites/Recents), not class ids;
// spawner_class_filter() and rebuild_spawner_items() special-case them. Keep them last so the
// real class ids stay 1..22 (index = class + 1).
static const char kVehicleClassNames[][24] = {
    "All",       "Compacts",        "Sedans",  "SUVs",    "Coupes",
    "Muscle",    "Sports Classics", "Sports",  "Super",   "Motorcycles",
    "Off-Road",  "Industrial",      "Utility", "Vans",    "Cycles",
    "Boats",     "Helicopters",     "Planes",  "Service", "Emergency",
    "Military",  "Commercial",      "Trains",  "Unknown", "Custom",
    "Favorites", "Recents",
};

// Selected ped-browser category filter: 0 = All; 1..N = ped category (n-1). Shared by the
// skin changer, spawn-ped and spawn-bodyguard menus (they all browse the one ped catalog).
static uint32_t g_ped_category_index;

// Ped category names indexed so [0] = "All" and [n] = ped category (n-1). The entries after
// "All" come from ped_categories_generated.h in catalog category-index order, so a catalog
// row with category index N maps to kPedCategoryNames[N + 1]. Inline char arrays (not const
// char*) so no relocation is needed (the etaHEN fake-self PRX loader does not reliably apply
// R_X86_64_RELATIVE). See feature_catalog.h / devtools/generators/generate_ped_registry.py.
static const char kPedCategoryNames[][24] = {
    "All",
#include "gtavmenu/ped_categories_generated.h"
    // Synthetic filters appended after the generated categories (kept last, like the vehicle
    // class names): rebuild_ped_picker() special-cases these three. "Custom" lists the peds of the
    // loaded runtime packs (descriptor `spawn ped` rows).
    "Custom",
    "Favorites",
    "Recents",
};

// Runtime menu table; the vehicles + spawner slots point at the arrays above.
static ShellMenu g_menus[SHELL_MENU_COUNT];

// Catalog vehicles whose class the game did not resolve; the synthetic "Unknown" filter is
// skipped by the class cycler while this is zero (it would only ever show an empty list).
static uint32_t vehicle_unknown_class_count() {
  uint32_t unknown = 0;
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  for (uint32_t i = 0; i < gtav_vehicle_catalog_count; ++i)
    if (gtav_features_vehicle_class(i) < 0) ++unknown;
#else
  unknown = 1;
#endif
  return unknown;
}

static int spawner_class_filter() {
  if (g_spawner_class_index == 0u) return -1;
  if (g_spawner_class_index == 23u) return -2;
  return (int)(g_spawner_class_index - 1u);
}

static int ped_category_filter() {
  return (g_ped_category_index == 0) ? -1 : (int)(g_ped_category_index - 1);
}

// ---- Browser favorites / recents --------------------------------------------------------
// The vehicle and ped browsers each expose two synthetic filter categories (the last two
// cycler positions): "Favorites" (user-pinned via R3 on a spawn row) and "Recents"
// (auto, most-recent-first, filled when a spawn actually runs). Both are model-hash lists
// persisted in the feature profile (v7) and bridged in/out by features.cpp like theme/region.
// Pure worker-side menu bookkeeping -- no game-thread natives involved.
static uint32_t g_fav_vehicles[GTAV_FAVORITE_VEHICLES_MAX];
static uint32_t g_fav_peds[GTAV_FAVORITE_PEDS_MAX];
static uint32_t g_recent_vehicles[GTAV_RECENT_VEHICLES_MAX];
static uint32_t g_recent_peds[GTAV_RECENT_PEDS_MAX];

static const uint32_t kVehFilterCount =
    (uint32_t)(sizeof(kVehicleClassNames) / sizeof(kVehicleClassNames[0]));
static const uint32_t kVehFilterUnknown = kVehFilterCount - 4u;
// Vehicles of the loaded runtime pack (descriptor `spawn vehicle` rows, Custom Packs page).
static const uint32_t kVehFilterCustom = kVehFilterCount - 3u;
static const uint32_t kVehFilterFavorites = kVehFilterCount - 2u;
static const uint32_t kVehFilterRecents = kVehFilterCount - 1u;
static const uint32_t kPedFilterCount =
    (uint32_t)(sizeof(kPedCategoryNames) / sizeof(kPedCategoryNames[0]));
static const uint32_t kPedFilterCustom = kPedFilterCount - 3u;
static const uint32_t kPedFilterFavorites = kPedFilterCount - 2u;
static const uint32_t kPedFilterRecents = kPedFilterCount - 1u;

static int hashlist_contains(const uint32_t* a, uint32_t n, uint32_t h) {
  if (!h) return 0;
  for (uint32_t i = 0; i < n; ++i)
    if (a[i] == h) return 1;
  return 0;
}

// Toggle membership: drop if present (compacting the tail), else add into the first empty slot.
// Returns 1 if the hash is now pinned, 0 if it was removed or the list is full (40 is generous).
static int hashlist_toggle(uint32_t* a, uint32_t n, uint32_t h) {
  if (!h) return 0;
  for (uint32_t i = 0; i < n; ++i) {
    if (a[i] == h) {
      for (uint32_t j = i; j + 1u < n; ++j) a[j] = a[j + 1u];
      a[n - 1u] = 0;
      return 0;
    }
  }
  for (uint32_t i = 0; i < n; ++i) {
    if (a[i] == 0) {
      a[i] = h;
      return 1;
    }
  }
  return 0;
}

// Most-recently-used insert: move h to the front, shifting the rest down, stopping at the old
// copy or the first empty slot -- so there are never duplicates and the oldest falls off the end.
static void recents_push(uint32_t* a, uint32_t n, uint32_t h) {
  if (!h) return;
  uint32_t prev = h;
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t cur = a[i];
    a[i] = prev;
    if (cur == h || cur == 0) return;
    prev = cur;
  }
}

static int vehicle_catalog_index_for_hash(uint32_t h) {
  for (uint32_t i = 0; i < gtav_vehicle_catalog_count; ++i)
    if (gtav_vehicle_catalog[i].model_hash == h) return (int)i;
  return -1;
}

static int ped_catalog_index_for_hash(uint32_t h) {
  for (uint32_t i = 0; i < gtav_ped_model_catalog_count; ++i)
    if (gtav_ped_model_catalog[i].hash == h) return (int)i;
  return -1;
}

// ---- Global "Quick" favorites (v10) ------------------------------------------------------
// A single top-level menu that gathers user-pinned action/toggle rows from anywhere in the menu
// tree, so the rows you reach for most are one hop away. Unlike the browser favorites (which key
// on a model hash), a Quick pin identifies ANY row generically by its dispatch (action, param):
// the same key the activation path already routes on. Pins are stored as parallel arrays
// (action 0 == empty slot) persisted in the feature profile and bridged in/out by features.cpp
// like the browser favorites. Pure worker-side menu bookkeeping -- no game-thread natives.
static uint32_t g_quick_action[GTAV_QUICK_PINS_MAX];
static uint32_t g_quick_param[GTAV_QUICK_PINS_MAX];

// Toggle a (action, param) pin: drop if present (compacting the tail), else add into the first
// empty slot. Returns 1 if the row is now pinned, 0 if it was removed or the list is full.
static int quick_toggle(uint32_t action, uint32_t param) {
  if (action == GTAV_NATIVE_SHELL_ACTION_NONE) return 0;
  for (uint32_t i = 0; i < GTAV_QUICK_PINS_MAX; ++i) {
    if (g_quick_action[i] == action && g_quick_param[i] == param) {
      for (uint32_t j = i; j + 1u < GTAV_QUICK_PINS_MAX; ++j) {
        g_quick_action[j] = g_quick_action[j + 1u];
        g_quick_param[j] = g_quick_param[j + 1u];
      }
      g_quick_action[GTAV_QUICK_PINS_MAX - 1u] = 0;
      g_quick_param[GTAV_QUICK_PINS_MAX - 1u] = 0;
      return 0;
    }
  }
  for (uint32_t i = 0; i < GTAV_QUICK_PINS_MAX; ++i) {
    if (g_quick_action[i] == GTAV_NATIVE_SHELL_ACTION_NONE) {
      g_quick_action[i] = action;
      g_quick_param[i] = param;
      return 1;
    }
  }
  return 0;  // full (16 pins is generous for a console UI)
}

static int vehicle_label_is_duplicate(uint32_t index) {
  if (index >= gtav_vehicle_catalog_count) return 0;
  const char* label = gtav_vehicle_catalog[index].label;
  for (uint32_t i = 0; i < gtav_vehicle_catalog_count; ++i) {
    if (i != index && !strcmp(gtav_vehicle_catalog[i].label, label)) return 1;
  }
  return 0;
}

// Rebuild the spawner rows for the current class filter: row 0 is the class cycler,
// then the spawn rows whose vehicle class matches (all of them when filter == All).
// Each spawn row carries the model hash in .param; the hook-side spawn queue treats
// SPAWN_VEHICLE params as hashes, not catalog indices.
// Fill one vehicle spawn row from catalog entry `i`. A leading "* " marks a favorite (ASCII so
// it renders in the bitmap font). The precision caps keep "* label [model]" within label[48]
// (2 + 26 + 16 + 3 < 48; observed maxima label 25, model 14).
static void fill_vehicle_spawn_row(ShellItem* item, uint32_t i, int favorited) {
  const char* mark = favorited ? "* " : "";
  if (vehicle_label_is_duplicate(i)) {
    snprintf(item->label, sizeof(item->label), "%s%.26s [%.16s]", mark,
             gtav_vehicle_catalog[i].label, gtav_vehicle_catalog[i].model);
  } else {
    snprintf(item->label, sizeof(item->label), "%s%s", mark, gtav_vehicle_catalog[i].label);
  }
  item->type = SHELL_ROW_ACTION;
  item->submenu = SHELL_MENU_NONE;
  item->action = GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE;
  item->unavailable_reason = nullptr;
  item->param = gtav_vehicle_catalog[i].model_hash;
}

// A non-activating info row: a browser group heading (reason nullptr) or an empty-view hint whose
// reason the footer shows.
static void fill_disabled_row(ShellItem* item, const char* label, const char* reason) {
  snprintf(item->label, sizeof(item->label), "%s", label);
  item->type = SHELL_ROW_DISABLED;
  item->submenu = SHELL_MENU_NONE;
  item->action = GTAV_NATIVE_SHELL_ACTION_NONE;
  item->unavailable_reason = reason;
  item->param = 0;
}

#if GTAV_MENU_ENABLE_NATIVE_FEATURES
// The worker's Custom Packs rows, refetched by every reader (worker thread only; too big for its
// stack). A vehicle row carries the vehicle's menu name ("<Make> <Model>", the worker's
// gtav_features_pack_vehicle_name), so the browser's Custom rows and the Vehicles folder read
// alike. Returns the row count.
static GtavPackMenuRow g_pack_rows[GTAV_PACK_WORKER_ROWS];
static int fetch_pack_rows() {
  const int n = gtav_features_pack_menu(g_pack_rows, (int)GTAV_PACK_WORKER_ROWS);
  for (int i = 1; i < n; ++i) {
    if (g_pack_rows[i].action != GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE) continue;
    char name[sizeof(g_pack_rows[i].label)];
    if (gtav_features_pack_vehicle_name(g_pack_rows[i].param, name, (int)sizeof(name)) && name[0])
      memcpy(g_pack_rows[i].label, name, sizeof(name));
  }
  return n;
}
#endif

// Append the loaded runtime packs' rows of `pack_action` (SPAWN_VEHICLE / SPAWN_OBJECT /
// SPAWN_PED / GIVE_WEAPON, from gtav_features_pack_menu) to a browser page as `row_action` rows,
// locked until the packs are loaded; a disabled hint row when there are none. Each pack's rows sit
// under a heading with the pack id, as in the Custom Packs folders. Returns the count.
static uint32_t append_pack_rows(ShellItem* items, uint32_t count, uint32_t cap,
                                 uint32_t pack_action, uint32_t row_action, const char* none) {
  const uint32_t start = count;
  (void)pack_action;
  (void)row_action;
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  const GtavPackMenuRow* rows = g_pack_rows;
  const int n = fetch_pack_rows();
  int header = -1, headed = -1;
  for (int i = 1; i < n && count < cap; ++i) {
    if (rows[i].action == GTAV_NATIVE_SHELL_ACTION_NONE) {
      header = i;
      continue;
    }
    if (rows[i].action != pack_action) continue;
    if (header != headed && header >= 0) {
      if (count + 1u >= cap) break;  // never a heading without its row
      fill_disabled_row(&items[count++], rows[header].label, nullptr);
      headed = header;
    }
    ShellItem* item = &items[count++];
    snprintf(item->label, sizeof(item->label), "%.47s", rows[i].label);
    item->type = rows[i].ready ? SHELL_ROW_ACTION : SHELL_ROW_DISABLED;
    item->submenu = SHELL_MENU_NONE;
    item->action = row_action;
    item->unavailable_reason = rows[i].ready ? nullptr : "Load the pack in Custom Packs first";
    item->param = rows[i].param;
  }
#endif
  if (count == start && count < cap) {
    fill_disabled_row(&items[count++], "(load a pack in Custom Packs)", none);
  }
  return count;
}

// Number of rows of `pack_action` the active runtime packs declare (0 without packs). A browser's
// "Custom" selector value is skipped while this is 0, and "All" lists a Custom group only when > 0.
static int pack_row_count(uint32_t pack_action) {
  int declared = 0;
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  const int n = fetch_pack_rows();
  for (int i = 1; i < n; ++i) declared += g_pack_rows[i].action == pack_action;
#else
  (void)pack_action;
#endif
  return declared;
}

// "All" view tail: the loaded runtime packs' rows under a "Custom" heading, when the active packs
// declare any of this browser's kind (nothing is hidden in All).
static uint32_t append_custom_group(ShellItem* items, uint32_t count, uint32_t cap,
                                    uint32_t pack_action, uint32_t row_action, const char* none) {
  if (count >= cap || pack_row_count(pack_action) == 0) return count;
  fill_disabled_row(&items[count++], "Custom", nullptr);
  return append_pack_rows(items, count, cap, pack_action, row_action, none);
}

static void rebuild_spawner_items() {
  NB_TRACE("rs: A entered");
  NB_TRACE("rs: B cat_count=%u", gtav_vehicle_catalog_count);
  g_spawner_items[0] = {"Category",      SHELL_ROW_LIST,
                        SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_CLASS,
                        nullptr,         0};
  NB_TRACE("rs: C item0 written");
  uint32_t count = 1;
  uint32_t max_rows = kSpawnerItemsCap;
  if (g_spawner_class_index == kVehFilterCustom) {
    count =
        append_pack_rows(g_spawner_items, count, max_rows, GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE,
                         GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE, "No custom vehicles loaded");
  } else if (g_spawner_class_index == kVehFilterFavorites ||
             g_spawner_class_index == kVehFilterRecents) {
    // Synthetic Favorites/Recents views: iterate the saved hash list (favorites in pin order,
    // recents most-recent-first) and resolve each hash back to its catalog row.
    const int fav_view = (g_spawner_class_index == kVehFilterFavorites);
    const uint32_t* list = fav_view ? g_fav_vehicles : g_recent_vehicles;
    const uint32_t list_n = fav_view ? GTAV_FAVORITE_VEHICLES_MAX : GTAV_RECENT_VEHICLES_MAX;
    for (uint32_t k = 0; k < list_n && count < max_rows; ++k) {
      if (!list[k]) continue;
      int idx = vehicle_catalog_index_for_hash(list[k]);
      if (idx < 0) continue;
      fill_vehicle_spawn_row(&g_spawner_items[count++], (uint32_t)idx, fav_view);
    }
  } else if (g_spawner_class_index == 0u) {
    // The All view remains complete but is grouped by class. Iterating the alphabetic catalog
    // within each class preserves alphabetic order inside every group; unknown rows get their own
    // final group instead of silently disappearing.
    for (int wanted = 0; wanted <= 22 && count < max_rows; ++wanted) {
      const int unknown = wanted == 22;
      uint32_t heading = count++;
      fill_disabled_row(&g_spawner_items[heading],
                        unknown ? kVehicleClassNames[kVehFilterUnknown]
                                : kVehicleClassNames[(uint32_t)wanted + 1u],
                        nullptr);
      uint32_t before = count;
      for (uint32_t i = 0; i < gtav_vehicle_catalog_count && count < max_rows; ++i) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
        int cls = gtav_features_vehicle_class(i);
#else
        int cls = -1;
#endif
        if ((!unknown && cls != wanted) || (unknown && cls >= 0)) continue;
        int fav = hashlist_contains(g_fav_vehicles, GTAV_FAVORITE_VEHICLES_MAX,
                                    gtav_vehicle_catalog[i].model_hash);
        fill_vehicle_spawn_row(&g_spawner_items[count++], i, fav);
      }
      if (count == before) count = heading;
    }
    count = append_custom_group(
        g_spawner_items, count, max_rows, GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE,
        GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE, "No custom vehicles loaded");
  } else {
    int filter = spawner_class_filter();
    NB_TRACE("rs: D filter=%d; loop...", filter);
    for (uint32_t i = 0; i < gtav_vehicle_catalog_count && count < max_rows; ++i) {
      if (filter >= 0 || filter == -2) {
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
        int cls = gtav_features_vehicle_class(i);
        if ((filter >= 0 && cls != filter) || (filter == -2 && cls >= 0)) continue;
#else
        continue;  // no class data without the feature layer: specific classes are empty
#endif
      }
      int fav = hashlist_contains(g_fav_vehicles, GTAV_FAVORITE_VEHICLES_MAX,
                                  gtav_vehicle_catalog[i].model_hash);
      fill_vehicle_spawn_row(&g_spawner_items[count++], i, fav);
    }
  }
  if (count == 1 && count < max_rows) {
    // An empty view (e.g. no favorites yet) shows a locked hint instead of a bare cycler.
    fill_disabled_row(&g_spawner_items[count++], "(none)", "No vehicles in this view");
  }
  g_spawner_item_count = count;
  g_menus[SHELL_MENU_VEHICLE_SPAWNER] = {"Vehicle Browser", g_spawner_items, g_spawner_item_count};
  NB_TRACE("rs: E loop done count=%u", count);
}

// Weapon browser: row 0 is the "Category" selector (All / each weapon category / Custom), then one
// give-and-equip row per matching weapon catalog entry. "All" groups the rows under category
// headings, like the vehicle browser; a single category lists just its rows. .param carries the
// precomputed weapon joaat hash, which the game-thread give path consumes directly (same command
// lane as SPAWN_VEHICLE's model hash). Rebuilt when the selector steps and while the browser is
// open (pack weapons follow the pack load).
// Sized above the full weapon catalog (~100 rows) plus the selector, headings and a full pack
// "Custom" group (GTAV_CUSTOM_PACK_SPAWN_CAP rows), so the browser never silently truncates the
// roster; the backing array is the only cost (a few KB of ShellItem).
#ifndef GTAV_MENU_WEAPON_ROWS_MAX
#define GTAV_MENU_WEAPON_ROWS_MAX (128u + GTAV_CUSTOM_PACK_SPAWN_CAP)
#endif
static ShellItem g_weapon_picker_items[GTAV_MENU_WEAPON_ROWS_MAX];
static uint32_t g_weapon_picker_item_count;
// Selector values: [0] = "All", [n] = weapon category (n-1), and a synthetic "Custom" last (the
// weapons of the loaded runtime packs), which the selector skips while no pack adds a weapon.
static const char kWeaponFilterNames[][24] = {
    "All",      "Pistols",       "SMGs & Machine Guns", "Rifles", "Sniper Rifles",
    "Shotguns", "Heavy Weapons", "Throwables",          "Melee",  "Custom",
};
static const uint32_t kWeaponFilterCount =
    (uint32_t)(sizeof(kWeaponFilterNames) / sizeof(kWeaponFilterNames[0]));
static const uint32_t kWeaponFilterCustom = kWeaponFilterCount - 1u;
static uint32_t g_weapon_category_index;

// Number of `spawn weapon` rows the loaded runtime packs declare (0 without packs).
static int weapon_pack_count() {
  return pack_row_count(GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON);
}

static void weapon_heading(uint32_t* count, const char* label) {
  fill_disabled_row(&g_weapon_picker_items[(*count)++], label, nullptr);
}

static void build_weapon_picker_items() {
  g_weapon_picker_items[0] = {"Category",      SHELL_ROW_LIST,
                              SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_CATEGORY,
                              nullptr,         0};
  uint32_t count = 1;
  const uint32_t filter = g_weapon_category_index % kWeaponFilterCount;
  const int all = filter == 0u;
  if (filter != kWeaponFilterCustom) {
    for (uint32_t category = 0; category < GTAV_WEAPON_CATEGORY_COUNT; ++category) {
      if (count >= GTAV_MENU_WEAPON_ROWS_MAX) break;
      if (!all && category + 1u != filter) continue;
      if (all) weapon_heading(&count, kWeaponFilterNames[category + 1u]);
      for (uint32_t i = 0; i < gtav_weapon_catalog_count && count < GTAV_MENU_WEAPON_ROWS_MAX;
           ++i) {
        if (!gtav_weapon_catalog[i].hash || gtav_weapon_catalog[i].category != category) continue;
        ShellItem* item = &g_weapon_picker_items[count++];
        snprintf(item->label, sizeof(item->label), "%.40s", gtav_weapon_catalog[i].label);
        item->type = SHELL_ROW_ACTION;
        item->submenu = SHELL_MENU_NONE;
        item->action = GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON;
        item->unavailable_reason = nullptr;
        item->param = gtav_weapon_catalog[i].hash;
      }
    }
  }
  // Weapons of the loaded runtime packs (descriptor `spawn weapon` rows): under a "Custom" heading
  // in "All" when the active packs declare some, or on their own under the Custom filter.
  const int custom = filter == kWeaponFilterCustom;
  if ((custom || (all && weapon_pack_count())) && count < GTAV_MENU_WEAPON_ROWS_MAX) {
    if (all) weapon_heading(&count, kWeaponFilterNames[kWeaponFilterCustom]);
    count = append_pack_rows(g_weapon_picker_items, count, GTAV_MENU_WEAPON_ROWS_MAX,
                             GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON,
                             GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON, "No custom weapons loaded");
  }
  g_weapon_picker_item_count = count;
  g_menus[SHELL_MENU_WEAPON_PICKER] = {"Weapon Browser", g_weapon_picker_items,
                                       g_weapon_picker_item_count};
}

// Emote picker: row 0 is Stop Emote, row 1 is the Loop Emote toggle (loop vs play-once), then one
// PLAY_EMOTE row per catalog anim (.param = the gtav_anim_catalog index, read by the game-thread
// emote tick). Flat (no category), like the weapon picker; built once. Rows are NOT statically
// locked -- PLAY_EMOTE self-refuses until the frame hook is live (like the minigame toggles), so it
// dispatches and reports a toast; Loop Emote is a pure flag flip that works in any state.
#ifndef GTAV_MENU_EMOTE_ROWS_MAX
#define GTAV_MENU_EMOTE_ROWS_MAX 200u
#endif
static ShellItem g_emote_picker_items[2 + GTAV_MENU_EMOTE_ROWS_MAX];
static uint32_t g_emote_picker_item_count;

static void build_emote_picker_items() {
  g_emote_picker_items[0] = {"Stop Emote",    SHELL_ROW_ACTION,
                             SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_STOP_EMOTE,
                             nullptr,         0};
  g_emote_picker_items[1] = {"Loop Emote",    SHELL_ROW_TOGGLE,
                             SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_TOGGLE_EMOTE_LOOP,
                             nullptr,         0};
  uint32_t count = 2;
  for (uint32_t i = 0; i < gtav_anim_catalog_count && count < 2u + GTAV_MENU_EMOTE_ROWS_MAX; ++i) {
    ShellItem* item = &g_emote_picker_items[count++];
    snprintf(item->label, sizeof(item->label), "%.40s", gtav_anim_catalog[i].label);
    item->type = SHELL_ROW_ACTION;
    item->submenu = SHELL_MENU_NONE;
    item->action = GTAV_NATIVE_SHELL_ACTION_PLAY_EMOTE;
    item->unavailable_reason = nullptr;
    item->param = i;  // catalog index, read back on the game-thread emote tick
  }
  g_emote_picker_item_count = count;
  g_menus[SHELL_MENU_EMOTES] = {"Emotes", g_emote_picker_items, g_emote_picker_item_count};
}

// Ped browsers (skin changer / spawn ped / spawn bodyguard) all browse the one ped-model
// catalog (~1.1k entries from the Menyoo dump). Row 0 is the shared category cycler; the
// remaining rows are the catalog peds whose category matches the filter (all of them when
// filter == All). .param carries the precomputed model joaat hash, routed game-thread like
// SPAWN_VEHICLE. The cap holds the cycler row + every ped (1104 today) and its category headings,
// plus a full pack "Custom" group, so "All" lists the whole catalog and every pack ped.
#ifndef GTAV_MENU_PED_ROWS_MAX
#define GTAV_MENU_PED_ROWS_MAX (1136u + GTAV_CUSTOM_PACK_SPAWN_CAP)
#endif
static const uint32_t kPedPickerItemsCap = 1u + GTAV_MENU_PED_ROWS_MAX;
// The three ped browsers list the same rows (one shared category index, one favorites/recents
// list) and differ only in the row action, so they share ONE row buffer (~93 KiB) instead of
// three: it is built for the browser in g_ped_picker_menu, and sync_ped_picker() rebuilds it for
// another browser on entry. All three menus point at the buffer with the same row count, so the
// submenu count badges and the per-menu cursor/scroll memory read exactly as with three buffers.
static ShellItem g_ped_picker_items[kPedPickerItemsCap];
static uint32_t g_ped_picker_menu = SHELL_MENU_NONE;

// Rebuild a ped picker for the current category filter: row 0 is the category cycler, then
// one action row per matching catalog ped. row_action selects what activating a row does
// (SET_PLAYER_MODEL / SPAWN_PED / SPAWN_BODYGUARD). Game-thread gated (LOCK until the hook is
// live), like the vehicle browser.
// Fill one ped spawn row from catalog entry `i`. A leading "* " marks a favorite. label[48]
// holds "* " + the caption (label[40]) comfortably (2 + 40 < 48).
static void fill_ped_spawn_row(ShellItem* item, uint32_t i, uint32_t row_action, int favorited) {
  snprintf(item->label, sizeof(item->label), "%s%.40s", favorited ? "* " : "",
           gtav_ped_model_catalog[i].label);
  item->type = SHELL_ROW_ACTION;
  item->submenu = SHELL_MENU_NONE;
  item->action = row_action;
  item->unavailable_reason = nullptr;
  item->param = gtav_ped_model_catalog[i].hash;
}

static void rebuild_ped_picker(uint32_t menu_id, uint32_t row_action, const char* title) {
  ShellItem* items = g_ped_picker_items;
  items[0] = {"Category",      SHELL_ROW_LIST,
              SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_CYCLE_PED_CATEGORY,
              nullptr,         0};
  uint32_t count = 1;
  if (g_ped_category_index == kPedFilterCustom) {
    count = append_pack_rows(items, count, kPedPickerItemsCap, GTAV_NATIVE_SHELL_ACTION_SPAWN_PED,
                             row_action, "No custom peds loaded");
  } else if (g_ped_category_index == kPedFilterFavorites ||
             g_ped_category_index == kPedFilterRecents) {
    // Favorites/Recents are shared across the skin/spawn-ped/bodyguard browsers (one ped-category
    // index). Iterate the saved hash list and resolve each hash back to its catalog row.
    const int fav_view = (g_ped_category_index == kPedFilterFavorites);
    const uint32_t* list = fav_view ? g_fav_peds : g_recent_peds;
    const uint32_t list_n = fav_view ? GTAV_FAVORITE_PEDS_MAX : GTAV_RECENT_PEDS_MAX;
    for (uint32_t k = 0; k < list_n && count < kPedPickerItemsCap; ++k) {
      if (!list[k]) continue;
      int idx = ped_catalog_index_for_hash(list[k]);
      if (idx < 0) continue;
      fill_ped_spawn_row(&items[count++], (uint32_t)idx, row_action, fav_view);
    }
  } else if (g_ped_category_index == 0u) {
    // "All" groups the whole catalog under its category headings (empty groups dropped), like the
    // vehicle browser, then the packs' peds under "Custom" when the active packs declare some.
    for (uint32_t category = 0; category + 1u < kPedFilterCustom; ++category) {
      if (count >= kPedPickerItemsCap) break;
      const uint32_t heading = count++;
      fill_disabled_row(&items[heading], kPedCategoryNames[category + 1u], nullptr);
      const uint32_t before = count;
      for (uint32_t i = 0; i < gtav_ped_model_catalog_count && count < kPedPickerItemsCap; ++i) {
        if (!gtav_ped_model_catalog[i].hash || gtav_ped_model_catalog[i].category != category)
          continue;
        int fav =
            hashlist_contains(g_fav_peds, GTAV_FAVORITE_PEDS_MAX, gtav_ped_model_catalog[i].hash);
        fill_ped_spawn_row(&items[count++], i, row_action, fav);
      }
      if (count == before) count = heading;
    }
    count =
        append_custom_group(items, count, kPedPickerItemsCap, GTAV_NATIVE_SHELL_ACTION_SPAWN_PED,
                            row_action, "No custom peds loaded");
  } else {
    int filter = ped_category_filter();
    for (uint32_t i = 0; i < gtav_ped_model_catalog_count && count < kPedPickerItemsCap; ++i) {
      if (!gtav_ped_model_catalog[i].hash) continue;
      if ((int)gtav_ped_model_catalog[i].category != filter) continue;
      int fav =
          hashlist_contains(g_fav_peds, GTAV_FAVORITE_PEDS_MAX, gtav_ped_model_catalog[i].hash);
      fill_ped_spawn_row(&items[count++], i, row_action, fav);
    }
  }
  if (count == 1 && count < kPedPickerItemsCap) {
    // An empty view (no favorites / recents yet) shows a locked hint, like the vehicle browser.
    fill_disabled_row(&items[count++], "(none)", "No peds in this view");
  }
  g_ped_picker_menu = menu_id;
  g_menus[menu_id] = {title, items, count};
  // The other two browsers keep their titles and share the rows; only their count follows.
  const uint32_t ped_menus[] = {SHELL_MENU_SKIN_PICKER, SHELL_MENU_PED_SPAWNER,
                                SHELL_MENU_BODYGUARD_SPAWNER};
  for (uint32_t m : ped_menus) {
    if (m == menu_id) continue;
    g_menus[m].items = items;
    g_menus[m].item_count = count;
  }
}

static void build_skin_picker_items() {
  rebuild_ped_picker(SHELL_MENU_SKIN_PICKER, GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL,
                     "Skin Changer");
}

static void build_ped_spawner_items() {
  rebuild_ped_picker(SHELL_MENU_PED_SPAWNER, GTAV_NATIVE_SHELL_ACTION_SPAWN_PED, "Spawn Ped");
}

static void build_bodyguard_spawner_items() {
  rebuild_ped_picker(SHELL_MENU_BODYGUARD_SPAWNER, GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD,
                     "Spawn Bodyguard");
}

static int menu_is_ped_picker(uint32_t menu_id) {
  return menu_id == SHELL_MENU_SKIN_PICKER || menu_id == SHELL_MENU_PED_SPAWNER ||
         menu_id == SHELL_MENU_BODYGUARD_SPAWNER;
}

// Build the shared ped rows for `menu_id` (the spawn-ped browser for any other id).
static void build_ped_picker_for(uint32_t menu_id) {
  if (menu_id == SHELL_MENU_SKIN_PICKER)
    build_skin_picker_items();
  else if (menu_id == SHELL_MENU_BODYGUARD_SPAWNER)
    build_bodyguard_spawner_items();
  else
    build_ped_spawner_items();
}

// Re-filter the ped browsers to the current category / favorites. Called when the shared
// ped-category cycler steps or a ped favorite changes: one rebuild serves all three browsers.
static void rebuild_ped_pickers() {
  build_ped_picker_for(g_ped_picker_menu);
}

// Entering a ped browser other than the one the shared rows were built for rebuilds them with
// that browser's row action. Every navigation site calls this before reading the new menu's rows;
// it is a no-op for any other menu.
static void sync_ped_picker(uint32_t menu_id) {
  if (menu_is_ped_picker(menu_id) && menu_id != g_ped_picker_menu) build_ped_picker_for(menu_id);
}

// Selected object-browser category filter: 0 = All; 1..N = object category (n-1).
static uint32_t g_object_category_index;

// Object category names indexed so [0] = "All" and [n] = object category (n-1), from
// object_categories_generated.h (catalog category-index order: a row with category index N maps
// to kObjectCategoryNames[N + 1]). Inline char arrays (no relocation), as for kPedCategoryNames.
// The last entry, "Custom", lists the spawnable props of the loaded runtime packs (descriptor
// `spawn object` rows, Custom Packs page) instead of catalog rows.
static const char kObjectCategoryNames[][24] = {
    "All",
#include "gtavmenu/object_categories_generated.h"
    "Custom",
};
static const uint32_t kObjectFilterCustom =
    (uint32_t)(sizeof(kObjectCategoryNames) / sizeof(kObjectCategoryNames[0])) - 1u;

static int object_category_filter() {
  return (g_object_category_index == 0) ? -1 : (int)(g_object_category_index - 1);
}

#ifndef GTAV_MENU_OBJECT_SPAWN_ROWS_MAX
// Holds the whole catalog under the "All" filter (90 today) plus its category headings and a full
// pack "Custom" group (GTAV_CUSTOM_PACK_SPAWN_CAP rows), so no view truncates.
#define GTAV_MENU_OBJECT_SPAWN_ROWS_MAX (112u + GTAV_CUSTOM_PACK_SPAWN_CAP)
#endif
// Fixed header rows above the object list: the category filter, then the "Placement" submenu
// (Spawn At / Distance / Heading / Place on Ground / Auto-edit on Spawn / Move Last Object, the
// static kObjectPlacementItems page), so the picking rows start right below.
static const uint32_t kObjectHeaderRows = 2u;
static const uint32_t kObjectSpawnerItemsCap = kObjectHeaderRows + GTAV_MENU_OBJECT_SPAWN_ROWS_MAX;
static ShellItem g_object_spawner_items[kObjectSpawnerItemsCap];
static uint32_t g_object_spawner_item_count;

// Rebuild the object spawner for the current category filter: the category cycler + the Placement
// submenu link, then one SPAWN_OBJECT row per matching catalog prop. Game-thread gated (LOCK until
// the hook is live), like the vehicle / ped browsers. Called at build time and whenever the
// category cycler steps.
static void build_object_spawner_items() {
  g_object_spawner_items[0] = {"Category",      SHELL_ROW_LIST,
                               SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_CATEGORY,
                               nullptr,         0};
  // Row 1 (not row 0, unlike the submenus-first convention): the browser selector keeps row 0 in
  // every browser.
  g_object_spawner_items[1] = {"Placement",
                               SHELL_ROW_SUBMENU,
                               SHELL_MENU_OBJECT_PLACEMENT,
                               GTAV_NATIVE_SHELL_ACTION_NONE,
                               nullptr,
                               0};
  uint32_t count = kObjectHeaderRows;
  if (g_object_category_index == kObjectFilterCustom) {
    count = append_pack_rows(g_object_spawner_items, count, kObjectSpawnerItemsCap,
                             GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT,
                             GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT, "No custom props loaded");
    g_object_spawner_item_count = count;
    g_menus[SHELL_MENU_OBJECT_SPAWNER] = {"Spawn Object", g_object_spawner_items,
                                          g_object_spawner_item_count};
    return;
  }
  // "All" groups the catalog under its category headings (empty groups dropped), then the packs'
  // props under "Custom" when the active packs declare some; a category lists just its rows.
  const int filter = object_category_filter();
  const uint32_t first = filter < 0 ? 0u : (uint32_t)filter;
  const uint32_t last = filter < 0 ? kObjectFilterCustom - 1u : (uint32_t)filter + 1u;
  for (uint32_t category = first; category < last && count < kObjectSpawnerItemsCap; ++category) {
    const uint32_t heading = count;
    if (filter < 0)
      fill_disabled_row(&g_object_spawner_items[count++], kObjectCategoryNames[category + 1u],
                        nullptr);
    const uint32_t before = count;
    for (uint32_t i = 0; i < gtav_object_catalog_count && count < kObjectSpawnerItemsCap; ++i) {
      if (!gtav_object_catalog[i].hash || gtav_object_catalog[i].category != category) continue;
      ShellItem* item = &g_object_spawner_items[count++];
      snprintf(item->label, sizeof(item->label), "%.40s", gtav_object_catalog[i].label);
      item->type = SHELL_ROW_ACTION;
      item->submenu = SHELL_MENU_NONE;
      item->action = GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT;
      item->unavailable_reason = nullptr;
      item->param = gtav_object_catalog[i].hash;
    }
    if (count == before) count = heading;
  }
  if (filter < 0)
    count = append_custom_group(g_object_spawner_items, count, kObjectSpawnerItemsCap,
                                GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT,
                                GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT, "No custom props loaded");
  g_object_spawner_item_count = count;
  g_menus[SHELL_MENU_OBJECT_SPAWNER] = {"Spawn Object", g_object_spawner_items,
                                        g_object_spawner_item_count};
}

// Selected scenario-browser category filter: 0 = All; 1..N = scenario category (n-1).
static uint32_t g_scenario_category_index;

// Scenario category names indexed so [0] = "All" and [n] = scenario category (n-1), from
// scenario_categories_generated.h (catalog category-index order: a row with category index N maps
// to kScenarioCategoryNames[N + 1]). Inline char arrays (no relocation), as for kPedCategoryNames.
static const char kScenarioCategoryNames[][24] = {
    "All",
#include "gtavmenu/scenario_categories_generated.h"
};

static int scenario_category_filter() {
  return (g_scenario_category_index == 0) ? -1 : (int)(g_scenario_category_index - 1);
}

#ifndef GTAV_MENU_SCENARIO_ROWS_MAX
// Holds the whole catalog under the "All" filter (89 today), so no category page truncates.
#define GTAV_MENU_SCENARIO_ROWS_MAX 256u
#endif
// Fixed header row above the scenario list: the category filter cycler.
static const uint32_t kScenarioHeaderRows = 1u;
static const uint32_t kScenarioPickerItemsCap = kScenarioHeaderRows + GTAV_MENU_SCENARIO_ROWS_MAX;
static ShellItem g_scenario_picker_items[kScenarioPickerItemsCap];
static uint32_t g_scenario_picker_item_count;

// Rebuild the scenario picker for the current category filter: row 0 is the category cycler, then
// one START_SCENARIO row per matching catalog scenario. Each row carries its *catalog index* in
// .param (not a hash, unlike the spawn browsers): the game-thread handler reads
// gtav_scenario_catalog[param].name and passes it to TASK_START_SCENARIO_IN_PLACE. Game-thread
// gated (LOCK until the hook is live), like the object / ped browsers. Called at build time and
// whenever the category cycler steps.
static void rebuild_scenario_picker() {
  g_scenario_picker_items[0] = {"Category",      SHELL_ROW_LIST,
                                SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_CYCLE_SCENARIO_CATEGORY,
                                nullptr,         0};
  uint32_t count = kScenarioHeaderRows;
  // "All" groups the catalog under its category headings (empty groups dropped); a category lists
  // just its rows.
  const int filter = scenario_category_filter();
  const uint32_t names =
      (uint32_t)(sizeof(kScenarioCategoryNames) / sizeof(kScenarioCategoryNames[0]));
  const uint32_t first = filter < 0 ? 0u : (uint32_t)filter;
  const uint32_t last = filter < 0 ? names - 1u : (uint32_t)filter + 1u;
  for (uint32_t category = first; category < last && count < kScenarioPickerItemsCap; ++category) {
    const uint32_t heading = count;
    if (filter < 0)
      fill_disabled_row(&g_scenario_picker_items[count++], kScenarioCategoryNames[category + 1u],
                        nullptr);
    const uint32_t before = count;
    for (uint32_t i = 0; i < gtav_scenario_catalog_count && count < kScenarioPickerItemsCap; ++i) {
      if (!gtav_scenario_catalog[i].name[0] || gtav_scenario_catalog[i].category != category)
        continue;
      ShellItem* item = &g_scenario_picker_items[count++];
      snprintf(item->label, sizeof(item->label), "%.40s", gtav_scenario_catalog[i].label);
      item->type = SHELL_ROW_ACTION;
      item->submenu = SHELL_MENU_NONE;
      item->action = GTAV_NATIVE_SHELL_ACTION_START_SCENARIO;
      item->unavailable_reason = nullptr;
      item->param = i;  // catalog index, read back on the game thread
    }
    if (count == before) count = heading;
  }
  g_scenario_picker_item_count = count;
  g_menus[SHELL_MENU_SELF_SCENARIO_PICKER] = {"Scenarios", g_scenario_picker_items,
                                              g_scenario_picker_item_count};
}
