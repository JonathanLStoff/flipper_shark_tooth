#pragma once

typedef enum {
    BtSpyCustomEventMenuScan = 0,
    BtSpyCustomEventMenuLog,
    BtSpyCustomEventMenuSaved,
    BtSpyCustomEventMenuSharkos,

    BtSpyCustomEventScanDeviceFound,
    BtSpyCustomEventScanLineRx,
    BtSpyCustomEventScanTick,
    BtSpyCustomEventScanDeviceSelected,
    BtSpyCustomEventScanBack,
    BtSpyCustomEventScanSaveChecked, // BtSpyScanView checklist mode: user pressed "Save"

    BtSpyCustomEventDeviceInfoEmulate,
    BtSpyCustomEventDeviceInfoBack,

    BtSpyCustomEventEmulatePacketRx,
    BtSpyCustomEventEmulateToggleHidden,
    BtSpyCustomEventEmulateToggleSave,
    BtSpyCustomEventEmulateViewLog,
    BtSpyCustomEventEmulateBack,

    BtSpyCustomEventLogClear,
    BtSpyCustomEventLogSave,
    BtSpyCustomEventLogBack,

    // SharkOS-over-WiFi scene
    BtSpyCustomEventSharkosScanStart,
    BtSpyCustomEventSharkosScanStop,
    BtSpyCustomEventSharkosScanResults, // open the buffered scan-results list
    BtSpyCustomEventSharkosEmulateStart,
    BtSpyCustomEventSharkosEmulateStop,
    BtSpyCustomEventSharkosConsole,
    BtSpyCustomEventSharkosDisconnect,
    BtSpyCustomEventSharkosRx,       // a response line arrived (refresh console)
} BtSpyCustomEvent;
