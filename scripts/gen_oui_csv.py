#!/usr/bin/env python3
"""Generate the on-device MAC-vendor lookup CSV for the bt_spy Flipper app.

Reads the IEEE MA-L registry export from the mac-address-vendor-database
submodule (24-bit / 3-octet OUI assignments -- the vast majority of BLE
peripheral vendors) and writes a compact, sorted CSV:

    OUIHEX,Vendor Name
    001122,Some Vendor Inc
    ...

One entry per line, sorted ascending by the 6-hex-char OUI, no CSV quoting.
That lets bt_spy's on-device lookup (bt_spy/mac_vendor.c) scan the flat file
forward and stop as soon as it passes where the target would be, instead of
loading it into RAM -- important since the file itself can be a megabyte-plus
and the Flipper has very little heap to spare.

Usage: python3 scripts/gen_oui_csv.py <src ma-l.csv> <dst oui.csv>
"""
import csv
import re
import sys

# Matches BT_SPY_MAX_SCAN_NAME in bt_spy/bt_spy.h -- longer names just waste
# SD space and get truncated on load anyway.
MAX_NAME_LEN = 30


def clean_name(name: str) -> str:
    name = name.strip()
    # The on-device parser has no CSV quoting, so strip anything that would
    # be ambiguous with the "OUI,Name" format or a line boundary.
    name = re.sub(r'[",\r\n]', ' ', name)
    name = re.sub(r'\s+', ' ', name).strip()
    return name[:MAX_NAME_LEN]


def main() -> int:
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <ma-l.csv> <oui.csv>", file=sys.stderr)
        return 1
    src, dst = sys.argv[1], sys.argv[2]

    entries: dict[str, str] = {}
    with open(src, newline="", encoding="utf-8-sig") as f:
        for row in csv.DictReader(f):
            oui = (row.get("Assignment") or "").strip().upper()
            if not re.fullmatch(r"[0-9A-F]{6}", oui):
                continue
            name = clean_name(row.get("Organization Name") or "")
            if not name:
                continue
            entries[oui] = name  # last one wins on a duplicate prefix

    with open(dst, "w", newline="\n", encoding="ascii", errors="replace") as f:
        for oui in sorted(entries):
            f.write(f"{oui},{entries[oui]}\n")

    print(f"wrote {len(entries)} OUI entries -> {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
