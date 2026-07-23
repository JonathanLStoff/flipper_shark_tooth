#include "../bt_spy.h"
#include "../bt_spy_custom_event.h"
#include "../views/bt_spy_view_emulate.h"
#include "bt_spy_scene.h"
#include <furi_hal_bt.h>
#include <extra_beacon.h>              // GapExtraBeaconConfig, GapAddressTypeRandom
#include <furi_ble/event_dispatcher.h> // ble_event_dispatcher_register/unregister

// ─── Raw HCI constants (STM32WB55 BLE stack) ──────────────────────────────────
// These are not exported by name in the FAP-visible headers but the values are
// fixed by the Bluetooth spec and ST's firmware.
#define BT_SPY_HCI_EVENT_PKT         0x04U  // HCI packet type: event
#define BT_SPY_HCI_VENDOR_EVT        0xFFU  // HCI event code: vendor-specific
#define BT_SPY_ACI_GATT_ATTR_MOD     0x0C01 // ACI sub-event: GATT attribute modified
// Raw packet layout for vendor events:
//   [0]  type       = 0x04
//   [1]  event_code = 0xFF
//   [2]  param_len
//   [3]  subcode_lo \  little-endian
//   [4]  subcode_hi /  subcode = 0x0C01 for GATT attribute modified
//   [5..6]   Connection_Handle
//   [7..8]   Attr_Handle
//   [9..10]  Offset
//   [11..12] Attr_Data_Length
//   [13..]   Attr_Data

// ─── GATT write capture ────────────────────────────────────────────────────────
//
// ble_event_dispatcher_register_svc_handler() hooks into the BLE co-processor
// event stream.  Every raw HCI event passes through all registered handlers.
// We filter for ACI_GATT_ATTRIBUTE_MODIFIED_VSEVT_CODE (0x0C01) which fires
// whenever any GATT characteristic on the Flipper's active BLE profile is
// written by a connected peer.
//
// Called from the BLE thread — use only ISR-safe operations (no malloc,
// no blocking).  view_dispatcher_send_custom_event is safe here.
//
static BleEventAckStatus bt_spy_ble_event_handler(void* event, void* context) {
    BtSpyApp* app = context;
    const uint8_t* raw = (const uint8_t*)event;

    if(raw[0] == BT_SPY_HCI_EVENT_PKT && raw[1] == BT_SPY_HCI_VENDOR_EVT) {
        uint16_t subcode = (uint16_t)raw[3] | ((uint16_t)raw[4] << 8);
        if(subcode == BT_SPY_ACI_GATT_ATTR_MOD) {
            // Attr_Data_Length is at bytes [11..12] relative to start of raw packet
            uint16_t data_len = (uint16_t)raw[11] | ((uint16_t)raw[12] << 8);
            const uint8_t* data = raw + 13;

            uint8_t log_len = (data_len > (BT_SPY_MAX_ADV_LEN + 4))
                                  ? (uint8_t)(BT_SPY_MAX_ADV_LEN + 4)
                                  : (uint8_t)data_len;

            // Connection handle is at raw[5..6] — use as source "MAC" placeholder
            uint8_t src[6] = {raw[5], raw[6], 0, 0, 0, 0};
            bt_spy_log_packet(app, BtSpyPacketTypeGatt, src, data, log_len);

            bt_spy_view_emulate_set_rx_count(app->emulate_view, app->log_count);
            view_dispatcher_send_custom_event(
                app->view_dispatcher, BtSpyCustomEventEmulatePacketRx);

            if(app->save_enabled) bt_spy_save_log(app);
        }
    }

    return BleEventNotAck; // let other handlers see the event too
}

// ─── BT status callback ────────────────────────────────────────────────────────

static void bt_spy_bt_status_cb(BtStatus status, void* context) {
    BtSpyApp* app = context;
    // Reflect connection state in emulate view title
    bool connected = (status == BtStatusConnected);
    bt_spy_view_emulate_set_state(
        app->emulate_view, app->emulating, app->hidden,
        &app->devices[app->selected_idx]);
    UNUSED(connected);
}

// ─── Beacon setup ──────────────────────────────────────────────────────────────

static void bt_spy_start_emulation(BtSpyApp* app) {
    BtSpyDevice* dev = &app->devices[app->selected_idx];

    // ── Step 1: configure extra-beacon with the target's MAC ─────────────
    //
    // GapAddressTypeRandom lets us set any 6-byte value as a random static
    // address.  Setting bits [7:6] of the MSB (address[5]) to 0b11 makes it
    // a valid BLE random-static address per spec.
    //
    GapExtraBeaconConfig cfg = {
        .min_adv_interval_ms = 100,
        .max_adv_interval_ms = 150,
        .adv_channel_map     = GapAdvChannelMapAll,
        .adv_power_level     = GapAdvPowerLevel_0dBm,
        .address_type        = GapAddressTypeRandom,
    };
    memcpy(cfg.address, dev->mac, 6);
    cfg.address[5] |= 0xC0; // force random-static MSBs

    furi_hal_bt_extra_beacon_set_config(&cfg); // configure first ...
    // ── Step 2: set advertising payload ──────────────────────────────────
    uint8_t adv_buf[BT_SPY_MAX_ADV_LEN];
    uint8_t adv_len = 0;

    if(!app->hidden) {
        memcpy(adv_buf, dev->adv_data, dev->adv_data_len);
        adv_len = dev->adv_data_len;
    } else {
        // Strip Local Name AD elements (types 0x08 and 0x09)
        const uint8_t* p   = dev->adv_data;
        const uint8_t* end = dev->adv_data + dev->adv_data_len;
        while(p + 1 < end && adv_len < BT_SPY_MAX_ADV_LEN) {
            uint8_t ad_len  = p[0];
            uint8_t ad_type = p[1];
            if(ad_len == 0) break;
            if(ad_type != 0x08 && ad_type != 0x09) {
                uint8_t copy = ad_len + 1;
                if(adv_len + copy > BT_SPY_MAX_ADV_LEN) break;
                memcpy(adv_buf + adv_len, p, copy);
                adv_len += copy;
            }
            p += ad_len + 1;
        }
    }

    furi_hal_bt_extra_beacon_set_data(adv_buf, adv_len);
    furi_hal_bt_extra_beacon_start(); // ... then start (takes no arguments)

    // ── Step 3: hook GATT event stream ───────────────────────────────────
    //
    // Captures writes to any characteristic on the Flipper's BLE profile.
    // When the remote connects (to the main Flipper BLE stack, which runs
    // alongside the non-connectable beacon) and writes a value, we receive
    // an ACI_GATT_ATTRIBUTE_MODIFIED event here.
    //
    if(!app->gatt_event_handler) {
        app->gatt_event_handler =
            ble_event_dispatcher_register_svc_handler(bt_spy_ble_event_handler, app);
    }

    // Monitor connection state changes
    bt_set_status_changed_callback(app->bt, bt_spy_bt_status_cb, app);

    app->emulating = true;
    bt_spy_view_emulate_set_state(app->emulate_view, true, app->hidden, dev);
}

static void bt_spy_stop_emulation(BtSpyApp* app) {
    furi_hal_bt_extra_beacon_stop();

    if(app->gatt_event_handler) {
        ble_event_dispatcher_unregister_svc_handler(app->gatt_event_handler);
        app->gatt_event_handler = NULL;
    }

    bt_set_status_changed_callback(app->bt, NULL, NULL);

    app->emulating = false;
    bt_spy_view_emulate_set_state(
        app->emulate_view, false, app->hidden, &app->devices[app->selected_idx]);
}

// ─── Scene lifecycle ──────────────────────────────────────────────────────────

void bt_spy_scene_emulate_on_enter(void* context) {
    BtSpyApp* app = context;
    bt_spy_clear_log(app);
    bt_spy_start_emulation(app);
    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewEmulate);
}

bool bt_spy_scene_emulate_on_event(void* context, SceneManagerEvent event) {
    BtSpyApp* app = context;

    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case BtSpyCustomEventEmulatePacketRx:
            return true;

        case BtSpyCustomEventEmulateToggleHidden:
            app->hidden = !app->hidden;
            // Restart beacon with updated hidden setting
            furi_hal_bt_extra_beacon_stop();
            bt_spy_start_emulation(app);
            return true;

        case BtSpyCustomEventEmulateToggleSave:
            app->save_enabled = !app->save_enabled;
            bt_spy_view_emulate_set_save(app->emulate_view, app->save_enabled);
            return true;

        case BtSpyCustomEventEmulateViewLog:
            scene_manager_next_scene(app->scene_manager, BtSpySceneLog);
            return true;

        case BtSpyCustomEventEmulateBack:
            scene_manager_previous_scene(app->scene_manager);
            return true;
        }
    }
    return false;
}

void bt_spy_scene_emulate_on_exit(void* context) {
    BtSpyApp* app = context;
    if(app->emulating) bt_spy_stop_emulation(app);
}
