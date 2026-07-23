#include "bt_spy_view_scan.h"
#include "../bt_spy_custom_event.h"
#include <gui/elements.h>
#include <furi.h>

#define VISIBLE_ROWS 4
#define ROW_H        13
#define HEADER_H     12

struct BtSpyScanView {
    View*       view;
    BtSpyApp*   app;
    // Model lives inside View's model mechanism
};

typedef struct {
    BtSpyDevice devices[BT_SPY_MAX_DEVICES];
    uint32_t    count;
    uint32_t    cursor;          // selected row
    uint32_t    scroll;          // top visible row
    bool        uart_ok;         // false = USART acquire failed
    bool        bt_not_supported;// board has no BLE hardware
    uint32_t    rx_lines;        // total lines received from Marauder (any format)
    char        last_rx[24];     // start of most recent raw line (debug)

    // ── Reuse hooks (see bt_spy_view_scan_set_checklist/set_labels) ──────
    bool        checklist_mode;
    bool        checked[BT_SPY_MAX_DEVICES];
    const char* header;         // NULL = default "BLE"
    const char* empty_message;  // NULL = default UART-status messages
    const char* hint;           // NULL = default per-mode hint
} BtSpyScanModel;

// ─── Draw ─────────────────────────────────────────────────────────────────────

static void bt_spy_view_scan_draw(Canvas* canvas, void* model_ptr) {
    BtSpyScanModel* m = model_ptr;

    canvas_clear(canvas);
    canvas_set_font(canvas, FontSecondary);

    // Header
    canvas_draw_box(canvas, 0, 0, 128, HEADER_H);
    canvas_set_color(canvas, ColorWhite);
    char hdr[32];
    snprintf(hdr, sizeof(hdr), "%s  [%lu found]",
             m->header ? m->header : "BLE", (unsigned long)m->count);
    canvas_draw_str(canvas, 2, 9, hdr);
    canvas_set_color(canvas, ColorBlack);

    if(m->count == 0) {
        if(m->empty_message) {
            canvas_set_font(canvas, FontSecondary);
            canvas_draw_str_aligned(canvas, 64, 32, AlignCenter, AlignCenter, m->empty_message);
        } else if(!m->uart_ok) {
            canvas_draw_str_aligned(canvas, 64, 28, AlignCenter, AlignCenter, "UART BUSY -- can't scan");
            canvas_draw_str_aligned(canvas, 64, 40, AlignCenter, AlignCenter, "Close other apps using");
            canvas_draw_str_aligned(canvas, 64, 52, AlignCenter, AlignCenter, "the GPIO serial port");
        } else if(m->bt_not_supported) {
            canvas_set_font(canvas, FontSecondary);
            canvas_draw_str_aligned(canvas, 64, 20, AlignCenter, AlignCenter, "WiFi board has no BLE.");
            canvas_draw_str_aligned(canvas, 64, 31, AlignCenter, AlignCenter, "Add device MACs to:");
            canvas_draw_str_aligned(canvas, 64, 42, AlignCenter, AlignCenter, "/ext/bt_spy/devices.txt");
            canvas_draw_str_aligned(canvas, 64, 53, AlignCenter, AlignCenter, "Format: AA:BB:CC:.. Name");
        } else if(m->rx_lines == 0) {
            canvas_draw_str_aligned(canvas, 64, 32, AlignCenter, AlignCenter, "Scanning via Marauder...");
            canvas_draw_str_aligned(canvas, 64, 44, AlignCenter, AlignCenter, "WiFi board must be connected");
        } else {
            canvas_draw_str_aligned(canvas, 64, 24, AlignCenter, AlignCenter, "Scanning via Marauder...");
            char rx_str[32];
            snprintf(rx_str, sizeof(rx_str), "RX %lu: %.20s", (unsigned long)m->rx_lines, m->last_rx);
            canvas_draw_str_aligned(canvas, 64, 36, AlignCenter, AlignCenter, rx_str);
            canvas_draw_str_aligned(canvas, 64, 48, AlignCenter, AlignCenter, "(format not matched)");
        }
        return;
    }

    for(uint32_t i = 0; i < VISIBLE_ROWS; i++) {
        uint32_t idx = m->scroll + i;
        if(idx >= m->count) break;

        int y = HEADER_H + i * ROW_H + ROW_H - 2;
        bool selected = (idx == m->cursor);

        if(selected) {
            canvas_draw_box(canvas, 0, HEADER_H + i * ROW_H, 128, ROW_H);
            canvas_set_color(canvas, ColorWhite);
        }

        const BtSpyDevice* d = &m->devices[idx];

        int x = 2;
        if(m->checklist_mode) {
            canvas_draw_str(canvas, x, y, m->checked[idx] ? "[x]" : "[ ]");
            x += 18;
        }

        // Name or MAC as primary label
        if(d->name[0] != '\0') {
            canvas_draw_str(canvas, x, y, d->name);
        } else {
            char mac_str[18];
            snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
                     d->mac[5], d->mac[4], d->mac[3], d->mac[2], d->mac[1], d->mac[0]);
            canvas_draw_str(canvas, x, y, mac_str);
        }

        // RSSI on the right
        char rssi[8];
        snprintf(rssi, sizeof(rssi), "%ddB", d->rssi);
        canvas_draw_str_aligned(canvas, 126, y, AlignRight, AlignBottom, rssi);

        canvas_set_color(canvas, ColorBlack);
    }

    // Scrollbar
    if(m->count > VISIBLE_ROWS) {
        elements_scrollbar(canvas, m->scroll, m->count);
    }

    // Bottom hint
    canvas_set_font(canvas, FontSecondary);
    const char* hint = m->hint;
    if(!hint) hint = m->checklist_mode ? "[OK]Chk [>]Save [Back]Cancel" : "[OK] Info  [Back] Menu";
    canvas_draw_str_aligned(canvas, 64, 63, AlignCenter, AlignBottom, hint);
}

// ─── Input ────────────────────────────────────────────────────────────────────

static bool bt_spy_view_scan_input(InputEvent* event, void* context) {
    BtSpyScanView* sv = context;

    if(event->type != InputTypeShort && event->type != InputTypeRepeat) return false;

    bool consumed = false;
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        {
            switch(event->key) {
            case InputKeyUp:
                if(m->cursor > 0) {
                    m->cursor--;
                    if(m->cursor < m->scroll) m->scroll = m->cursor;
                }
                consumed = true;
                break;

            case InputKeyDown:
                if(m->count > 0 && m->cursor < m->count - 1) {
                    m->cursor++;
                    if(m->cursor >= m->scroll + VISIBLE_ROWS)
                        m->scroll = m->cursor - VISIBLE_ROWS + 1;
                }
                consumed = true;
                break;

            case InputKeyOk:
                if(m->count > 0) {
                    if(m->checklist_mode) {
                        m->checked[m->cursor] = !m->checked[m->cursor];
                    } else {
                        sv->app->selected_idx = m->cursor;
                        view_dispatcher_send_custom_event(sv->app->view_dispatcher,
                                                          BtSpyCustomEventScanDeviceSelected);
                    }
                }
                consumed = true;
                break;

            case InputKeyRight:
                if(m->checklist_mode) {
                    view_dispatcher_send_custom_event(sv->app->view_dispatcher,
                                                      BtSpyCustomEventScanSaveChecked);
                }
                consumed = true;
                break;

            case InputKeyBack:
                view_dispatcher_send_custom_event(sv->app->view_dispatcher,
                                                  BtSpyCustomEventScanBack);
                consumed = true;
                break;

            default:
                break;
            }
        },
        consumed);

    return consumed;
}

// ─── Public API ───────────────────────────────────────────────────────────────

BtSpyScanView* bt_spy_view_scan_alloc(BtSpyApp* app) {
    BtSpyScanView* sv = malloc(sizeof(BtSpyScanView));
    sv->app           = app;
    sv->view          = view_alloc();
    view_set_context(sv->view, sv);
    view_allocate_model(sv->view, ViewModelTypeLocking, sizeof(BtSpyScanModel));
    view_set_draw_callback(sv->view, bt_spy_view_scan_draw);
    view_set_input_callback(sv->view, bt_spy_view_scan_input);
    return sv;
}

void bt_spy_view_scan_free(BtSpyScanView* sv) {
    view_free(sv->view);
    free(sv);
}

View* bt_spy_view_scan_get_view(BtSpyScanView* sv) {
    return sv->view;
}

void bt_spy_view_scan_reset(BtSpyScanView* sv, bool uart_ok) {
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        {
            m->count         = 0;
            m->cursor        = 0;
            m->scroll        = 0;
            m->uart_ok       = uart_ok;
            m->checklist_mode = false;
            memset(m->checked, 0, sizeof(m->checked));
            m->header         = NULL;
            m->empty_message  = NULL;
            m->hint           = NULL;
        },
        true);
}

void bt_spy_view_scan_set_checklist(BtSpyScanView* sv, bool enabled) {
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        {
            m->checklist_mode = enabled;
            if(enabled) memset(m->checked, 0, sizeof(m->checked));
        },
        true);
}

void bt_spy_view_scan_get_checked(BtSpyScanView* sv, bool* out, uint32_t max) {
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        {
            uint32_t n = m->count < max ? m->count : max;
            for(uint32_t i = 0; i < n; i++) out[i] = m->checked[i];
        },
        false);
}

void bt_spy_view_scan_set_labels(
    BtSpyScanView* sv, const char* header, const char* empty_message, const char* hint) {
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        {
            m->header        = header;
            m->empty_message = empty_message;
            m->hint          = hint;
        },
        true);
}

void bt_spy_view_scan_update(BtSpyScanView* sv,
                              const BtSpyDevice* devices,
                              uint32_t count) {
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        {
            uint32_t copy = count < BT_SPY_MAX_DEVICES ? count : BT_SPY_MAX_DEVICES;
            memcpy(m->devices, devices, copy * sizeof(BtSpyDevice));
            m->count = copy;
            if(m->cursor >= m->count && m->count > 0) {
                m->cursor = m->count - 1;
            }
        },
        true);
}

void bt_spy_view_scan_set_bt_error(BtSpyScanView* sv, bool bt_not_supported) {
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        { m->bt_not_supported = bt_not_supported; },
        true);
}

void bt_spy_view_scan_inc_rx(BtSpyScanView* sv, const char* line) {
    with_view_model(
        sv->view,
        BtSpyScanModel * m,
        {
            m->rx_lines++;
            if(line) {
                strncpy(m->last_rx, line, sizeof(m->last_rx) - 1);
                m->last_rx[sizeof(m->last_rx) - 1] = '\0';
            }
        },
        true);
}
