#include "bt_spy_view_device.h"
#include "../bt_spy_custom_event.h"
#include <gui/elements.h>
#include <furi.h>

struct BtSpyDeviceView {
    View*     view;
    BtSpyApp* app;
};

typedef struct {
    BtSpyDevice device;
    uint32_t    scroll; // byte offset in adv data display
} BtSpyDeviceModel;

static void bt_spy_view_device_draw(Canvas* canvas, void* model_ptr) {
    BtSpyDeviceModel* m = model_ptr;
    const BtSpyDevice* d = &m->device;

    canvas_clear(canvas);
    canvas_set_font(canvas, FontSecondary);

    // Header bar
    canvas_draw_box(canvas, 0, 0, 128, 12);
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_str(canvas, 2, 9, d->name[0] ? d->name : "Unknown Device");
    canvas_set_color(canvas, ColorBlack);

    // MAC address
    char mac_str[24]; // "MAC: XX:XX:XX:XX:XX:XX\0" = 23 chars
    snprintf(mac_str, sizeof(mac_str), "MAC: %02X:%02X:%02X:%02X:%02X:%02X",
             d->mac[5], d->mac[4], d->mac[3], d->mac[2], d->mac[1], d->mac[0]);
    canvas_draw_str(canvas, 2, 22, mac_str);

    // Address type + RSSI
    char info[40];
    snprintf(info, sizeof(info), "Type:%s  RSSI:%ddBm",
             d->addr_type == 0 ? "Pub" : "Rnd", d->rssi);
    canvas_draw_str(canvas, 2, 32, info);

    // Raw advertising data (hex dump, up to 2 rows of 8 bytes)
    canvas_draw_str(canvas, 2, 42, "ADV data:");
    char hex[48] = {0};
    uint8_t max_bytes = d->adv_data_len < 16 ? d->adv_data_len : 16;
    uint8_t start = (uint8_t)(m->scroll * 8);
    if(start >= d->adv_data_len) start = 0;
    uint8_t end = start + 8;
    if(end > d->adv_data_len) end = d->adv_data_len;

    char* p = hex;
    for(uint8_t i = start; i < end; i++) {
        p += snprintf(p, hex + sizeof(hex) - p, "%02X ", d->adv_data[i]);
    }
    canvas_draw_str(canvas, 2, 52, hex);

    char hex2[48] = {0};
    uint8_t start2 = end;
    uint8_t end2   = start2 + 8;
    if(end2 > d->adv_data_len) end2 = d->adv_data_len;
    char* p2 = hex2;
    for(uint8_t i = start2; i < end2; i++) {
        p2 += snprintf(p2, hex2 + sizeof(hex2) - p2, "%02X ", d->adv_data[i]);
    }
    canvas_draw_str(canvas, 2, 62, hex2);

    UNUSED(max_bytes);

    // Bottom hint
    canvas_draw_str_aligned(canvas, 64, 63, AlignCenter, AlignBottom,
                             "[OK] Emulate  [Back]");
}

static bool bt_spy_view_device_input(InputEvent* event, void* context) {
    BtSpyDeviceView* dv = context;

    if(event->type != InputTypeShort) return false;

    if(event->key == InputKeyOk) {
        view_dispatcher_send_custom_event(dv->app->view_dispatcher,
                                          BtSpyCustomEventDeviceInfoEmulate);
        return true;
    }
    if(event->key == InputKeyBack) {
        view_dispatcher_send_custom_event(dv->app->view_dispatcher,
                                          BtSpyCustomEventDeviceInfoBack);
        return true;
    }
    if(event->key == InputKeyDown || event->key == InputKeyUp) {
        with_view_model(
            dv->view,
            BtSpyDeviceModel * m,
            {
                uint8_t rows = (m->device.adv_data_len + 7) / 8;
                if(event->key == InputKeyDown && m->scroll + 2 < rows) m->scroll++;
                if(event->key == InputKeyUp && m->scroll > 0) m->scroll--;
            },
            true);
        return true;
    }
    return false;
}

BtSpyDeviceView* bt_spy_view_device_alloc(BtSpyApp* app) {
    BtSpyDeviceView* dv = malloc(sizeof(BtSpyDeviceView));
    dv->app             = app;
    dv->view            = view_alloc();
    view_set_context(dv->view, dv);
    view_allocate_model(dv->view, ViewModelTypeLocking, sizeof(BtSpyDeviceModel));
    view_set_draw_callback(dv->view, bt_spy_view_device_draw);
    view_set_input_callback(dv->view, bt_spy_view_device_input);
    return dv;
}

void bt_spy_view_device_free(BtSpyDeviceView* dv) {
    view_free(dv->view);
    free(dv);
}

View* bt_spy_view_device_get_view(BtSpyDeviceView* dv) {
    return dv->view;
}

void bt_spy_view_device_set(BtSpyDeviceView* dv, const BtSpyDevice* device) {
    with_view_model(
        dv->view,
        BtSpyDeviceModel * m,
        {
            memcpy(&m->device, device, sizeof(BtSpyDevice));
            m->scroll = 0;
        },
        true);
}
