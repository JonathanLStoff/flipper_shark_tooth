#pragma once

#include "../bt_spy.h"
#include <gui/view.h>

BtSpyDeviceView* bt_spy_view_device_alloc(BtSpyApp* app);
void             bt_spy_view_device_free(BtSpyDeviceView* view);
View*            bt_spy_view_device_get_view(BtSpyDeviceView* view);
void             bt_spy_view_device_set(BtSpyDeviceView* view, const BtSpyDevice* device);
