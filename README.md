# Flipper Shark Tooth

A Flipper Zero FAP that clones BLE remote controls — capture the exact bytes a remote sends to its paired device, then replay them.  
Built to reverse-engineer the **2BON5-MODEL-G** fan remote, but works on any BLE peripheral that uses GATT writes.

---

## What it does

| Feature | Detail |
| --- | --- |
| **Device list** | Loads previously saved BLE devices from SD card; select a target to emulate |
| **MAC spoof** | Copies the target's MAC address and full advertising payload using the Flipper's extra-beacon API with a random-static address |
| **GATT capture** | When a remote connects (thinking you're the real device), every GATT write is intercepted via the BLE co-processor event stream |
| **Hidden mode** | Strips the Local Name AD element from the beacon so the spoofed device is invisible to casual scanners |
| **Packet log** | Ring-buffer of 128 entries showing `[ADV]` and `[GATT]` packets with timestamps |
| **Save to SD** | Writes a human-readable hex log to `/ext/bt_spy/packets.log` |

> **Hardware required for scanning:** The Flipper Zero SDK 1.4.3 does not expose a BLE advertisement-scan API to external FAPs.  
> BLE discovery is handled by the **ESP32 Marauder WiFi dev board** attached to the Flipper's GPIO header.  
> The app sends `sniffbt` over UART and parses the results live — no phone needed.

---

## Workflow — 2BON5-MODEL-G fan remote

### What you need

- Flipper Zero with the [ESP32 Marauder WiFi dev board](https://github.com/justcallmekoko/ESP32Marauder/wiki/flipper-zero) installed and flashed

### Steps

```text
1. Power on the fan (keep the receiver nearby)
2. Plug the Marauder WiFi dev board into the Flipper GPIO header
3. On Flipper: Apps → Bluetooth → Shark Tooth
4. Select "Scan" — the Flipper sends sniffbt to Marauder over UART
   and displays discovered BLE devices as they appear
5. Navigate to the fan receiver entry (shows MAC + RSSI)
6. Press OK → Device Info — verify MAC address
7. Press OK → Emulate
   Flipper now advertises with the fan's exact MAC address
8. Optional: press [H] to enable Hidden mode (strips local name from beacon)
9. Press [S] to enable auto-save of captured packets
10. Point the remote at the Flipper and press buttons
    Each button press = GATT write → logged instantly
11. Press [L] → Log to browse captured commands
    Each entry shows the raw characteristic data the remote sent
12. Plug the SD card into your PC to read /ext/bt_spy/packets.log
```

The captured GATT writes show you the exact value the remote sends for each function (power, speed, oscillation, timer, etc.).  
You can replay any captured command from another app or script.

---

## Marauder WiFi dev board setup

BLE scanning is handled by the [ESP32 Marauder](https://github.com/justcallmekoko/ESP32Marauder/wiki/flipper-zero) running on the Flipper WiFi dev board.

### Install Marauder firmware

Follow the official guide: <https://github.com/justcallmekoko/ESP32Marauder/wiki/flipper-zero>

The board communicates with the Flipper over the built-in UART header at **115200 baud**.  
No wiring changes needed — just plug the dev board in.

### Scan protocol

When you enter the Scan screen, the app automatically:

1. Opens USART1 at 115200 baud
2. Sends `sniffbt\n` to start Marauder's general BLE advertisement scan
3. Parses each line of the form `-45 Device: aa:bb:cc:dd:ee:ff`
4. Adds discovered devices to the live list
5. Sends `stopscan\n` when you navigate away

Marauder's `sniffbt` output includes **RSSI** and either a **MAC address** (for unnamed peripherals) or a **device name** (for named devices).  
Fan receivers typically appear as unnamed devices, so you get the MAC directly.

---

## Building

### Requirements

- **Python 3.8+**
- **[Poetry](https://python-poetry.org/docs/#installation)** — manages the `ufbt` build-tool dependency
- **GNU Make** (via Git Bash / MSYS2 on Windows, or native on macOS/Linux)
- Flipper Zero firmware **1.4.3** (FAP compiled against SDK API 87.1)
- **[ESP32 Marauder WiFi dev board](https://github.com/justcallmekoko/ESP32Marauder/wiki/flipper-zero)** for live BLE scanning

### Quick start

```sh
# Clone the repo
git clone https://github.com/your-username/flipper-shark-tooth
cd flipper-shark-tooth

# Build the FAP (installs ufbt automatically via Poetry on first run)
make build

# Build and copy to Flipper SD card (mounted at D:\ on Windows)
make all
```

### Make targets

| Target | Description |
| --- | --- |
| `make all` | Install deps → build → copy FAP to `D:/apps/Bluetooth/` |
| `make build` | Install ufbt (if needed) then compile the FAP |
| `make upload` | Copy the last built FAP to the SD card (no rebuild) |
| `make launch` | Build and run directly on a USB-connected Flipper |
| `make clean` | Remove build artifacts |
| `make cleanall` | Remove artifacts + Poetry venv |
| `make help` | List all targets |

### Output location

After a successful build the FAP is at:

```text
%USERPROFILE%\.ufbt\build\bt_spy.fap      (Windows)
~/.ufbt/build/bt_spy.fap                   (macOS / Linux)
```

### Manual installation (no `make`)

```sh
# Install ufbt
pip install ufbt

# Build from the bt_spy/ directory
cd bt_spy
ufbt build
```

Then copy the output FAP to the Flipper SD card:

```text
/ext/apps/Bluetooth/bt_spy.fap
```

---

## Installing on the Flipper

1. Build the FAP (see above).
2. Copy `bt_spy.fap` to the Flipper SD card at `/ext/apps/Bluetooth/bt_spy.fap`.
3. On the Flipper: **Apps → Bluetooth → Shark Tooth**

If the SD card is mounted as a drive letter on Windows, `make all` handles the copy automatically.

---

## Project layout

```text
flipper-shark-tooth/
├── Makefile                         Build + upload automation
├── pyproject.toml                   Poetry / ufbt dependency spec
└── bt_spy/                          FAP source root
    ├── application.fam              App manifest (appid, entry point, services)
    ├── bt_spy.h                     App state struct, types, shared constants
    ├── bt_spy.c                     Entry point, log helpers (alloc/free/save)
    ├── bt_spy_custom_event.h        Scene ↔ view event enum
    ├── scenes/
    │   ├── bt_spy_scene_config.h    Scene list (X-macro include file)
    │   ├── bt_spy_scene.h           Scene enum + callback forward-declarations
    │   ├── bt_spy_scene.c           SceneManagerHandlers dispatch arrays
    │   ├── bt_spy_scene_menu.c      Main menu
    │   ├── bt_spy_scene_scan.c      Device list (loaded from devices.bin)
    │   ├── bt_spy_scene_device_info.c  Selected device details + hex dump
    │   ├── bt_spy_scene_emulate.c   MAC spoof + GATT capture logic
    │   └── bt_spy_scene_log.c       Browse / clear packet log
    └── views/
        ├── bt_spy_view_scan.*       Scrollable device list with RSSI
        ├── bt_spy_view_device.*     Hex dump of advertising data
        ├── bt_spy_view_emulate.*    Live emulation status + [H]/[S]/[L] controls
        └── bt_spy_view_log.*        Ring-buffer packet viewer
```

---

## How the emulation works

```text
Flipper extra beacon (non-connectable)
  └── Advertises with target MAC + AD payload at 100–150 ms interval
      └── Remote sees "the fan" and connects

Flipper main BLE stack (connectable, always running)
  └── Accepts the incoming connection
      └── Remote writes to a GATT characteristic
          └── ACI_GATT_ATTRIBUTE_MODIFIED vendor event (HCI 0x04/0xFF, subcode 0x0C01)
              └── bt_spy_ble_event_handler intercepts the raw HCI packet
                  └── Logged to ring buffer → optionally saved to SD card
```

The BLE co-processor on the Flipper Zero (STM32WB55) fires a vendor-specific HCI event for every GATT write.  
This app hooks into that event stream using `ble_event_dispatcher_register_svc_handler`.  
No firmware modification is required.

---

## SDK notes

Compiled against Flipper Zero firmware **1.4.3**, SDK API **87.1**.

| What we use | Where it lives in the SDK |
| --- | --- |
| `furi_hal_bt_extra_beacon_set_config/set_data/start/stop` | `furi_hal_include/furi_hal_bt.h` |
| `GapExtraBeaconConfig`, `GapAddressTypeRandom` | `ble_glue/extra_beacon.h` (via `furi_hal_bt.h`) |
| `ble_event_dispatcher_register_svc_handler` | `ble_glue/furi_ble/event_dispatcher.h` |
| `bt_set_status_changed_callback` | `bt_service/bt.h` |

`furi_hal_bt_start_scan` / `furi_hal_bt_stop_scan` are **not** available to external FAPs in this SDK version.

---

## Legal / ethical note

This tool is for reverse-engineering **your own devices**.  
Intercepting or spoofing devices you do not own is prohibited under 18 U.S.C. § 2511 and similar laws worldwide.
