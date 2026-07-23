#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <storage/storage.h>

// ─────────────────────────────────────────────────────────────────────────────
// MAC vendor (OUI) lookup.
//
// Reads /ext/bt_spy/oui.csv on the SD card: one "OUIHEX,Vendor Name" line per
// IEEE MA-L registrant, sorted ascending by the 6-hex-char OUI so the lookup
// can scan forward and stop as soon as it passes where the target would be,
// instead of loading the whole (megabyte-plus) file into RAM. That file is
// generated from the mac-address-vendor-database submodule by `make oui-csv`
// and copied to the SD card by `make install` — see BT_SPY_OUI_FILE in
// bt_spy.h and scripts/gen_oui_csv.py.
// ─────────────────────────────────────────────────────────────────────────────

// Look up the vendor name for a MAC's OUI (its first 3 octets). `mac` uses
// the same little-endian layout as BtSpyDevice.mac (mac[5] = first octet,
// i.e. the OUI is mac[5],mac[4],mac[3]).
//
// Returns true and fills `out` (NUL-terminated, truncated to out_size) on a
// match. Returns false — leaving `out` untouched — if oui.csv is missing on
// the SD card or the OUI has no entry.
bool bt_spy_oui_lookup(Storage* storage, const uint8_t mac[6], char* out, size_t out_size);
