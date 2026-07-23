#include "bt_spy.h"
#include "bt_spy_custom_event.h"
#include "mac_vendor.h"
#include "scenes/bt_spy_scene.h"
#include "views/bt_spy_view_scan.h"
#include "views/bt_spy_view_device.h"
#include "views/bt_spy_view_emulate.h"
#include "views/bt_spy_view_log.h"

#include <furi.h>
#include <gui/gui.h>
#include <gui/modules/submenu.h>
#include <gui/modules/dialog_ex.h>
#include <storage/storage.h>

// ─── MAC string parsing ───────────────────────────────────────────────────────

bool bt_spy_parse_mac_str(const char* str, uint8_t mac[6]) {
    unsigned int b[6];
    // Accepts both ':' and '-' separators, upper or lower case.
    if(sscanf(str, "%02x:%02x:%02x:%02x:%02x:%02x",
              &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6 ||
       sscanf(str, "%02x-%02x-%02x-%02x-%02x-%02x",
              &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6) {
        for(int i = 0; i < 6; i++) mac[5 - i] = (uint8_t)b[i];
        return true;
    }
    return false;
}

// ─── Device list dedup/merge ───────────────────────────────────────────────────

bool bt_spy_devices_add_or_update(
    BtSpyDevice* list, uint32_t* count, uint32_t max, const BtSpyDevice* dev) {
    static const uint8_t zero_mac[6] = {0};
    bool has_mac = memcmp(dev->mac, zero_mac, 6) != 0;

    for(uint32_t i = 0; i < *count; i++) {
        BtSpyDevice* existing = &list[i];
        bool mac_match  = has_mac && memcmp(existing->mac, dev->mac, 6) == 0;
        bool name_match = !has_mac && dev->name[0] && strcmp(existing->name, dev->name) == 0;

        if(mac_match || name_match) {
            existing->rssi         = dev->rssi;
            existing->last_seen_ms = dev->last_seen_ms;
            // Fill in a name if we previously had none and this sighting has one.
            if(!existing->name[0] && dev->name[0]) {
                strncpy(existing->name, dev->name, BT_SPY_MAX_SCAN_NAME);
                existing->name[BT_SPY_MAX_SCAN_NAME] = '\0';
            }
            return false;
        }
    }

    if(*count < max) {
        list[(*count)++] = *dev;
        return true;
    }
    return false;
}

// ─── devices.txt loader ───────────────────────────────────────────────────────
//
// File format: one device per line.  Lines starting with '#' are comments.
//   AA:BB:CC:DD:EE:FF
//   AA:BB:CC:DD:EE:FF  Optional name here
//
uint32_t bt_spy_load_devices_txt(BtSpyApp* app) {
    storage_simply_mkdir(app->storage, BT_SPY_SAVE_DIR);

    File* f = storage_file_alloc(app->storage);
    bool opened = storage_file_open(
        f, BT_SPY_DEV_TXT, FSAM_READ, FSOM_OPEN_EXISTING);
    if(!opened) {
        storage_file_free(f);
        return 0;
    }

    char buf[128];
    size_t buf_len = 0;
    uint32_t added = 0;

    for(;;) {
        char c;
        bool got = (storage_file_read(f, &c, 1) == 1);
        bool eol = (!got || c == '\n' || c == '\r');

        if(!eol && buf_len < sizeof(buf) - 1) {
            buf[buf_len++] = c;
            continue;
        }

        buf[buf_len] = '\0';

        if(buf_len > 0 && buf[0] != '#') {
            BtSpyDevice dev = {0};
            if(bt_spy_parse_mac_str(buf, dev.mac)) {
                dev.addr_type    = 1;
                dev.rssi         = -80;
                dev.last_seen_ms = furi_get_tick();

                // Optional name starts after the 17-char MAC + space
                if(buf_len > 18) {
                    strncpy(dev.name, buf + 18, BT_SPY_MAX_SCAN_NAME);
                    dev.name[BT_SPY_MAX_SCAN_NAME] = '\0';
                }

                furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
                if(bt_spy_devices_add_or_update(
                       app->devices, &app->device_count, BT_SPY_MAX_DEVICES, &dev))
                    added++;
                furi_mutex_release(app->devices_mutex);
            }
        }

        buf_len = 0;
        if(!got) break;
    }

    storage_file_close(f);
    storage_file_free(f);
    return added;
}

// ─── devices.txt saver ─────────────────────────────────────────────────────────
//
// Reloads the persisted list fresh from disk, merges `list` into it (deduped
// by MAC, name-only-blank entries backfilled via OUI lookup), and rewrites
// the whole file. Leaves the merged result in app->devices for the caller to
// display. Not thread-safe with itself — call only from the UI thread.
//
uint32_t bt_spy_save_devices_txt(BtSpyApp* app, const BtSpyDevice* list, uint32_t count) {
    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    app->device_count = 0;
    memset(app->devices, 0, sizeof(app->devices));
    furi_mutex_release(app->devices_mutex);
    bt_spy_load_devices_txt(app); // repopulates app->devices from disk

    uint32_t added = 0;
    for(uint32_t i = 0; i < count; i++) {
        BtSpyDevice dev = list[i];
        if(!dev.name[0]) {
            char vendor[BT_SPY_MAX_SCAN_NAME + 1];
            if(bt_spy_oui_lookup(app->storage, dev.mac, vendor, sizeof(vendor))) {
                strncpy(dev.name, vendor, BT_SPY_MAX_SCAN_NAME);
                dev.name[BT_SPY_MAX_SCAN_NAME] = '\0';
            }
        }

        furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
        bool is_new =
            bt_spy_devices_add_or_update(app->devices, &app->device_count, BT_SPY_MAX_DEVICES, &dev);
        furi_mutex_release(app->devices_mutex);
        if(is_new) added++;
    }

    storage_simply_mkdir(app->storage, BT_SPY_SAVE_DIR);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, BT_SPY_DEV_TXT, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
        for(uint32_t i = 0; i < app->device_count; i++) {
            const BtSpyDevice* d = &app->devices[i];
            char line[18 + BT_SPY_MAX_SCAN_NAME + 2];
            int n = snprintf(
                line, sizeof(line), "%02X:%02X:%02X:%02X:%02X:%02X",
                d->mac[5], d->mac[4], d->mac[3], d->mac[2], d->mac[1], d->mac[0]);
            if(d->name[0]) {
                n += snprintf(line + n, sizeof(line) - (size_t)n, " %s", d->name);
            }
            line[n++] = '\n';
            storage_file_write(f, line, (uint16_t)n);
        }
        furi_mutex_release(app->devices_mutex);
        storage_file_close(f);
    }
    storage_file_free(f);

    return added;
}

// ─── Log helpers ──────────────────────────────────────────────────────────────

void bt_spy_log_packet(BtSpyApp* app,
                        BtSpyPacketType type,
                        const uint8_t* src_mac,
                        const uint8_t* data,
                        uint8_t len) {
    furi_mutex_acquire(app->log_mutex, FuriWaitForever);

    BtSpyPacket* entry = &app->log[app->log_head % BT_SPY_MAX_LOG];
    entry->type        = type;
    memcpy(entry->src_mac, src_mac, 6);
    uint8_t copy       = len < sizeof(entry->data) ? len : (uint8_t)sizeof(entry->data);
    memcpy(entry->data, data, copy);
    entry->data_len    = copy;
    entry->timestamp_ms = furi_get_tick();

    app->log_head++;
    if(app->log_count < BT_SPY_MAX_LOG) app->log_count++;

    furi_mutex_release(app->log_mutex);
}

bool bt_spy_save_log(BtSpyApp* app) {
    storage_simply_mkdir(app->storage, BT_SPY_SAVE_DIR);

    File* f = storage_file_alloc(app->storage);
    bool ok = storage_file_open(f, BT_SPY_LOG_FILE, FSAM_WRITE, FSOM_CREATE_ALWAYS);
    if(ok) {
        furi_mutex_acquire(app->log_mutex, FuriWaitForever);
        uint32_t total = app->log_count < BT_SPY_MAX_LOG ? app->log_count : BT_SPY_MAX_LOG;
        for(uint32_t i = 0; i < total; i++) {
            uint32_t idx = (app->log_head + BT_SPY_MAX_LOG - total + i) % BT_SPY_MAX_LOG;
            const BtSpyPacket* p = &app->log[idx];

            // Human-readable line: TYPE  SRC_MAC  TIMESTAMP  HEX_DATA
            char line[160];
            int n = snprintf(
                line,
                sizeof(line),
                "%s %02X:%02X:%02X:%02X:%02X:%02X @%lums",
                p->type == BtSpyPacketTypeGatt ? "GATT" : "ADV ",
                p->src_mac[5], p->src_mac[4], p->src_mac[3],
                p->src_mac[2], p->src_mac[1], p->src_mac[0],
                (unsigned long)p->timestamp_ms);
            char* hp = line + n;
            *hp++ = ' ';
            for(uint8_t b = 0; b < p->data_len && hp < line + sizeof(line) - 3; b++) {
                hp += snprintf(hp, 3, "%02X", p->data[b]);
                *hp++ = ' ';
            }
            *hp++ = '\n';
            storage_file_write(f, line, (uint16_t)(hp - line));
        }
        furi_mutex_release(app->log_mutex);
        storage_file_close(f);
    }
    storage_file_free(f);
    return ok;
}

void bt_spy_clear_log(BtSpyApp* app) {
    furi_mutex_acquire(app->log_mutex, FuriWaitForever);
    app->log_count = 0;
    app->log_head  = 0;
    furi_mutex_release(app->log_mutex);
}

// ─── View dispatcher navigation callback ─────────────────────────────────────

static bool bt_spy_custom_event_callback(void* context, uint32_t event) {
    BtSpyApp* app = context;
    return scene_manager_handle_custom_event(app->scene_manager, event);
}

static bool bt_spy_back_event_callback(void* context) {
    BtSpyApp* app = context;
    return scene_manager_handle_back_event(app->scene_manager);
}

// ─── App alloc / free ─────────────────────────────────────────────────────────

static BtSpyApp* bt_spy_app_alloc(void) {
    BtSpyApp* app = malloc(sizeof(BtSpyApp));
    memset(app, 0, sizeof(BtSpyApp));

    app->devices_mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->log_mutex     = furi_mutex_alloc(FuriMutexTypeNormal);

    // System records
    app->gui     = furi_record_open(RECORD_GUI);
    app->bt      = furi_record_open(RECORD_BT);
    app->storage = furi_record_open(RECORD_STORAGE);

    // Scene + view dispatcher
    app->scene_manager  = scene_manager_alloc(&bt_spy_scene_handlers, app);
    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->view_dispatcher,
                                               bt_spy_custom_event_callback);
    view_dispatcher_set_navigation_event_callback(app->view_dispatcher,
                                                   bt_spy_back_event_callback);
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);

    // ── Built-in module views ──────────────────────────────────────────
    app->submenu = submenu_alloc();
    view_dispatcher_add_view(app->view_dispatcher, BtSpyViewMenu,
                              submenu_get_view(app->submenu));

    app->dialog = dialog_ex_alloc();
    view_dispatcher_add_view(app->view_dispatcher, BtSpyViewDialog,
                              dialog_ex_get_view(app->dialog));

    app->text_box = text_box_alloc();
    view_dispatcher_add_view(app->view_dispatcher, BtSpyViewSharkosConsole,
                              text_box_get_view(app->text_box));

    // SharkOS-over-WiFi console buffer
    app->sharkos_console = furi_string_alloc();
    app->sharkos_mutex   = furi_mutex_alloc(FuriMutexTypeNormal);

    // ── Custom views ───────────────────────────────────────────────────
    app->scan_view = bt_spy_view_scan_alloc(app);
    view_dispatcher_add_view(app->view_dispatcher, BtSpyViewScan,
                              bt_spy_view_scan_get_view(app->scan_view));

    app->device_view = bt_spy_view_device_alloc(app);
    view_dispatcher_add_view(app->view_dispatcher, BtSpyViewDeviceInfo,
                              bt_spy_view_device_get_view(app->device_view));

    app->emulate_view = bt_spy_view_emulate_alloc(app);
    view_dispatcher_add_view(app->view_dispatcher, BtSpyViewEmulate,
                              bt_spy_view_emulate_get_view(app->emulate_view));

    app->log_view = bt_spy_view_log_alloc(app);
    view_dispatcher_add_view(app->view_dispatcher, BtSpyViewLog,
                              bt_spy_view_log_get_view(app->log_view));

    return app;
}

static void bt_spy_app_free(BtSpyApp* app) {
    // Stop any active operations
    // Note: no furi_hal_bt_stop_scan — that API is internal-only in SDK 1.4.3
    if(app->emulating) {
        furi_hal_bt_extra_beacon_stop();
        if(app->gatt_event_handler) {
            ble_event_dispatcher_unregister_svc_handler(app->gatt_event_handler);
            app->gatt_event_handler = NULL;
        }
        bt_set_status_changed_callback(app->bt, NULL, NULL);
    }

    // Remove views
    view_dispatcher_remove_view(app->view_dispatcher, BtSpyViewMenu);
    view_dispatcher_remove_view(app->view_dispatcher, BtSpyViewDialog);
    view_dispatcher_remove_view(app->view_dispatcher, BtSpyViewSharkosConsole);
    view_dispatcher_remove_view(app->view_dispatcher, BtSpyViewScan);
    view_dispatcher_remove_view(app->view_dispatcher, BtSpyViewDeviceInfo);
    view_dispatcher_remove_view(app->view_dispatcher, BtSpyViewEmulate);
    view_dispatcher_remove_view(app->view_dispatcher, BtSpyViewLog);

    // Free custom views
    bt_spy_view_scan_free(app->scan_view);
    bt_spy_view_device_free(app->device_view);
    bt_spy_view_emulate_free(app->emulate_view);
    bt_spy_view_log_free(app->log_view);

    // Free module views
    submenu_free(app->submenu);
    dialog_ex_free(app->dialog);
    text_box_free(app->text_box);

    // Free SharkOS console buffer
    furi_string_free(app->sharkos_console);
    furi_mutex_free(app->sharkos_mutex);

    // Free scene and view dispatcher
    scene_manager_free(app->scene_manager);
    view_dispatcher_free(app->view_dispatcher);

    // Close system records
    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_BT);
    furi_record_close(RECORD_GUI);

    // Free mutexes
    furi_mutex_free(app->devices_mutex);
    furi_mutex_free(app->log_mutex);

    free(app);
}

// ─── Entry point ──────────────────────────────────────────────────────────────

int32_t bt_spy_app(void* p) {
    UNUSED(p);

    BtSpyApp* app = bt_spy_app_alloc();

    scene_manager_next_scene(app->scene_manager, BtSpySceneMenu);
    view_dispatcher_run(app->view_dispatcher);

    bt_spy_app_free(app);
    return 0;
}
