#include "../bt_spy.h"
#include "../bt_spy_custom_event.h"
#include "../views/bt_spy_view_scan.h"
#include "bt_spy_scene.h"

#include <gui/modules/submenu.h>
#include <gui/modules/text_box.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// ─────────────────────────────────────────────────────────────────────────────
// SharkOS-over-WiFi scene.
//
// Drives the modified Marauder firmware on the attached WiFi dev board: it sends
// "sharktooth -c" to make the board join SharkOS's hidden AP and open a TCP
// bridge, then forwards SharkOS command strings ("ble.scan.start",
// "ble.emulate.start {json}", ...) over the same UART. Every line the board
// streams back (SharkOS JSON responses + bridge status) is shown in a scrolling
// console.
//
// "ble.scan.start" batches ("{"Devices":[...]}") are additionally parsed into
// app->sharkos_scan[] as they arrive (see bt_spy_sharkos_parse_devices). After
// stopping the scan, the buffered hits are shown in a checklist (reusing
// BtSpyScanView from the Scan & Emulate flow); whatever the user checks off
// gets merged into /ext/bt_spy/devices.txt (bt_spy_save_devices_txt), with
// unnamed devices backfilled from the OUI vendor database.
//
// "BLE Emulate start" then reads that same devices.txt (via
// bt_spy_load_devices_txt) and lets the user pick which saved device to
// impersonate, building the "ble.emulate.start {...}" command from it.
// ─────────────────────────────────────────────────────────────────────────────

// Console cap so the buffer can't grow without bound.
#define SHARKOS_CONSOLE_MAX 2048

typedef enum {
    SharkosStateMenu = 0,
    SharkosStateConsole,
    SharkosStateScanResults, // checklist of buffered scan hits -> save to devices.txt
    SharkosStateEmulatePick, // pick a saved device (devices.txt) to emulate
} SharkosState;

typedef enum {
    SharkosItemScanStart = 0,
    SharkosItemScanStop,
    SharkosItemScanResults,
    SharkosItemEmulateStart,
    SharkosItemEmulateStop,
    SharkosItemConsole,
    SharkosItemDisconnect,
} SharkosItem;

// UI-owned copy of the console text that the TextBox points at. Only the UI
// thread (scene on_event) mutates it, so the pointer handed to the TextBox
// never moves underneath a redraw.
static FuriString* s_display = NULL;

// ── Tiny JSON scraping for SharkOS's fixed ble.scan response shape ──────────
// {"Devices":[{"name":"...","addr":"aa:bb:cc:dd:ee:ff","rssi":-70,"manuf":"..."}]}
// Not a general parser — just enough to pull the 3 fields we care about out
// of a single flat device object.

static bool json_find_str(const char* obj, const char* key, char* out, size_t out_size) {
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char* p = strstr(obj, pat);
    if(!p) return false;
    p += strlen(pat);
    size_t n = 0;
    while(*p && *p != '"' && n < out_size - 1) out[n++] = *p++;
    out[n] = '\0';
    return true;
}

static bool json_find_int(const char* obj, const char* key, int* out) {
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char* p = strstr(obj, pat);
    if(!p) return false;
    p += strlen(pat);
    char* end;
    long v = strtol(p, &end, 10);
    if(end == p) return false;
    *out = (int)v;
    return true;
}

// Parses a "Devices" batch line into app->sharkos_scan[] (deduped by MAC).
// Returns false if `line` isn't such a batch at all (caller should fall back
// to showing it as raw console text). SharkOS's "(no name)" placeholder is
// treated as no name, so the OUI lookup can fill it in at save time.
static bool bt_spy_sharkos_parse_devices(
    BtSpyApp* app, const char* line, uint32_t* out_new, uint32_t* out_total) {
    const char* tag = "\"Devices\":[";
    const char* arr = strstr(line, tag);
    if(!arr) return false;
    const char* p = arr + strlen(tag);

    uint32_t added = 0;
    for(;;) {
        const char* obj_start = strchr(p, '{');
        const char* arr_end   = strchr(p, ']');
        if(!obj_start || (arr_end && arr_end < obj_start)) break;
        const char* obj_end = strchr(obj_start, '}');
        if(!obj_end) break;

        size_t obj_len = (size_t)(obj_end - obj_start + 1);
        char   obj[192];
        if(obj_len >= sizeof(obj)) obj_len = sizeof(obj) - 1;
        memcpy(obj, obj_start, obj_len);
        obj[obj_len] = '\0';

        char name[BT_SPY_MAX_SCAN_NAME + 1] = {0};
        char addr[24]                       = {0};
        int  rssi                           = 0;
        json_find_str(obj, "name", name, sizeof(name));
        json_find_str(obj, "addr", addr, sizeof(addr));
        json_find_int(obj, "rssi", &rssi);
        if(strcmp(name, "(no name)") == 0) name[0] = '\0';

        BtSpyDevice dev = {0};
        if(bt_spy_parse_mac_str(addr, dev.mac)) {
            dev.addr_type    = 1;
            dev.rssi         = (int8_t)(rssi < -128 ? -128 : rssi > 127 ? 127 : rssi);
            dev.last_seen_ms = furi_get_tick();
            strncpy(dev.name, name, BT_SPY_MAX_SCAN_NAME);

            furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
            if(bt_spy_devices_add_or_update(
                   app->sharkos_scan, &app->sharkos_scan_count, BT_SPY_MAX_DEVICES, &dev))
                added++;
            furi_mutex_release(app->devices_mutex);
        }

        p = obj_end + 1;
    }

    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    if(out_total) *out_total = app->sharkos_scan_count;
    furi_mutex_release(app->devices_mutex);
    if(out_new) *out_new = added;
    return true;
}

// ── Worker-thread callback: a line arrived from the board over UART ──────────
static void bt_spy_sharkos_line_rx(const char* line, void* ctx) {
    BtSpyApp* app = ctx;

    uint32_t new_found = 0, total = 0;
    bool     is_batch = bt_spy_sharkos_parse_devices(app, line, &new_found, &total);

    furi_mutex_acquire(app->sharkos_mutex, FuriWaitForever);
    if(is_batch) {
        // Summarize instead of dumping the raw (often ~1-2KB) JSON batch.
        char summary[64];
        snprintf(
            summary, sizeof(summary), "[scan] +%lu new (buffer: %lu)\n",
            (unsigned long)new_found, (unsigned long)total);
        furi_string_cat_str(app->sharkos_console, summary);
    } else {
        furi_string_cat_str(app->sharkos_console, line);
        furi_string_cat_str(app->sharkos_console, "\n");
    }
    // Trim from the front if we exceed the cap.
    size_t len = furi_string_size(app->sharkos_console);
    if(len > SHARKOS_CONSOLE_MAX) {
        furi_string_right(app->sharkos_console, len - SHARKOS_CONSOLE_MAX);
    }
    if(strstr(line, "sharktooth:connected") != NULL) {
        app->sharkos_connected = true;
    }
    furi_mutex_release(app->sharkos_mutex);

    view_dispatcher_send_custom_event(app->view_dispatcher, BtSpyCustomEventSharkosRx);
}

static void bt_spy_sharkos_submenu_cb(void* context, uint32_t index) {
    BtSpyApp* app = context;
    switch(index) {
    case SharkosItemScanStart:
        view_dispatcher_send_custom_event(
            app->view_dispatcher, BtSpyCustomEventSharkosScanStart);
        break;
    case SharkosItemScanStop:
        view_dispatcher_send_custom_event(
            app->view_dispatcher, BtSpyCustomEventSharkosScanStop);
        break;
    case SharkosItemScanResults:
        view_dispatcher_send_custom_event(
            app->view_dispatcher, BtSpyCustomEventSharkosScanResults);
        break;
    case SharkosItemEmulateStart:
        view_dispatcher_send_custom_event(
            app->view_dispatcher, BtSpyCustomEventSharkosEmulateStart);
        break;
    case SharkosItemEmulateStop:
        view_dispatcher_send_custom_event(
            app->view_dispatcher, BtSpyCustomEventSharkosEmulateStop);
        break;
    case SharkosItemConsole:
        view_dispatcher_send_custom_event(app->view_dispatcher, BtSpyCustomEventSharkosConsole);
        break;
    case SharkosItemDisconnect:
        view_dispatcher_send_custom_event(
            app->view_dispatcher, BtSpyCustomEventSharkosDisconnect);
        break;
    }
}

// Refresh the TextBox from the shared console buffer (UI thread only).
static void bt_spy_sharkos_refresh_console(BtSpyApp* app) {
    furi_mutex_acquire(app->sharkos_mutex, FuriWaitForever);
    furi_string_set(s_display, app->sharkos_console);
    furi_mutex_release(app->sharkos_mutex);
    text_box_set_text(app->text_box, furi_string_get_cstr(s_display));
}

// Switch to the scrolling console view.
static void bt_spy_sharkos_show_console(BtSpyApp* app) {
    scene_manager_set_scene_state(app->scene_manager, BtSpySceneSharkos, SharkosStateConsole);
    bt_spy_sharkos_refresh_console(app);
    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewSharkosConsole);
}

// Show the buffered scan hits as a checklist; checked items get saved to
// devices.txt via BtSpyCustomEventScanSaveChecked ([Right] in that view).
static void bt_spy_sharkos_show_scan_results(BtSpyApp* app) {
    bt_spy_view_scan_reset(app->scan_view, true);
    bt_spy_view_scan_set_checklist(app->scan_view, true);
    bt_spy_view_scan_set_labels(
        app->scan_view, "Scan", "No devices found yet - start a scan first.", NULL);

    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    bt_spy_view_scan_update(app->scan_view, app->sharkos_scan, app->sharkos_scan_count);
    furi_mutex_release(app->devices_mutex);

    scene_manager_set_scene_state(
        app->scene_manager, BtSpySceneSharkos, SharkosStateScanResults);
    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewScan);
}

// Save whatever's checked in the scan-results view into devices.txt.
static void bt_spy_sharkos_save_checked(BtSpyApp* app) {
    bool checked[BT_SPY_MAX_DEVICES] = {0};
    bt_spy_view_scan_get_checked(app->scan_view, checked, BT_SPY_MAX_DEVICES);

    BtSpyDevice to_save[BT_SPY_MAX_DEVICES];
    uint32_t    to_save_count = 0;

    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    for(uint32_t i = 0; i < app->sharkos_scan_count && i < BT_SPY_MAX_DEVICES; i++) {
        if(checked[i]) to_save[to_save_count++] = app->sharkos_scan[i];
    }
    furi_mutex_release(app->devices_mutex);

    char msg[64];
    if(to_save_count == 0) {
        snprintf(msg, sizeof(msg), "Nothing checked - nothing saved.\n");
    } else {
        uint32_t added = bt_spy_save_devices_txt(app, to_save, to_save_count);
        snprintf(
            msg, sizeof(msg), "Saved %lu new device(s) to devices.txt\n", (unsigned long)added);
    }

    furi_mutex_acquire(app->sharkos_mutex, FuriWaitForever);
    furi_string_cat_str(app->sharkos_console, msg);
    furi_mutex_release(app->sharkos_mutex);

    bt_spy_sharkos_show_console(app);
}

// Show saved devices (devices.txt) so the user can pick one to emulate.
static void bt_spy_sharkos_show_emulate_pick(BtSpyApp* app) {
    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    app->device_count = 0;
    memset(app->devices, 0, sizeof(app->devices));
    furi_mutex_release(app->devices_mutex);
    bt_spy_load_devices_txt(app);

    bt_spy_view_scan_reset(app->scan_view, true);
    bt_spy_view_scan_set_labels(
        app->scan_view, "Emulate", "No saved devices - scan+save, or edit devices.txt.",
        "[OK] Use  [Back] Cancel");

    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    bt_spy_view_scan_update(app->scan_view, app->devices, app->device_count);
    furi_mutex_release(app->devices_mutex);

    scene_manager_set_scene_state(
        app->scene_manager, BtSpySceneSharkos, SharkosStateEmulatePick);
    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewScan);
}

// Drop characters that would break the hand-built JSON command string.
static void json_sanitize(char* s) {
    for(; *s; s++) {
        if(*s == '"' || *s == '\\') *s = '\'';
    }
}

// Build "ble.emulate.start {...}" from the device picked in app->devices and
// send it, then switch to the console to watch the response.
static void bt_spy_sharkos_start_emulate_selected(BtSpyApp* app) {
    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    BtSpyDevice dev = app->selected_idx < app->device_count
                          ? app->devices[app->selected_idx]
                          : (BtSpyDevice){0};
    furi_mutex_release(app->devices_mutex);

    json_sanitize(dev.name);

    char mac_str[18];
    snprintf(
        mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X", dev.mac[5], dev.mac[4],
        dev.mac[3], dev.mac[2], dev.mac[1], dev.mac[0]);

    char cmd[160];
    snprintf(
        cmd, sizeof(cmd), "ble.emulate.start {\"name\":\"%s\",\"mac\":\"%s\",\"spoof_mac\":true}",
        dev.name[0] ? dev.name : mac_str, mac_str);

    if(app->marauder) marauder_uart_send_line(app->marauder, cmd);
    bt_spy_sharkos_show_console(app);
}

static void bt_spy_sharkos_build_menu(BtSpyApp* app) {
    submenu_reset(app->submenu);
    submenu_set_header(app->submenu, "SharkOS (WiFi)");
    submenu_add_item(
        app->submenu, "BLE Scan start", SharkosItemScanStart, bt_spy_sharkos_submenu_cb, app);
    submenu_add_item(
        app->submenu, "BLE Scan stop", SharkosItemScanStop, bt_spy_sharkos_submenu_cb, app);
    submenu_add_item(
        app->submenu, "Scan Results", SharkosItemScanResults, bt_spy_sharkos_submenu_cb, app);
    submenu_add_item(
        app->submenu, "BLE Emulate start", SharkosItemEmulateStart, bt_spy_sharkos_submenu_cb, app);
    submenu_add_item(
        app->submenu, "BLE Emulate stop", SharkosItemEmulateStop, bt_spy_sharkos_submenu_cb, app);
    submenu_add_item(
        app->submenu, "Console", SharkosItemConsole, bt_spy_sharkos_submenu_cb, app);
    submenu_add_item(
        app->submenu, "Disconnect", SharkosItemDisconnect, bt_spy_sharkos_submenu_cb, app);
}

// ── Scene lifecycle ──────────────────────────────────────────────────────────

void bt_spy_scene_sharkos_on_enter(void* context) {
    BtSpyApp* app = context;

    s_display = furi_string_alloc();

    // Reset console + connection state
    furi_mutex_acquire(app->sharkos_mutex, FuriWaitForever);
    furi_string_reset(app->sharkos_console);
    furi_string_set_str(app->sharkos_console, "Connecting to SharkOS over WiFi...\n");
    furi_mutex_release(app->sharkos_mutex);
    app->sharkos_connected = false;

    // Bring up the UART bridge to the Marauder board.
    app->marauder = marauder_uart_alloc(NULL, bt_spy_sharkos_line_rx, app);
    if(app->marauder) {
        // Ask the board to join SharkOS's hidden AP and open the TCP bridge.
        marauder_uart_send_line(app->marauder, "sharktooth -c");
    } else {
        furi_mutex_acquire(app->sharkos_mutex, FuriWaitForever);
        furi_string_cat_str(app->sharkos_console, "ERROR: UART busy (port in use)\n");
        furi_mutex_release(app->sharkos_mutex);
    }

    text_box_reset(app->text_box);
    text_box_set_font(app->text_box, TextBoxFontText);
    text_box_set_focus(app->text_box, TextBoxFocusEnd);

    bt_spy_sharkos_build_menu(app);
    scene_manager_set_scene_state(app->scene_manager, BtSpySceneSharkos, SharkosStateMenu);
    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewMenu);
}

bool bt_spy_scene_sharkos_on_event(void* context, SceneManagerEvent event) {
    BtSpyApp* app = context;

    if(event.type == SceneManagerEventTypeBack) {
        // From the console, Back returns to the action menu instead of exiting.
        // (BtSpyViewScan's own Back handling for ScanResults/EmulatePick comes
        // through as BtSpyCustomEventScanBack below, not this branch.)
        uint32_t state =
            scene_manager_get_scene_state(app->scene_manager, BtSpySceneSharkos);
        if(state == SharkosStateConsole) {
            scene_manager_set_scene_state(
                app->scene_manager, BtSpySceneSharkos, SharkosStateMenu);
            view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewMenu);
            return true;
        }
        return false; // let the scene pop
    }

    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case BtSpyCustomEventSharkosScanStart:
            // Fresh scan: clear the buffered results, send the command, then
            // open the console so results stream in.
            furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
            app->sharkos_scan_count = 0;
            memset(app->sharkos_scan, 0, sizeof(app->sharkos_scan));
            furi_mutex_release(app->devices_mutex);
            if(app->marauder) marauder_uart_send_line(app->marauder, "ble.scan.start");
            bt_spy_sharkos_show_console(app);
            return true;

        case BtSpyCustomEventSharkosConsole:
            bt_spy_sharkos_show_console(app);
            return true;

        case BtSpyCustomEventSharkosScanStop:
            if(app->marauder) marauder_uart_send_line(app->marauder, "ble.scan.stop");
            bt_spy_sharkos_show_scan_results(app);
            return true;

        case BtSpyCustomEventSharkosScanResults:
            bt_spy_sharkos_show_scan_results(app);
            return true;

        case BtSpyCustomEventScanSaveChecked: {
            uint32_t state = scene_manager_get_scene_state(app->scene_manager, BtSpySceneSharkos);
            if(state == SharkosStateScanResults) bt_spy_sharkos_save_checked(app);
            return true;
        }

        case BtSpyCustomEventSharkosEmulateStart:
            bt_spy_sharkos_show_emulate_pick(app);
            return true;

        case BtSpyCustomEventScanDeviceSelected: {
            uint32_t state = scene_manager_get_scene_state(app->scene_manager, BtSpySceneSharkos);
            if(state == SharkosStateEmulatePick) bt_spy_sharkos_start_emulate_selected(app);
            return true;
        }

        case BtSpyCustomEventScanBack: {
            uint32_t state = scene_manager_get_scene_state(app->scene_manager, BtSpySceneSharkos);
            if(state == SharkosStateScanResults || state == SharkosStateEmulatePick) {
                scene_manager_set_scene_state(
                    app->scene_manager, BtSpySceneSharkos, SharkosStateMenu);
                view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewMenu);
            }
            return true;
        }

        case BtSpyCustomEventSharkosEmulateStop:
            if(app->marauder) marauder_uart_send_line(app->marauder, "ble.emulate.stop");
            return true;

        case BtSpyCustomEventSharkosDisconnect:
            if(app->marauder) marauder_uart_send_line(app->marauder, "sharktooth -x");
            scene_manager_previous_scene(app->scene_manager);
            return true;

        case BtSpyCustomEventSharkosRx:
            // Only refresh the visible console; the buffer is always updated.
            if(scene_manager_get_scene_state(app->scene_manager, BtSpySceneSharkos) ==
               SharkosStateConsole) {
                bt_spy_sharkos_refresh_console(app);
            }
            return true;
        }
    }
    return false;
}

void bt_spy_scene_sharkos_on_exit(void* context) {
    BtSpyApp* app = context;

    if(app->marauder) {
        // Best-effort: close the bridge on the board, then release the UART.
        marauder_uart_send_line(app->marauder, "sharktooth -x");
        marauder_uart_free(app->marauder);
        app->marauder = NULL;
    }
    app->sharkos_connected = false;

    text_box_reset(app->text_box);
    if(s_display) {
        furi_string_free(s_display);
        s_display = NULL;
    }
}
