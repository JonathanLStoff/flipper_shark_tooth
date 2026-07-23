#include "../bt_spy.h"
#include "../bt_spy_custom_event.h"
#include "../views/bt_spy_view_device.h"
#include "bt_spy_scene.h"

void bt_spy_scene_device_info_on_enter(void* context) {
    BtSpyApp* app = context;

    furi_mutex_acquire(app->devices_mutex, FuriWaitForever);
    BtSpyDevice* dev = &app->devices[app->selected_idx];
    bt_spy_view_device_set(app->device_view, dev);
    furi_mutex_release(app->devices_mutex);

    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewDeviceInfo);
}

bool bt_spy_scene_device_info_on_event(void* context, SceneManagerEvent event) {
    BtSpyApp* app = context;

    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case BtSpyCustomEventDeviceInfoEmulate:
            scene_manager_next_scene(app->scene_manager, BtSpySceneEmulate);
            return true;

        case BtSpyCustomEventDeviceInfoBack:
            scene_manager_previous_scene(app->scene_manager);
            return true;
        }
    }
    return false;
}

void bt_spy_scene_device_info_on_exit(void* context) {
    UNUSED(context);
}
