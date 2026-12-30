// What a button does: move the cursor, page, jump, pin, adjust a value, open a page or start an
// action.
//
// Source fragment of native_bridge.cpp.

// Pure-info rows the d-pad cursor should skip over (the Controls reference page, numeric stubs, the
// empty-Quick hint). Deliberately NOT hook-gated LOCK rows -- the user should still be able to land
// on a locked action to read why it is unavailable, so only the genuinely non-interactive row types
// are skipped.
static int shell_row_is_info(const ShellItem* item) {
  return item && (item->type == SHELL_ROW_DISABLED || item->type == SHELL_ROW_NUMERIC_PLACEHOLDER);
}

// Count selectable (non-info) rows in the current menu.
static uint32_t shell_selectable_count() {
  const ShellMenu* menu = shell_menu(g_current_menu);
  if (!menu) return 0u;
  uint32_t n = 0u;
  for (uint32_t i = 0; i < menu->item_count; ++i) {
    if (!shell_row_is_info(&menu->items[i])) ++n;
  }
  return n;
}

// Step the cursor one row in dir (>=0 next, <0 prev) with wrap, skipping pure-info rows so the
// cursor never parks on a non-interactive line. If the page has NO selectable rows (e.g. the
// all-info Controls page or the empty-Quick hint), fall back to a plain single step so the page is
// still scrollable to read every row.
static uint32_t next_selectable_index(uint32_t from, int dir) {
  const ShellMenu* menu = shell_menu(g_current_menu);
  const uint32_t count = shell_item_count();
  if (!menu || count == 0u) return 0u;
  const uint32_t plain = (dir < 0) ? ((from + count - 1u) % count) : ((from + 1u) % count);
  if (shell_selectable_count() == 0u) return plain;  // all-info page: plain scroll
  uint32_t i = from;
  for (uint32_t steps = 0; steps < count; ++steps) {
    i = (dir < 0) ? ((i == 0u) ? count - 1u : i - 1u) : ((i + 1u) % count);
    if (!shell_row_is_info(&menu->items[i])) return i;
  }
  return plain;  // unreachable when selectable_count > 0, but safe
}

extern "C" void gtav_native_bridge_next(void) {
  const uint32_t count = shell_item_count();
  if (!count) return;
  clamp_current_selection();
  g_selected_by_menu[g_current_menu] = next_selectable_index(g_snapshot.selected_index, 1);
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell next item=%s", g_snapshot.selected_label);
}

extern "C" void gtav_native_bridge_prev(void) {
  const uint32_t count = shell_item_count();
  if (!count) return;
  clamp_current_selection();
  g_selected_by_menu[g_current_menu] = next_selectable_index(g_snapshot.selected_index, -1);
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell prev item=%s", g_snapshot.selected_label);
}

// Page the cursor by one visible window (kShellVisibleRows). Clamps at both ends with NO
// wrap (deliberately different from next/prev) so a single page lands predictably at the
// list edge. ensure_selection_visible (via refresh_snapshot) snaps the scroll window to the
// multi-row jump in one shot -- no per-row scroll loop needed.
extern "C" void gtav_native_bridge_page(int dir) {
  const uint32_t count = shell_item_count();
  if (!count) return;
  clamp_current_selection();
  uint32_t sel = g_snapshot.selected_index;
  const uint32_t step = kShellVisibleRows;
  if (dir < 0) {
    sel = (sel > step) ? sel - step : 0u;
  } else {
    sel = (sel + step < count) ? sel + step : count - 1u;
  }
  g_selected_by_menu[g_current_menu] = sel;
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell page dir=%d item=%s", dir,
                     g_snapshot.selected_label);
}
extern "C" void gtav_native_bridge_page_prev(void) {
  gtav_native_bridge_page(-1);
}
extern "C" void gtav_native_bridge_page_next(void) {
  gtav_native_bridge_page(1);
}

// First (dir>=0, scanning down from row 0) or last (dir<0, scanning up from the end) selectable
// row of the current page, skipping heading/info rows the way next/prev do. An all-info page (the
// Controls page, an empty hint) has none, so it falls back to the plain first / last row.
static uint32_t edge_selectable_index(int dir) {
  const ShellMenu* menu = shell_menu(g_current_menu);
  const uint32_t count = shell_item_count();
  if (!menu || count == 0u) return 0u;
  for (uint32_t k = 0; k < count; ++k) {
    const uint32_t i = (dir < 0) ? count - 1u - k : k;
    if (!shell_row_is_info(&menu->items[i])) return i;
  }
  return (dir < 0) ? count - 1u : 0u;
}

// Jump the cursor to the first / last selectable row of the page (L1 / R1 while the menu is open,
// and the mailbox home / end). Pairs with paging for the big dynamic lists.
extern "C" void gtav_native_bridge_home(void) {
  const uint32_t count = shell_item_count();
  if (!count) return;
  g_selected_by_menu[g_current_menu] = edge_selectable_index(1);
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell home item=%s", g_snapshot.selected_label);
}
extern "C" void gtav_native_bridge_end(void) {
  const uint32_t count = shell_item_count();
  if (!count) return;
  g_selected_by_menu[g_current_menu] = edge_selectable_index(-1);
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell end item=%s", g_snapshot.selected_label);
}

// First alphabetic character of a label (lowercased), skipping a leading "* " favorite marker.
// Returns 0 if the label has no letter. Used by the letter-seek to find first-letter boundaries.
static char label_initial(const char* s) {
  if (!s) return 0;
  s = localized(s);
  if (s[0] == '*' && s[1] == ' ') s += 2;
  for (; *s; ++s) {
    const char c = *s;
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    if (c >= 'a' && c <= 'z') return c;
  }
  return 0;
}

// Seek the cursor to the next (dir>=0) / previous (dir<0) first-letter boundary (mailbox
// "letter_next" / "letter_prev"; no controller button is bound to it). On a
// sorted catalog this turns a 1000-row scroll into a handful of presses; on an unsorted list it
// still steps to the next row whose initial differs (harmless). Pure cursor math over the
// in-memory labels -- no native calls.
extern "C" void gtav_native_bridge_letter_jump(int dir) {
  const ShellMenu* menu = shell_menu(g_current_menu);
  const uint32_t count = shell_item_count();
  if (!menu || count < 2u) return;
  clamp_current_selection();
  const uint32_t cur = g_snapshot.selected_index;
  const char from = label_initial(menu->items[cur].label);
  uint32_t i = cur;
  for (uint32_t steps = 0; steps < count; ++steps) {
    i = (dir < 0) ? ((i == 0u) ? count - 1u : i - 1u) : (i + 1u) % count;
    if (shell_row_is_info(&menu->items[i])) continue;
    const char c = label_initial(menu->items[i].label);
    if (c && c != from) {
      // A backward seek first hits the LAST row of the previous letter group; walk back to that
      // group's FIRST row so repeated L3 presses move group-by-group, mirroring forward R3.
      if (dir < 0) {
        while (i > 0u && !shell_row_is_info(&menu->items[i - 1u]) &&
               label_initial(menu->items[i - 1u].label) == c)
          --i;
      }
      g_selected_by_menu[g_current_menu] = i;
      break;
    }
  }
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell letter dir=%d item=%s", dir,
                     g_snapshot.selected_label);
}

// Touchpad flick / mailbox paging: page within the list, but when already at the list edge
// AND this is a child screen with sibling submenus, roll laterally into the previous/next sibling
// instead -- the console "page to the edge, then flip to the next tab" idiom. Long lists page
// first; short leaf screens (already at both edges) flip on the first press. Keeps the parent on
// the menu stack (just swaps g_current_menu), so the breadcrumb + Back stay correct.
extern "C" void gtav_native_bridge_page_or_sibling(int dir) {
  const uint32_t count = shell_item_count();
  if (!count) return;
  clamp_current_selection();
  const uint32_t sel = g_snapshot.selected_index;
  const int at_edge = (dir < 0) ? (sel == 0u) : (sel + 1u >= count);
  if (!at_edge || g_menu_depth == 0u) {
    gtav_native_bridge_page(dir);
    return;
  }
  const ShellMenu* parent = shell_menu(g_menu_stack[g_menu_depth - 1u]);
  if (!parent) {
    gtav_native_bridge_page(dir);
    return;
  }
  uint32_t sibs[64];
  uint32_t nsib = 0u, cur_at = 0u;
  int found = 0;
  for (uint32_t i = 0; i < parent->item_count && nsib < 64u; ++i) {
    const ShellItem* it = &parent->items[i];
    if (it->type != SHELL_ROW_SUBMENU || it->submenu >= SHELL_MENU_COUNT) continue;
    if (it->submenu == g_current_menu) {
      cur_at = nsib;
      found = 1;
    }
    sibs[nsib++] = it->submenu;
  }
  if (!found || nsib < 2u) {
    gtav_native_bridge_page(dir);  // no siblings to roll across; stays put at the edge
    return;
  }
  const uint32_t target = (dir < 0) ? (cur_at + nsib - 1u) % nsib : (cur_at + 1u) % nsib;
  g_current_menu = sibs[target];
  sync_ped_picker(g_current_menu);
  clamp_current_selection();  // sticky cursor restores the row last focused in the sibling
  g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell sibling dir=%d menu=%s", dir,
                     shell_menu(g_current_menu)->label);
}

// Pin/unpin the selected row to the global Quick menu, or toggle a browser favorite on a spawn/skin
// row. Bound to R3 (the right-stick click) -- a dedicated gesture, separate from the D-pad value
// adjust. The browser-favorite branch is checked FIRST because spawn rows are ACTION rows; the
// Quick pin handles every other action/toggle row. Runs regardless of the row's unavailable
// (hook-gated) state, so Quick / favorites can be curated before the game-thread hook is live. The
// whole profile is saved immediately so pins and favorites survive a restart.
extern "C" void gtav_native_bridge_pin_selected(void) {
  const ShellItem* item = selected_item();
  if (!item) return;
  if (item->param != 0u) {
    if (item->action == GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE) {
      hashlist_toggle(g_fav_vehicles, GTAV_FAVORITE_VEHICLES_MAX, item->param);
      rebuild_spawner_items();
      clamp_current_selection();
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
      gtav_features_profile_save_default();  // persist immediately so favorites survive a restart
#endif
      republish_snapshot();
      return;
    }
    if (item->action == GTAV_NATIVE_SHELL_ACTION_SPAWN_PED ||
        item->action == GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL ||
        item->action == GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD) {
      hashlist_toggle(g_fav_peds, GTAV_FAVORITE_PEDS_MAX, item->param);
      rebuild_ped_pickers();
      clamp_current_selection();
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
      gtav_features_profile_save_default();  // persist immediately so favorites survive a restart
#endif
      republish_snapshot();
      return;
    }
  }
  if ((item->type == SHELL_ROW_ACTION || item->type == SHELL_ROW_TOGGLE) &&
      item->action != GTAV_NATIVE_SHELL_ACTION_NONE) {
    const int pinned = quick_toggle(item->action, item->param);
    build_quick_items();
    clamp_current_selection();
#if GTAV_MENU_ENABLE_NATIVE_FEATURES
    gtav_features_profile_save_default();  // persist immediately so pins survive a restart
#endif
    gtav_native_bridge_push_toast(pinned ? "Pinned to Quick" : "Unpinned from Quick",
                                  GTAV_FEATURE_RESULT_OK);
    republish_snapshot();
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell quick %s item=%s",
                       pinned ? "pin" : "unpin", g_snapshot.selected_label);
  }
}

// D-pad Left/Right on the selected row. SHELL_ROW_LIST rows cycle values and
// return their action with the direction encoded in the action param (2 =
// prev/left, 1 = next/right) WITHOUT moving the cursor. TOGGLE rows: Left sets OFF and Right sets
// ON (the row action is returned, with the row's own param, only when the state has to flip). On
// action and submenu rows D-pad Left is a controller-friendly Back/Hide fallback for builds where
// Circle/Back is unavailable through the pad path. Pin/favorite is no longer here -- it has its
// own R3 gesture (gtav_native_bridge_pin_selected).
extern "C" uint32_t gtav_native_bridge_adjust(int dir) {
  const ShellItem* item = selected_item();
  if (!item) {
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }
  // Theme Editor channel: step the custom-theme colour directly (the row's param picks the
  // channel), ahead of the favorite/pin/generic-cycle paths. Pure render state. NOT saved per
  // step (a held ramp auto-repeats ~15x/s -- saving each would thrash profile.cfg); the palette
  // is persisted once on leaving the editor (see gtav_native_bridge_back_action).
  if (item->action == GTAV_NATIVE_SHELL_ACTION_CYCLE_CUSTOM_COLOR) {
    gtav_native_bridge_adjust_custom_color(item->param, dir);
    g_value_flash_tick = g_last_worker_tick;  // motion feedback: flash the channel value
    republish_snapshot();
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }
  if (item->type == SHELL_ROW_TOGGLE) {
    g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
    if (shell_item_is_unavailable(item)) {
      republish_snapshot();
      emit_unavailable_item(item);
      return GTAV_NATIVE_SHELL_ACTION_NONE;
    }
    const int want_on = dir >= 0;
    if (shell_toggle_is_on(item) == want_on) {  // already there: nothing to dispatch
      republish_snapshot();
      return GTAV_NATIVE_SHELL_ACTION_NONE;
    }
    g_value_flash_tick = g_last_worker_tick;  // motion feedback: flash the flipped value
    g_last_action_param = item->param;
    if (item->action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_TELEMETRY) {  // as Cross does
      g_snapshot.telemetry_enabled = !g_snapshot.telemetry_enabled;
      gtav_log_set_level(g_snapshot.telemetry_enabled ? GTAV_LOG_DEBUG : GTAV_LOG_INFO);
    }
    g_snapshot.last_action = item->action;
    republish_snapshot();
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell toggle item=%s set=%s",
                       g_snapshot.selected_label, want_on ? "on" : "off");
    return item->action;
  }
  if (item->type != SHELL_ROW_LIST || shell_item_is_unavailable(item)) {
    if (dir < 0) return gtav_native_bridge_back_action();
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }
  g_value_flash_tick = g_last_worker_tick;  // motion feedback: flash the value on a cycler step
  // A browser "Category" selector is handled entirely here: stepping it immediately re-filters
  // the rows below (it is not staged/applied via the feature layer like weather/time) and puts the
  // cursor of every browser it drives back on the selector row, so the user can keep flicking
  // through values while the list below changes.
  if (const BrowserFilter* f = browser_filter(item->action)) {
    uint32_t v = *f->index % f->count;
    for (uint32_t tries = 0; tries < f->count; ++tries) {
      v = (dir < 0) ? (v + f->count - 1u) % f->count : (v + 1u) % f->count;
      if (!f->skip || !f->skip(v)) break;
    }
    *f->index = v;
    f->rebuild();
    for (uint32_t m : f->menus) {
      if (m == SHELL_MENU_NONE) continue;
      g_selected_by_menu[m] = 0;
      g_scroll_by_menu[m] = 0;
    }
    clamp_current_selection();
    g_last_action_param = (dir < 0) ? 2u : 1u;
    g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
    republish_snapshot();
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell %s=%s rows=%u", f->log_name,
                       f->names[v], shell_menu(g_current_menu)->item_count);
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }
  // A Left/Right step on a pick-then-apply row starts (or continues) a staged pick: remember the
  // value it started from, so the row reads pending until Cross applies or the user steps back.
  if (gtav_native_bridge_list_kind(item->action) == GTAV_LIST_KIND_CHOICE) {
    ShellListValue* slot = list_value_slot(item->action);
    if (slot) {
      if (!slot->staging) {
        slot->staging = 1;
        slot->steps = 0;
        snprintf(slot->applied, sizeof(slot->applied), "%s", slot->value);
      }
      slot->steps += (dir < 0) ? -1 : 1;
      g_staged_action = item->action;
      g_staged_menu = g_current_menu;
      g_staged_index = g_snapshot.selected_index;
    }
  }
  g_last_action_param = (dir < 0) ? 2u : 1u;
  g_snapshot.last_action = item->action;
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell adjust item=%s dir=%d",
                     g_snapshot.selected_label, dir);
  return item->action;
}

extern "C" uint32_t gtav_native_bridge_left(void) {
  return gtav_native_bridge_adjust(-1);
}
extern "C" uint32_t gtav_native_bridge_right(void) {
  return gtav_native_bridge_adjust(1);
}

extern "C" int gtav_native_bridge_selected_is_cycler(void) {
  const ShellItem* item = selected_item();
  return (item && item->type == SHELL_ROW_LIST) ? 1 : 0;
}

extern "C" int gtav_native_bridge_selected_is_toggle(void) {
  const ShellItem* item = selected_item();
  return (item && item->type == SHELL_ROW_TOGGLE) ? 1 : 0;
}

extern "C" uint32_t gtav_native_bridge_current_menu(void) {
  return g_current_menu;
}

extern "C" uint32_t gtav_native_bridge_selected_action(void) {
  const ShellItem* item = selected_item();
  return item ? item->action : (uint32_t)GTAV_NATIVE_SHELL_ACTION_NONE;
}

extern "C" uint32_t gtav_native_bridge_activate(void) {
  const ShellItem* item = selected_item();
  uint32_t action = GTAV_NATIVE_SHELL_ACTION_NONE;
  g_activate_flash_tick = g_last_worker_tick;  // motion feedback: flash the selected row on Cross

  if (item && item->type == SHELL_ROW_SUBMENU && item->submenu != SHELL_MENU_NONE &&
      item->submenu < SHELL_MENU_COUNT) {
    if (g_menu_depth < kShellMaxMenuDepth) {
      g_menu_stack[g_menu_depth++] = g_current_menu;
    }
    g_current_menu = item->submenu;
    if (menu_is_custom_pack(g_current_menu)) build_custom_pack_items();
    sync_ped_picker(g_current_menu);
    // Sticky cursor: keep the row last focused in this submenu instead of snapping to row 0, so
    // toggling something deep in a long list and re-entering lands where you left. clamp +
    // ensure_selection_visible (inside clamp_current_selection) re-window a remembered index and
    // bound it if a dynamic browser rebuilt smaller. The filter cyclers still reset on rebuild.
    clamp_current_selection();
    // A page that opens on a heading (a Custom Packs folder starts with its first pack's id) puts
    // the cursor on its first selectable row, as D-pad navigation would.
    if (shell_row_is_info(selected_item()) && shell_selectable_count() > 0u) {
      g_selected_by_menu[g_current_menu] = edge_selectable_index(1);
      clamp_current_selection();
    }
    g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
    republish_snapshot();
    gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell submenu=%s item=%s",
                       shell_menu(g_current_menu)->label, g_snapshot.selected_label);
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }

  if (shell_item_is_unavailable(item)) {
    g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
    republish_snapshot();
    emit_unavailable_item(item);
    return GTAV_NATIVE_SHELL_ACTION_NONE;
  }

  // Cross on a list row: a SETTING row already applied on Left/Right, so Cross does nothing (no
  // dispatch, no toast). A SETTING_APPLY row dispatches Cross (the feature applies the shown value,
  // which may not be what the game has yet); it never stages, so there is nothing to clear. A
  // CHOICE row applies its staged value; the dispatch's push then records it as the applied value,
  // which clears the pending mark.
  if (item && item->type == SHELL_ROW_LIST) {
    const uint32_t kind = gtav_native_bridge_list_kind(item->action);
    if (kind != GTAV_LIST_KIND_CHOICE && kind != GTAV_LIST_KIND_SETTING_APPLY) {
      g_snapshot.last_action = GTAV_NATIVE_SHELL_ACTION_NONE;
      republish_snapshot();
      return GTAV_NATIVE_SHELL_ACTION_NONE;
    }
    ShellListValue* slot = list_value_slot(item->action);
    if (slot) {
      slot->staging = 0;
      slot->steps = 0;
    }
    if (item->action == g_staged_action) g_staged_action = GTAV_NATIVE_SHELL_ACTION_NONE;
  }

  if (item) {
    action = item->action;
    g_last_action_param = item->param;
    // Record the model in the browser "Recents" list. This is past the unavailable gate, so it
    // only fires when the spawn/skin action is actually being dispatched (hook live). Recents
    // ride along to disk at the next profile save (favoriting, Save Profile) -- not auto-saved
    // per spawn to avoid file churn.
    if (action == GTAV_NATIVE_SHELL_ACTION_SPAWN_VEHICLE) {
      recents_push(g_recent_vehicles, GTAV_RECENT_VEHICLES_MAX, item->param);
    } else if (action == GTAV_NATIVE_SHELL_ACTION_SPAWN_PED ||
               action == GTAV_NATIVE_SHELL_ACTION_SET_PLAYER_MODEL ||
               action == GTAV_NATIVE_SHELL_ACTION_SPAWN_BODYGUARD) {
      recents_push(g_recent_peds, GTAV_RECENT_PEDS_MAX, item->param);
    }
  }
  if (action == GTAV_NATIVE_SHELL_ACTION_TOGGLE_TELEMETRY) {
    g_snapshot.telemetry_enabled = !g_snapshot.telemetry_enabled;
    gtav_log_set_level(g_snapshot.telemetry_enabled ? GTAV_LOG_DEBUG : GTAV_LOG_INFO);
  }
  g_snapshot.last_action = action;
  republish_snapshot();
  gtav_status_eventf(GTAV_MENU_EVENT_NATIVE_SHELL, "shell activate item=%s action=%s",
                     g_snapshot.selected_label, gtav_native_bridge_action_name(action));
  return action;
}
