#pragma once

#include "../bt_spy.h"
#include <gui/view.h>

BtSpyEmulateView* bt_spy_view_emulate_alloc(BtSpyApp* app);
void              bt_spy_view_emulate_free(BtSpyEmulateView* view);
View*             bt_spy_view_emulate_get_view(BtSpyEmulateView* view);

void bt_spy_view_emulate_set_state(BtSpyEmulateView* view,
                                    bool emulating,
                                    bool hidden,
                                    const BtSpyDevice* device);
void bt_spy_view_emulate_set_rx_count(BtSpyEmulateView* view, uint32_t count);
void bt_spy_view_emulate_set_save(BtSpyEmulateView* view, bool enabled);
