#include "../bt_spy.h"
#include "../bt_spy_custom_event.h"
#include "../views/bt_spy_view_log.h"
#include "bt_spy_scene.h"

void bt_spy_scene_log_on_enter(void* context) {
    BtSpyApp* app = context;

    furi_mutex_acquire(app->log_mutex, FuriWaitForever);
    bt_spy_view_log_refresh(app->log_view, app->log, app->log_count, app->log_head);
    furi_mutex_release(app->log_mutex);

    view_dispatcher_switch_to_view(app->view_dispatcher, BtSpyViewLog);
}

bool bt_spy_scene_log_on_event(void* context, SceneManagerEvent event) {
    BtSpyApp* app = context;

    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case BtSpyCustomEventLogSave:
            bt_spy_save_log(app);
            return true;

        case BtSpyCustomEventLogClear:
            bt_spy_clear_log(app);
            furi_mutex_acquire(app->log_mutex, FuriWaitForever);
            bt_spy_view_log_refresh(app->log_view, app->log, app->log_count, app->log_head);
            furi_mutex_release(app->log_mutex);
            return true;

        case BtSpyCustomEventLogBack:
            scene_manager_previous_scene(app->scene_manager);
            return true;
        }
    }
    return false;
}

void bt_spy_scene_log_on_exit(void* context) {
    UNUSED(context);
}
