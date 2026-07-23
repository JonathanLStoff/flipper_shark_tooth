#pragma once

#include "../bt_spy.h"
#include <gui/view.h>

BtSpyLogView* bt_spy_view_log_alloc(BtSpyApp* app);
void          bt_spy_view_log_free(BtSpyLogView* view);
View*         bt_spy_view_log_get_view(BtSpyLogView* view);

void bt_spy_view_log_refresh(BtSpyLogView* view,
                              const BtSpyPacket* log,
                              uint32_t count,
                              uint32_t head);
