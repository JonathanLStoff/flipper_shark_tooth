#include "mac_vendor.h"
#include "bt_spy.h"

#include <furi.h>
#include <string.h>
#include <stdio.h>

// Longest line we expect: 6 hex chars + ',' + up to BT_SPY_MAX_SCAN_NAME
// vendor chars (gen_oui_csv.py truncates to that already) + slack.
#define OUI_LINE_MAX  48
// Buffered read size — trades a bit of RAM for far fewer storage_file_read()
// calls than reading byte-by-byte over a ~1MB file.
#define OUI_READ_CHUNK 256

// oui.csv is sorted ascending by OUI (see scripts/gen_oui_csv.py), so this
// scans forward and stops as soon as a line sorts past the target — no need
// to read the rest of the file. A true binary search (seek/tell) would be
// faster still, but flat-file line-boundary binary search is easy to get
// subtly wrong (landing mid-line and skipping the very line being sought);
// this lookup only runs a handful of times per "save to devices.txt", not on
// a hot path, so straightforward-and-correct wins over clever-and-risky.
bool bt_spy_oui_lookup(Storage* storage, const uint8_t mac[6], char* out, size_t out_size) {
    char target[7];
    snprintf(target, sizeof(target), "%02X%02X%02X", mac[5], mac[4], mac[3]);

    File* f = storage_file_alloc(storage);
    if(!storage_file_open(f, BT_SPY_OUI_FILE, FSAM_READ, FSOM_OPEN_EXISTING)) {
        storage_file_free(f);
        return false;
    }

    char   chunk[OUI_READ_CHUNK];
    char   line[OUI_LINE_MAX];
    size_t line_len = 0;
    bool   found    = false;
    bool   stop     = false;

    while(!stop) {
        size_t got = storage_file_read(f, chunk, sizeof(chunk));
        if(got == 0) break;

        for(size_t i = 0; i < got && !stop; i++) {
            char c = chunk[i];
            if(c == '\n') {
                if(line_len >= 8 && line[6] == ',') {
                    int cmp = strncmp(line, target, 6);
                    if(cmp == 0) {
                        line[line_len] = '\0';
                        strncpy(out, line + 7, out_size - 1);
                        out[out_size - 1] = '\0';
                        found = true;
                        stop  = true;
                    } else if(cmp > 0) {
                        // Sorted ascending — we've passed where it'd be.
                        stop = true;
                    }
                }
                line_len = 0;
            } else if(c != '\r' && line_len < sizeof(line) - 1) {
                line[line_len++] = c;
            }
        }
    }

    storage_file_close(f);
    storage_file_free(f);
    return found;
}
