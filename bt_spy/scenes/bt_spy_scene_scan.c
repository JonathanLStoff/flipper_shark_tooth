#include "../bt_spy.h"
#include "../bt_spy_custom_event.h"
#include "../views/bt_spy_view_scan.h"
#include "bt_spy_scene.h"

// ─── Marauder device-found callback ──────────────────────────────────────────
//
// Called from the MarauderUart worker thread every time a complete BLE device
// line is parsed from the sniffbt serial stream.  Must be thread-safe.
//
static void bt_spy_scan_line_rx(const char* line, void* ctx) {
    BtSpyApp* app = ctx;
    // Stash first 23 chars of raw line so on_event can display it
    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    strncpy(app->last_uart_line, line, sizeof(app->last_uart_line) - 1);
    app->last_uart_line[sizeof(app->last_uart_line) - 1] = '\0';
    furi_mutex_release(app->devices_mutex);
    view_dispatcher_send_custom_event(app->view_dispatcher, BtSpyCustomEventScanLineRx);
}

static void bt_spy_scan_device_found(BtSpyDevice* dev, void* ctx) {
    BtSpyApp* app = ctx;

    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    bt_spy_devices_add_or_update(app->devices, &app->device_count, BT_SPY_MAX_DEVICES, dev);
    furi_mutex_release(app->devices_mutex);

    // Safe to call from any thread — posts to the view dispatcher queue
    view_dispatcher_send_custom_event(
        app->view_dispatcher, BtSpyCustomEventScanDeviceFound);
}

// ─── Scene lifecycle ──────────────────────────────────────────────────────────

void bt_spy_scene_scan_on_enter(void* context) {
    BtSpyApp* app = context;

    // Clear device list
    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    app->device_count = 0;
    memset(app->devices, 0, sizeof(app->devices));
    furi_mutex_release(app->devices_mutex);

    // Stop any leftover emulation
    if(app->emulating) {
        furi_hal_bt_extra_beacon_stop();
        app->emulating = false;
    }

    // Load any manually-specified devices from the SD card text file first.
    // This works even when the WiFi board has no Bluetooth hardware.
    uint32_t from_file = bt_spy_load_devices_txt(app);

    // Attempt live BLE scan via Marauder WiFi dev board over UART
    app->scanning = true;
    app->marauder = marauder_uart_alloc(bt_spy_scan_device_found, bt_spy_scan_line_rx, app);
    if(app->marauder) {
        marauder_uart_scan_start(app->marauder);
    }

    bt_spy_view_scan_reset(app->scan_view, app->marauder != NULL);

    // If devices were loaded from file, show them immediately
    if(from_file > 0) {
        furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
        bt_spy_view_scan_update(app->scan_view, app->devices, app->device_count);
        furi_mutex_release(app->devices_mutex);
    }

    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewScan);
}

bool bt_spy_scene_scan_on_event(void* context, SceneManagerEvent event) {
    BtSpyApp* app = context;

    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case BtSpyCustomEventScanLineRx: {
            furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
            bool bt_err = (strncmp(app->last_uart_line, "Bluetooth not", 13) == 0);
            bt_spy_view_scan_inc_rx(app->scan_view, app->last_uart_line);
            furi_mutex_release(app->devices_mutex);
            if(bt_err) bt_spy_view_scan_set_bt_error(app->scan_view, true);
            return true;
        }

        case BtSpyCustomEventScanDeviceFound:
            // Refresh the device list in the view
            furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
            bt_spy_view_scan_update(app->scan_view, app->devices, app->device_count);
            furi_mutex_release(app->devices_mutex);
            return true;

        case BtSpyCustomEventScanDeviceSelected:
            // Scan view sets app->selected_idx before sending this event
            scene_manager_next_scene(app->scene_manager, BtSpySceneDeviceInfo);
            return true;

        case BtSpyCustomEventScanBack:
            scene_manager_previous_scene(app->scene_manager);
            return true;
        }
    }
    return false;
}

void bt_spy_scene_scan_on_exit(void* context) {
    BtSpyApp* app = context;

    if(app->marauder) {
        marauder_uart_free(app->marauder); // sends stopscan\n, joins worker
        app->marauder = NULL;
    }
    app->scanning = false;
}
