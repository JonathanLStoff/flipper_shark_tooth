#pragma once

#include "../bt_spy.h"
#include <gui/view.h>

BtSpyScanView* bt_spy_view_scan_alloc(BtSpyApp* app);
void           bt_spy_view_scan_free(BtSpyScanView* view);
View*          bt_spy_view_scan_get_view(BtSpyScanView* view);
void           bt_spy_view_scan_reset(BtSpyScanView* view, bool uart_ok);
void           bt_spy_view_scan_update(BtSpyScanView* view,
                                       const BtSpyDevice* devices,
                                       uint32_t count);
void           bt_spy_view_scan_inc_rx(BtSpyScanView* view, const char* line);
void           bt_spy_view_scan_set_bt_error(BtSpyScanView* view, bool bt_not_supported);

// ── Reuse hooks for other scenes (e.g. the SharkOS scan-results / emulate
// device pickers) that want this same up/down/OK/back device list widget ──

// Checklist mode: [OK] toggles a per-row checkmark instead of firing
// BtSpyCustomEventScanDeviceSelected, and [Right] fires
// BtSpyCustomEventScanSaveChecked. Disabling it clears all checkmarks.
void bt_spy_view_scan_set_checklist(BtSpyScanView* view, bool enabled);

// Reads back which rows are checked (checklist mode only). `out` must have
// room for at least `max` bools; entries beyond the current device count are
// left untouched.
void bt_spy_view_scan_get_checked(BtSpyScanView* view, bool* out, uint32_t max);

// Override the header text (default "BLE"), the empty-list message (default:
// the built-in Scan & Emulate UART-status messages), and the bottom hint
// (default "[OK] Info  [Back] Menu"). Pass NULL for any parameter to restore
// its default.
void bt_spy_view_scan_set_labels(
    BtSpyScanView* view, const char* header, const char* empty_message, const char* hint);
