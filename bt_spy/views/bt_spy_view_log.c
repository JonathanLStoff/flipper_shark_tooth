#include "bt_spy_view_log.h"
#include "../bt_spy_custom_event.h"
#include <gui/elements.h>
#include <furi.h>
#include <stdio.h>

#define LOG_ROWS 4
#define LOG_ROW_H 12

struct BtSpyLogView {
    View*     view;
    BtSpyApp* app;
};

typedef struct {
    // Rendered lines ready for display (rebuilt each refresh)
    char lines[BT_SPY_MAX_LOG][BT_SPY_LOG_LINE];
    uint32_t line_count;
    uint32_t scroll;
    // Button cursor: 0=Save, 1=Clear
    uint8_t cursor;
} BtSpyLogModel;

static void bt_spy_view_log_draw(Canvas* canvas, void* model_ptr) {
    BtSpyLogModel* m = model_ptr;

    canvas_clear(canvas);
    canvas_set_font(canvas, FontSecondary);

    // Header
    canvas_draw_box(canvas, 0, 0, 128, 12);
    canvas_set_color(canvas, ColorWhite);
    char hdr[32];
    snprintf(hdr, sizeof(hdr), "Log [%lu entries]", (unsigned long)m->line_count);
    canvas_draw_str(canvas, 2, 9, hdr);
    canvas_set_color(canvas, ColorBlack);

    if(m->line_count == 0) {
        canvas_draw_str_aligned(canvas, 64, 36, AlignCenter, AlignCenter, "No packets yet");
    } else {
        for(uint32_t i = 0; i < LOG_ROWS; i++) {
            uint32_t idx = m->scroll + i;
            if(idx >= m->line_count) break;
            canvas_draw_str(canvas, 1, 12 + i * LOG_ROW_H + 10, m->lines[idx]);
        }
        if(m->line_count > LOG_ROWS) {
            elements_scrollbar(canvas, m->scroll, m->line_count);
        }
    }

    // Bottom buttons
    const char* btn_labels[] = {"[S]Save", "[C]Clear"};
    int x_pos[] = {0, 66};
    for(int i = 0; i < 2; i++) {
        if(m->cursor == (uint8_t)i) {
            canvas_draw_box(canvas, x_pos[i], 54, 62, 10);
            canvas_set_color(canvas, ColorWhite);
        }
        canvas_draw_str(canvas, x_pos[i] + 1, 63, btn_labels[i]);
        canvas_set_color(canvas, ColorBlack);
    }
}

static bool bt_spy_view_log_input(InputEvent* event, void* context) {
    BtSpyLogView* lv = context;

    if(event->type != InputTypeShort && event->type != InputTypeRepeat) return false;

    bool consumed = true;

    switch(event->key) {
    case InputKeyUp:
        with_view_model(
            lv->view,
            BtSpyLogModel * m,
            { if(m->scroll > 0) m->scroll--; },
            true);
        break;

    case InputKeyDown:
        with_view_model(
            lv->view,
            BtSpyLogModel * m,
            {
                if(m->line_count > LOG_ROWS && m->scroll < m->line_count - LOG_ROWS)
                    m->scroll++;
            },
            true);
        break;

    case InputKeyLeft:
        with_view_model(
            lv->view, BtSpyLogModel * m, { if(m->cursor > 0) m->cursor--; }, true);
        break;

    case InputKeyRight:
        with_view_model(
            lv->view, BtSpyLogModel * m, { if(m->cursor < 1) m->cursor++; }, true);
        break;

    case InputKeyOk: {
        uint8_t cur = 0;
        with_view_model(
            lv->view, BtSpyLogModel * m, { cur = m->cursor; }, false);
        BtSpyCustomEvent ce =
            (cur == 0) ? BtSpyCustomEventLogSave : BtSpyCustomEventLogClear;
        view_dispatcher_send_custom_event(lv->app->view_dispatcher, ce);
        break;
    }

    case InputKeyBack:
        view_dispatcher_send_custom_event(lv->app->view_dispatcher, BtSpyCustomEventLogBack);
        break;

    default:
        consumed = false;
        break;
    }

    return consumed;
}

BtSpyLogView* bt_spy_view_log_alloc(BtSpyApp* app) {
    BtSpyLogView* lv = malloc(sizeof(BtSpyLogView));
    lv->app          = app;
    lv->view         = view_alloc();
    view_set_context(lv->view, lv);
    view_allocate_model(lv->view, ViewModelTypeLocking, sizeof(BtSpyLogModel));
    view_set_draw_callback(lv->view, bt_spy_view_log_draw);
    view_set_input_callback(lv->view, bt_spy_view_log_input);
    return lv;
}

void bt_spy_view_log_free(BtSpyLogView* lv) {
    view_free(lv->view);
    free(lv);
}

View* bt_spy_view_log_get_view(BtSpyLogView* lv) {
    return lv->view;
}

void bt_spy_view_log_refresh(BtSpyLogView* lv,
                               const BtSpyPacket* log,
                               uint32_t count,
                               uint32_t head) {
    with_view_model(
        lv->view,
        BtSpyLogModel * m,
        {
            uint32_t total = count < BT_SPY_MAX_LOG ? count : BT_SPY_MAX_LOG;
            m->line_count  = total;
            m->scroll      = total > LOG_ROWS ? total - LOG_ROWS : 0;

            // Render newest `total` entries (ring buffer, newest at head-1)
            for(uint32_t i = 0; i < total; i++) {
                // Oldest first: index = (head - total + i) % BT_SPY_MAX_LOG
                uint32_t idx = (head + BT_SPY_MAX_LOG - total + i) % BT_SPY_MAX_LOG;
                const BtSpyPacket* p = &log[idx];

                char hex[32] = {0};
                uint8_t show = p->data_len < 8 ? p->data_len : 8;
                char* hp     = hex;
                for(uint8_t b = 0; b < show; b++) {
                    hp += snprintf(hp, hex + sizeof(hex) - hp, "%02X", p->data[b]);
                    if(b < show - 1) *hp++ = ' ';
                }
                snprintf(m->lines[i], BT_SPY_LOG_LINE, "[%s] %s",
                         p->type == BtSpyPacketTypeGatt ? "GATT" : "ADV ", hex);
            }
        },
        true);
}
