// The pages built at run time: the Vehicles root, Quick, Custom Packs with its folders, Find, and
// the table of category selectors.
//
// Source fragment of native_bridge.cpp, included inside namespace gtavmenu::bridge after
// browsers.inc.

static void build_vehicle_items() {
  // Layout convention (same as the static menus): submenu rows first, then the leaf rows. Submenus:
  // Browser (spawn) -> Customs -> Controls -> Autopilot -> Garage (saved vehicles) -> Spawn Options
  // (create-time toggles) -> Handling (performance / driving). Leaf rows: maintenance one-shots,
  // then upkeep toggles, with the destructive Delete last.
  g_vehicle_items[0] = {"Vehicle Browser",
                        SHELL_ROW_SUBMENU,
                        SHELL_MENU_VEHICLE_SPAWNER,
                        GTAV_NATIVE_SHELL_ACTION_NONE,
                        nullptr,
                        0};
  g_vehicle_items[1] = {"LS Customs",
                        SHELL_ROW_SUBMENU,
                        SHELL_MENU_VEHICLE_CUSTOMS,
                        GTAV_NATIVE_SHELL_ACTION_NONE,
                        nullptr,
                        0};
  g_vehicle_items[2] = {"Controls",
                        SHELL_ROW_SUBMENU,
                        SHELL_MENU_VEHICLE_CONTROLS,
                        GTAV_NATIVE_SHELL_ACTION_NONE,
                        nullptr,
                        0};
  g_vehicle_items[3] = {"Autopilot",
                        SHELL_ROW_SUBMENU,
                        SHELL_MENU_AUTOPILOT,
                        GTAV_NATIVE_SHELL_ACTION_NONE,
                        nullptr,
                        0};
  g_vehicle_items[4] = {"Garage",
                        SHELL_ROW_SUBMENU,
                        SHELL_MENU_VEHICLE_GARAGE,
                        GTAV_NATIVE_SHELL_ACTION_NONE,
                        nullptr,
                        0};
  g_vehicle_items[5] = {"Spawn Options",
                        SHELL_ROW_SUBMENU,
                        SHELL_MENU_VEHICLE_SPAWN_OPTIONS,
                        GTAV_NATIVE_SHELL_ACTION_NONE,
                        nullptr,
                        0};
  g_vehicle_items[6] = {"Handling",
                        SHELL_ROW_SUBMENU,
                        SHELL_MENU_VEHICLE_HANDLING,
                        GTAV_NATIVE_SHELL_ACTION_NONE,
                        nullptr,
                        0};
  // Maintenance one-shots.
  g_vehicle_items[7] = {"Fix Vehicle",   SHELL_ROW_ACTION,
                        SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_FIX_VEHICLE,
                        nullptr,         0};
  g_vehicle_items[8] = {"Clean Vehicle", SHELL_ROW_ACTION,
                        SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_CLEAN_VEHICLE,
                        nullptr,         0};
  g_vehicle_items[9] = {"Repair + Clean", SHELL_ROW_ACTION,
                        SHELL_MENU_NONE,  GTAV_NATIVE_SHELL_ACTION_REPAIR_CLEAN_VEHICLE,
                        nullptr,          0};
  g_vehicle_items[10] = {"Place on Wheels", SHELL_ROW_ACTION,
                         SHELL_MENU_NONE,   GTAV_NATIVE_SHELL_ACTION_PLACE_ON_WHEELS,
                         nullptr,           0};
  // Upkeep toggles (keep the vehicle in a desired state).
  g_vehicle_items[11] = {"Vehicle God Mode",
                         SHELL_ROW_TOGGLE,
                         SHELL_MENU_NONE,
                         GTAV_NATIVE_SHELL_ACTION_TOGGLE_VEHICLE_GOD,
                         nullptr,
                         0};
  g_vehicle_items[12] = {"Keep Clean",    SHELL_ROW_TOGGLE,
                         SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_TOGGLE_KEEP_CLEAN,
                         nullptr,         0};
  g_vehicle_items[13] = {"Keep Repaired", SHELL_ROW_TOGGLE,
                         SHELL_MENU_NONE, GTAV_NATIVE_SHELL_ACTION_TOGGLE_KEEP_REPAIRED,
                         nullptr,         0};
  g_vehicle_items[14] = {"Engine Always On",
                         SHELL_ROW_TOGGLE,
                         SHELL_MENU_NONE,
                         GTAV_NATIVE_SHELL_ACTION_TOGGLE_ENGINE_ON,
                         nullptr,
                         0};
  // Delete Current Vehicle: game-thread DELETE_ENTITY one-shot, so it locks until the frame hook
  // is live (gtav_features_action_is_gated), like the spawn rows. Kept last (destructive).
  g_vehicle_items[15] = {"Delete Vehicle", SHELL_ROW_ACTION,
                         SHELL_MENU_NONE,  GTAV_NATIVE_SHELL_ACTION_DELETE_VEHICLE,
                         nullptr,          0};
}

// The Quick menu's rows are copies of the originals they pin. Find the live source row for a
// (action, param) pin by scanning every built menu except Quick itself; returns nullptr when the
// source menu has not been built yet or a dynamic row is currently filtered out (build_quick_items
// then renders a name-only fallback so a pin never silently vanishes).
static const ShellItem* find_row_for_action_param(uint32_t action, uint32_t param) {
  if (action == GTAV_NATIVE_SHELL_ACTION_NONE) return nullptr;
  for (uint32_t m = 0; m < SHELL_MENU_COUNT; ++m) {
    if (m == SHELL_MENU_QUICK || m == SHELL_MENU_FIND) continue;  // derived menus, not pin sources
    const ShellMenu* menu = &g_menus[m];
    for (uint32_t i = 0; i < menu->item_count; ++i) {
      const ShellItem* it = &menu->items[i];
      if (it->action == action && it->param == param && it->type != SHELL_ROW_SUBMENU) return it;
    }
  }
  return nullptr;
}

static ShellItem g_quick_items[GTAV_QUICK_PINS_MAX];
static uint32_t g_quick_item_count;

// Rebuild the Quick menu from the current pins. Each pin copies its source row verbatim (label,
// type, action, param, unavailable_reason) so a pinned toggle renders its live checkmark for free
// (shell_toggle_is_on keys off the global mask, not the menu) and a gated row stays locked the same
// way. Must run after the source menus are built; called last in build_menus() and on every
// pin/unpin. With no pins, a single disabled hint row keeps the menu from being blank.
void build_quick_items() {
  uint32_t count = 0;
  for (uint32_t i = 0; i < GTAV_QUICK_PINS_MAX; ++i) {
    if (g_quick_action[i] == GTAV_NATIVE_SHELL_ACTION_NONE) continue;
    ShellItem* dst = &g_quick_items[count++];
    const ShellItem* src = find_row_for_action_param(g_quick_action[i], g_quick_param[i]);
    if (src) {
      *dst = *src;
    } else {
      snprintf(dst->label, sizeof(dst->label), "%.40s",
               gtav_native_bridge_action_name(g_quick_action[i]));
      dst->type = SHELL_ROW_ACTION;
      dst->submenu = SHELL_MENU_NONE;
      dst->action = g_quick_action[i];
      dst->unavailable_reason = nullptr;
      dst->param = g_quick_param[i];
    }
  }
  if (count == 0) {
    fill_disabled_row(&g_quick_items[0], "(empty)", "Pin a row with R3");
    count = 1;
  }
  g_quick_item_count = count;
  g_menus[SHELL_MENU_QUICK] = {"Quick", g_quick_items, g_quick_item_count};
}

// Top-level "Custom Packs" and its folders (shell_menu_defs.hpp kCustomPackFolders), all built from
// the worker's rows (gtav_features_pack_menu). The root holds the load row (or the load's progress)
// and the folder links: Manage Packs always, a content folder only while the loaded packs have rows
// of its kind. Manage Packs holds the installed list a page at a time behind a "< page/pages >"
// selector, one selection toggle per installed pack, and the uninstall row. Each content folder
// lists its rows grouped per pack under a heading (the pack id), locked until the packs are loaded.
// Rebuilt on entry and periodically while any of these pages is open, so the progress label and the
// lock state follow the worker's state machine.
#define GTAV_PACK_FOLDER_COUNT 7u  // kCustomPackFolders: Manage Packs + six content folders
static_assert(sizeof(kCustomPackFolders) / sizeof(kCustomPackFolders[0]) == GTAV_PACK_FOLDER_COUNT,
              "pack_folder_of and the root links index kCustomPackFolders");
static ShellItem g_custom_pack_items[1u + GTAV_PACK_FOLDER_COUNT];
static uint32_t g_custom_pack_item_count;
// Selection state of the installed-pack toggle rows, by row param (installed index); the worker
// lists up to GTAV_PACK_TOGGLE_ROWS installed packs (custom_pack_select.inc
// GTAV_PACK_INSTALLED_MAX).
static uint8_t g_pack_toggle_on[GTAV_PACK_TOGGLE_ROWS];
// Manage Packs: the controls (the load row, the uninstall row and the revert-overrides row), the
// installed list's heading and every installed pack; the menu scrolls, so the list has no pages.
static ShellItem g_pack_manage_items[4u + GTAV_PACK_TOGGLE_ROWS];
static uint32_t g_pack_manage_item_count;
// The content folders share one pool: every spawn, map and place row of the merged set, a heading
// per pack in each folder, and a "(none)" row per empty folder.
#define GTAV_PACK_FOLDER_ITEMS                                                          \
  (GTAV_CUSTOM_PACK_SPAWN_CAP + GTAV_CUSTOM_PACK_MAP_CAP + GTAV_CUSTOM_PACK_PLACE_CAP + \
   (GTAV_PACK_FOLDER_COUNT - 1u) * GTAV_CUSTOM_PACK_ACTIVE_MAX + GTAV_PACK_FOLDER_COUNT)
static ShellItem g_pack_folder_items[GTAV_PACK_FOLDER_ITEMS];

// The Custom Packs pages: the root and its folders (the rebuild and the label-follow paths key on
// it).
static int menu_is_custom_pack(uint32_t menu) {
  if (menu == SHELL_MENU_CUSTOM_PACKS) return 1;
  for (const ShellItem& folder : kCustomPackFolders)
    if (folder.submenu == menu) return 1;
  return 0;
}

#if GTAV_MENU_ENABLE_NATIVE_FEATURES
// The kCustomPackFolders index a worker content row belongs to (1..6), or 0 for the rest.
static uint32_t pack_folder_of(uint32_t action) {
  switch (action) {
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE:
      return 1u;
    case GTAV_NATIVE_SHELL_ACTION_GIVE_WEAPON:
    case GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_COMPONENT:  // attachments sit with their weapon
      return 2u;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_PED:
      return 3u;
    case GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT:
      return 4u;
    case GTAV_NATIVE_SHELL_ACTION_APPLY_PACK_TIMECYCLE:
    case GTAV_NATIVE_SHELL_ACTION_PLAY_PACK_PTFX:
      return 5u;
    case GTAV_NATIVE_SHELL_ACTION_TELEPORT_PACK_MAP:
      return 6u;
    default:
      return 0u;
  }
}

// Copy worker row `src` into a menu row: a toggle (an installed pack), a list row (uninstall) or an
// action, locked with the worker's reason until it is ready.
static void fill_pack_row(ShellItem* dst, const GtavPackMenuRow* src) {
  snprintf(dst->label, sizeof(dst->label), "%.47s", src->label);
  const int toggle = src->toggle >= 0 && src->param < GTAV_PACK_TOGGLE_ROWS;
  if (toggle) g_pack_toggle_on[src->param] = src->toggle ? 1u : 0u;
  dst->type = !src->ready ? SHELL_ROW_DISABLED : toggle ? SHELL_ROW_TOGGLE : SHELL_ROW_ACTION;
  dst->submenu = SHELL_MENU_NONE;
  dst->action = src->action;
  dst->param = src->param;
  // "Uninstall < id >" is a pick-then-apply list row (list_kinds.def CHOICE, param 0 so the
  // two-press confirm applies); the worker owns the target and pushes the id as the list value.
  if (src->ready && src->action == GTAV_NATIVE_SHELL_ACTION_UNINSTALL_PACK) {
    dst->type = SHELL_ROW_LIST;
    dst->action = GTAV_NATIVE_SHELL_ACTION_UNINSTALL_PACK;
  }
  dst->unavailable_reason =
      src->ready ? nullptr : (src->reason ? src->reason : "Not available yet");
}

// Manage Packs from the worker rows: the controls first (the load row, so packs load from the page
// that selects them, then uninstall and revert), then the installed list under its heading. 0
// when the worker sent no installed list (packs unavailable): the page shows the load row's reason.
static uint32_t build_pack_manage_rows(const GtavPackMenuRow* rows, int n) {
  int listed = 0;
  for (int i = 1; i < n && !listed; ++i)
    listed = rows[i].action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_ACTIVE;
  if (!listed) return 0;
  const uint32_t cap = sizeof(g_pack_manage_items) / sizeof(g_pack_manage_items[0]);
  uint32_t count = 0;
  fill_pack_row(&g_pack_manage_items[count++], &rows[0]);  // load row / progress
  for (int i = 1; i < n && count < cap; ++i)
    if (rows[i].action == GTAV_NATIVE_SHELL_ACTION_UNINSTALL_PACK ||
        rows[i].action == GTAV_NATIVE_SHELL_ACTION_REVERT_PACK_OVERRIDES)
      fill_pack_row(&g_pack_manage_items[count++], &rows[i]);
  for (int i = 1; i < n && count < cap; ++i) {
    if (rows[i].action != GTAV_NATIVE_SHELL_ACTION_TOGGLE_PACK_ACTIVE) continue;
    if (rows[i].param == GTAV_PACK_MENU_LIST_ROW) {
      char heading[sizeof(g_pack_manage_items[0].label)];
      snprintf(heading, sizeof(heading), "-- %.40s --", rows[i].label);
      fill_disabled_row(&g_pack_manage_items[count++], heading, nullptr);
    } else {
      fill_pack_row(&g_pack_manage_items[count++], &rows[i]);
    }
  }
  return count;
}

// Content folder `folder` (kCustomPackFolders index 1..6) from the worker rows into the pool at
// `*used`: its rows in worker order, each pack's first one after a heading with the pack id.
// Returns the row count (0: the folder stays hidden and shows a "(none)" row if open).
static uint32_t build_pack_folder_rows(const GtavPackMenuRow* rows, int n, uint32_t folder,
                                       uint32_t* used) {
  const uint32_t start = *used;
  int header = -1, headed = -1;
  for (int i = 1; i < n && *used < GTAV_PACK_FOLDER_ITEMS; ++i) {
    if (rows[i].action == GTAV_NATIVE_SHELL_ACTION_NONE) {
      header = i;
      continue;
    }
    if (pack_folder_of(rows[i].action) != folder) continue;
    if (header != headed && header >= 0) {
      if (*used + 1u >= GTAV_PACK_FOLDER_ITEMS) break;  // never a heading without its row
      fill_disabled_row(&g_pack_folder_items[(*used)++], rows[header].label, nullptr);
      headed = header;
    }
    fill_pack_row(&g_pack_folder_items[(*used)++], &rows[i]);
  }
  return *used - start;
}
#endif

static void build_custom_pack_items() {
  uint32_t count = 0;
  uint32_t folder_rows[GTAV_PACK_FOLDER_COUNT] = {};
  uint32_t folder_start[GTAV_PACK_FOLDER_COUNT] = {};
  uint32_t used = 0;
  g_pack_manage_item_count = 0;
  // Without the shared /data (the worker's load row says so) there is nothing to manage or browse:
  // the root is info rows only, so the cursor rests on them and the footer shows the whole fix.
  int no_data = 0;
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
  const int n = fetch_pack_rows();
  no_data = n > 0 && !g_pack_rows[0].ready && g_pack_rows[0].reason &&
            strcmp(g_pack_rows[0].reason, GTAV_CUSTOM_DATA_UNAVAILABLE) == 0;
  const int locked = gtav_frame_hook_code_locked();
  if (n > 0) {
    fill_pack_row(&g_custom_pack_items[count++], &g_pack_rows[0]);  // load row / progress
    if (no_data) {
      const char* reason = g_custom_pack_items[0].unavailable_reason;
      fill_disabled_row(&g_custom_pack_items[count++], GTAV_CUSTOM_DATA_FIX_ROW, reason);
      fill_disabled_row(&g_custom_pack_items[count++], GTAV_CUSTOM_DATA_RETRY_ROW, reason);
    } else if (!locked) {
      g_pack_manage_item_count = build_pack_manage_rows(g_pack_rows, n);
      for (uint32_t f = 1; f < GTAV_PACK_FOLDER_COUNT; ++f) {
        folder_start[f] = used;
        folder_rows[f] = build_pack_folder_rows(g_pack_rows, n, f, &used);
      }
    }
  }
#endif
  if (count == 0) {
    ShellItem* dst = &g_custom_pack_items[0];
    snprintf(dst->label, sizeof(dst->label), "Custom packs unavailable");
    dst->type = SHELL_ROW_DISABLED;
    dst->submenu = SHELL_MENU_NONE;
    dst->action = GTAV_NATIVE_SHELL_ACTION_NONE;
    dst->unavailable_reason = "Needs a CUSTOM_PACKS=1 build";
    dst->param = 0;
    count = 1;
  } else if (!no_data) {
    // Manage Packs always; a content folder only while it has rows.
    for (uint32_t f = 0; f < GTAV_PACK_FOLDER_COUNT; ++f)
      if (f == 0u || folder_rows[f]) g_custom_pack_items[count++] = kCustomPackFolders[f];
  }
  g_custom_pack_item_count = count;
  g_menus[SHELL_MENU_CUSTOM_PACKS] = {"Custom Packs", g_custom_pack_items,
                                      g_custom_pack_item_count};
  if (g_pack_manage_item_count == 0)
    fill_disabled_row(&g_pack_manage_items[g_pack_manage_item_count++], "(none)",
                      g_custom_pack_items[0].unavailable_reason);
  g_menus[SHELL_MENU_PACK_MANAGE] = {"Manage Packs", g_pack_manage_items, g_pack_manage_item_count};
  // Every folder stays registered (an open folder that empties shows "(none)").
  for (uint32_t f = 1; f < GTAV_PACK_FOLDER_COUNT; ++f) {
    if (!folder_rows[f] && used < GTAV_PACK_FOLDER_ITEMS) {
      folder_start[f] = used;
      fill_disabled_row(&g_pack_folder_items[used++], "(none)", "Load the packs first");
      folder_rows[f] = 1;
    }
    g_menus[kCustomPackFolders[f].submenu] = {
        kCustomPackFolders[f].label, &g_pack_folder_items[folder_start[f]], folder_rows[f]};
  }
}

// Top-level "Find": a flat, alphabetised index of every actionable row in the tree, so any feature
// is reachable without walking the menus. Built once after the source
// menus (like Quick). The giant dynamic catalogs are excluded -- their thousands of spawn rows
// would swamp the index -- as are the Quick/Find hubs themselves.
#ifndef GTAV_FIND_ITEMS_CAP
#define GTAV_FIND_ITEMS_CAP 384u
#endif
static ShellItem g_find_items[GTAV_FIND_ITEMS_CAP];
static uint32_t g_find_item_count;

static int find_menu_is_excluded(uint32_t m) {
  switch (m) {
    case SHELL_MENU_QUICK:
    case SHELL_MENU_FIND:
    case SHELL_MENU_CUSTOM_PACKS:
    case SHELL_MENU_PACK_MANAGE:
    case SHELL_MENU_PACK_VEHICLES:
    case SHELL_MENU_PACK_WEAPONS:
    case SHELL_MENU_PACK_PEDS:
    case SHELL_MENU_PACK_OBJECTS:
    case SHELL_MENU_PACK_EFFECTS:
    case SHELL_MENU_PACK_LOCATIONS:
    case SHELL_MENU_VEHICLE_SPAWNER:
    case SHELL_MENU_SKIN_PICKER:
    case SHELL_MENU_WEAPON_PICKER:
    case SHELL_MENU_PED_SPAWNER:
    case SHELL_MENU_OBJECT_SPAWNER:
    case SHELL_MENU_SELF_SCENARIO_PICKER:
    case SHELL_MENU_EMOTES:
    case SHELL_MENU_BODYGUARD_SPAWNER:
      return 1;
    default:
      return 0;
  }
}

// Case-insensitive label order so the Find index reads A->Z.
static int find_label_less(const char* a, const char* b) {
  a = localized(a);
  b = localized(b);
  for (;; ++a, ++b) {
    int ca = (*a >= 'A' && *a <= 'Z') ? (*a + 32) : (int)(unsigned char)*a;
    int cb = (*b >= 'A' && *b <= 'Z') ? (*b + 32) : (int)(unsigned char)*b;
    if (ca != cb) return ca < cb;
    if (ca == 0) return 0;  // equal
  }
}

void build_find_items() {
  uint32_t count = 0;
  int truncated = 0;
  for (uint32_t m = 0; m < SHELL_MENU_COUNT && !truncated; ++m) {
    if (find_menu_is_excluded(m)) continue;
    const ShellMenu* menu = &g_menus[m];
    for (uint32_t i = 0; i < menu->item_count; ++i) {
      const ShellItem* it = &menu->items[i];
      // Index only actionable rows: skip submenus (navigation, not a feature) + pure-info rows.
      if (it->type != SHELL_ROW_ACTION && it->type != SHELL_ROW_TOGGLE &&
          it->type != SHELL_ROW_LIST) {
        continue;
      }
      if (it->action == GTAV_NATIVE_SHELL_ACTION_NONE) continue;
      // De-dup by (action, param) so a feature listed in two menus appears once.
      int dup = 0;
      for (uint32_t j = 0; j < count; ++j) {
        if (g_find_items[j].action == it->action && g_find_items[j].param == it->param) {
          dup = 1;
          break;
        }
      }
      if (dup) continue;
      if (count >= GTAV_FIND_ITEMS_CAP) {
        truncated = 1;
        break;
      }
      g_find_items[count++] = *it;
    }
  }
  // Alphabetise (insertion sort by label). Small N, runs once at build time.
  for (uint32_t a = 1; a < count; ++a) {
    ShellItem key = g_find_items[a];
    uint32_t b = a;
    while (b > 0 && find_label_less(key.label, g_find_items[b - 1].label)) {
      g_find_items[b] = g_find_items[b - 1];
      --b;
    }
    g_find_items[b] = key;
  }
  if (count == 0) {
    fill_disabled_row(&g_find_items[0], "(no features)", nullptr);
    count = 1;
  }
  g_find_item_count = count;
  g_menus[SHELL_MENU_FIND] = {"Find", g_find_items, g_find_item_count};
  if (truncated) {
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "find index truncated at cap=%u",
                       (unsigned)GTAV_FIND_ITEMS_CAP);
  }
}

// Browser "Category" selectors, one table row each: the selected index, its value names, the
// rebuild that re-filters the rows below, and the browsers whose cursor returns to the selector.
// gtav_native_bridge_adjust and shell_list_value both read this table.
// Filled at runtime (like g_menus) so its pointers need no load-time relocation.
struct BrowserFilter {
  uint32_t action;
  uint32_t* index;
  const char (*names)[24];
  uint32_t count;
  int (*skip)(uint32_t value);  // 1 = step over this value (it would only show an empty list)
  void (*rebuild)();
  uint32_t menus[3];  // SHELL_MENU_NONE = unused slot
  const char* log_name;
};
static BrowserFilter g_browser_filters[5];
static uint32_t g_browser_filter_count;

// The selectors step over a value that would only show an empty list: Unknown while every vehicle
// class resolved, and Custom while the active packs declare nothing of that kind.
static int skip_vehicle_filter(uint32_t value) {
  if (value == kVehFilterUnknown) return vehicle_unknown_class_count() == 0u;
  return value == kVehFilterCustom && pack_row_count(GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE) == 0;
}
static int skip_ped_filter(uint32_t value) {
  return value == kPedFilterCustom && pack_row_count(GTAV_NATIVE_SHELL_ACTION_SPAWN_PED) == 0;
}
static int skip_object_filter(uint32_t value) {
  return value == kObjectFilterCustom && pack_row_count(GTAV_NATIVE_SHELL_ACTION_SPAWN_OBJECT) == 0;
}
static int skip_weapon_filter(uint32_t value) {
  return value == kWeaponFilterCustom && weapon_pack_count() == 0;
}

static void build_browser_filters() {
  uint32_t n = 0;
  g_browser_filters[n++] = {GTAV_NATIVE_SHELL_ACTION_CYCLE_VEHICLE_CLASS,
                            &g_spawner_class_index,
                            kVehicleClassNames,
                            kVehFilterCount,
                            skip_vehicle_filter,
                            rebuild_spawner_items,
                            {SHELL_MENU_VEHICLE_SPAWNER, SHELL_MENU_NONE, SHELL_MENU_NONE},
                            "vehicle class"};
  g_browser_filters[n++] = {GTAV_NATIVE_SHELL_ACTION_CYCLE_WEAPON_CATEGORY,
                            &g_weapon_category_index,
                            kWeaponFilterNames,
                            kWeaponFilterCount,
                            skip_weapon_filter,
                            build_weapon_picker_items,
                            {SHELL_MENU_WEAPON_PICKER, SHELL_MENU_NONE, SHELL_MENU_NONE},
                            "weapon category"};
  // One ped selector is shared by the skin / spawn-ped / bodyguard browsers.
  g_browser_filters[n++] = {
      GTAV_NATIVE_SHELL_ACTION_CYCLE_PED_CATEGORY,
      &g_ped_category_index,
      kPedCategoryNames,
      kPedFilterCount,
      skip_ped_filter,
      rebuild_ped_pickers,
      {SHELL_MENU_SKIN_PICKER, SHELL_MENU_PED_SPAWNER, SHELL_MENU_BODYGUARD_SPAWNER},
      "ped category"};
  g_browser_filters[n++] = {GTAV_NATIVE_SHELL_ACTION_CYCLE_OBJECT_CATEGORY,
                            &g_object_category_index,
                            kObjectCategoryNames,
                            kObjectFilterCustom + 1u,
                            skip_object_filter,
                            build_object_spawner_items,
                            {SHELL_MENU_OBJECT_SPAWNER, SHELL_MENU_NONE, SHELL_MENU_NONE},
                            "object category"};
  g_browser_filters[n++] = {
      GTAV_NATIVE_SHELL_ACTION_CYCLE_SCENARIO_CATEGORY,
      &g_scenario_category_index,
      kScenarioCategoryNames,
      (uint32_t)(sizeof(kScenarioCategoryNames) / sizeof(kScenarioCategoryNames[0])),
      nullptr,
      rebuild_scenario_picker,
      {SHELL_MENU_SELF_SCENARIO_PICKER, SHELL_MENU_NONE, SHELL_MENU_NONE},
      "scenario category"};
  g_browser_filter_count = n;
}

static const BrowserFilter* browser_filter(uint32_t action) {
  for (uint32_t i = 0; i < g_browser_filter_count; ++i)
    if (g_browser_filters[i].action == action) return &g_browser_filters[i];
  return nullptr;
}
