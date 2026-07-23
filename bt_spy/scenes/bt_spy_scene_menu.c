#include "../bt_spy.h"
#include "../bt_spy_custom_event.h"
#include "bt_spy_scene.h"

typedef enum {
    MenuIndexScan = 0,
    MenuIndexSharkos,
    MenuIndexLog,
} MenuIndex;

static void bt_spy_menu_callback(void* context, uint32_t index) {
    BtSpyApp* app = context;
    switch(index) {
    case MenuIndexScan:
        view_dispatcher_send_custom_event(app->view_dispatcher, BtSpyCustomEventMenuScan);
        break;
    case MenuIndexSharkos:
        view_dispatcher_send_custom_event(app->view_dispatcher, BtSpyCustomEventMenuSharkos);
        break;
    case MenuIndexLog:
        view_dispatcher_send_custom_event(app->view_dispatcher, BtSpyCustomEventMenuLog);
        break;
    }
}

void bt_spy_scene_menu_on_enter(void* context) {
    BtSpyApp* app = context;
    submenu_reset(app->submenu);
    submenu_set_header(app->submenu, "BT Spy v1.0");
    submenu_add_item(app->submenu, "Scan & Emulate", MenuIndexScan, bt_spy_menu_callback, app);
    submenu_add_item(
        app->submenu, "SharkOS (WiFi)", MenuIndexSharkos, bt_spy_menu_callback, app);
    submenu_add_item(app->submenu, "Packet Log", MenuIndexLog, bt_spy_menu_callback, app);
    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewMenu);
}

bool bt_spy_scene_menu_on_event(void* context, SceneManagerEvent event) {
    BtSpyApp* app = context;
    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case BtSpyCustomEventMenuScan:
            scene_manager_next_scene(app->scene_manager, BtSpySceneScan);
            return true;
        case BtSpyCustomEventMenuSharkos:
            scene_manager_next_scene(app->scene_manager, BtSpySceneSharkos);
            return true;
        case BtSpyCustomEventMenuLog:
            scene_manager_next_scene(app->scene_manager, BtSpySceneLog);
            return true;
        }
    }
    return false;
}

void bt_spy_scene_menu_on_exit(void* context) {
    BtSpyApp* app = context;
    submenu_reset(app->submenu);
}
