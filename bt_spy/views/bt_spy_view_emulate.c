#include "bt_spy_view_emulate.h"
#include "../bt_spy_custom_event.h"
#include <gui/elements.h>
#include <furi.h>

struct BtSpyEmulateView {
    View*     view;
    BtSpyApp* app;
};

typedef struct {
    BtSpyDevice device;
    bool        emulating;
    bool        hidden;
    bool        save;
    uint32_t    rx_count;
    // Cursor selects which action button is highlighted
    uint8_t     cursor; // 0=Hidden, 1=Save, 2=Log
} BtSpyEmulateModel;

static void bt_spy_view_emulate_draw(Canvas* canvas, void* model_ptr) {
    BtSpyEmulateModel* m = model_ptr;
    const BtSpyDevice* d = &m->device;

    canvas_clear(canvas);
    canvas_set_font(canvas, FontSecondary);

    // Header
    canvas_draw_box(canvas, 0, 0, 128, 12);
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_str(canvas, 2, 9, m->emulating ? "EMULATING" : "IDLE");
    canvas_set_color(canvas, ColorBlack);

    // Target MAC
    char mac_str[20];
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             d->mac[5], d->mac[4], d->mac[3], d->mac[2], d->mac[1], d->mac[0]);
    canvas_draw_str(canvas, 2, 22, mac_str);

    // Packet count
    char pkt[32];
    snprintf(pkt, sizeof(pkt), "Pkts: %lu", (unsigned long)m->rx_count);
    canvas_draw_str(canvas, 2, 32, pkt);

    // Status row
    canvas_draw_str(canvas, 2, 42,
                    m->emulating ? (m->hidden ? "Hidden:ON " : "Hidden:OFF")
                                 : "Stopped");
    canvas_draw_str(canvas, 70, 42, m->save ? "Save:ON" : "Save:OFF");

    // Button row (3 buttons across the bottom)
    // [H] Toggle hidden   [S] Toggle save   [L] View log
    const char* labels[] = {"[H]Hidden", "[S]Save", "[L]Log"};
    int x_pos[] = {0, 44, 90};
    for(int i = 0; i < 3; i++) {
        if(m->cursor == (uint8_t)i) {
            canvas_draw_box(canvas, x_pos[i], 52, 42, 10);
            canvas_set_color(canvas, ColorWhite);
        }
        canvas_draw_str(canvas, x_pos[i] + 1, 61, labels[i]);
        canvas_set_color(canvas, ColorBlack);
    }
}

static bool bt_spy_view_emulate_input(InputEvent* event, void* context) {
    BtSpyEmulateView* ev = context;

    if(event->type != InputTypeShort) return false;

    bool consumed = true;

    switch(event->key) {
    case InputKeyLeft:
        with_view_model(
            ev->view,
            BtSpyEmulateModel * m,
            { if(m->cursor > 0) m->cursor--; },
            true);
        break;

    case InputKeyRight:
        with_view_model(
            ev->view,
            BtSpyEmulateModel * m,
            { if(m->cursor < 2) m->cursor++; },
            true);
        break;

    case InputKeyOk: {
        uint8_t cur = 0;
        with_view_model(
            ev->view, BtSpyEmulateModel * m, { cur = m->cursor; }, false);
        BtSpyCustomEvent ce;
        switch(cur) {
        case 0: ce = BtSpyCustomEventEmulateToggleHidden; break;
        case 1: ce = BtSpyCustomEventEmulateToggleSave; break;
        default: ce = BtSpyCustomEventEmulateViewLog; break;
        }
        view_dispatcher_send_custom_event(ev->app->view_dispatcher, ce);
        break;
    }

    case InputKeyBack:
        view_dispatcher_send_custom_event(ev->app->view_dispatcher,
                                          BtSpyCustomEventEmulateBack);
        break;

    default:
        consumed = false;
        break;
    }

    return consumed;
}

BtSpyEmulateView* bt_spy_view_emulate_alloc(BtSpyApp* app) {
    BtSpyEmulateView* ev = malloc(sizeof(BtSpyEmulateView));
    ev->app              = app;
    ev->view             = view_alloc();
    view_set_context(ev->view, ev);
    view_allocate_model(ev->view, ViewModelTypeLocking, sizeof(BtSpyEmulateModel));
    view_set_draw_callback(ev->view, bt_spy_view_emulate_draw);
    view_set_input_callback(ev->view, bt_spy_view_emulate_input);
    return ev;
}

void bt_spy_view_emulate_free(BtSpyEmulateView* ev) {
    view_free(ev->view);
    free(ev);
}

View* bt_spy_view_emulate_get_view(BtSpyEmulateView* ev) {
    return ev->view;
}

void bt_spy_view_emulate_set_state(BtSpyEmulateView* ev,
                                    bool emulating,
                                    bool hidden,
                                    const BtSpyDevice* device) {
    with_view_model(
        ev->view,
        BtSpyEmulateModel * m,
        {
            m->emulating = emulating;
            m->hidden    = hidden;
            memcpy(&m->device, device, sizeof(BtSpyDevice));
        },
        true);
}

void bt_spy_view_emulate_set_rx_count(BtSpyEmulateView* ev, uint32_t count) {
    with_view_model(
        ev->view, BtSpyEmulateModel * m, { m->rx_count = count; }, true);
}

void bt_spy_view_emulate_set_save(BtSpyEmulateView* ev, bool enabled) {
    with_view_model(
        ev->view, BtSpyEmulateModel * m, { m->save = enabled; }, true);
}
