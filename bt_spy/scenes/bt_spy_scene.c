#include "bt_spy_scene.h"

// Three separate arrays, one per callback slot, generated from the config file.
// SceneManagerHandlers holds pointers to these arrays (not a per-scene struct).

#define ADD_SCENE(prefix, name, id) prefix##_scene_##name##_on_enter,
static const AppSceneOnEnterCallback bt_spy_on_enter_handlers[] = {
#include "bt_spy_scene_config.h"
};
#undef ADD_SCENE

#define ADD_SCENE(prefix, name, id) prefix##_scene_##name##_on_event,
static const AppSceneOnEventCallback bt_spy_on_event_handlers[] = {
#include "bt_spy_scene_config.h"
};
#undef ADD_SCENE

#define ADD_SCENE(prefix, name, id) prefix##_scene_##name##_on_exit,
static const AppSceneOnExitCallback bt_spy_on_exit_handlers[] = {
#include "bt_spy_scene_config.h"
};
#undef ADD_SCENE

const SceneManagerHandlers bt_spy_scene_handlers = {
    .on_enter_handlers = bt_spy_on_enter_handlers,
    .on_event_handlers = bt_spy_on_event_handlers,
    .on_exit_handlers  = bt_spy_on_exit_handlers,
    .scene_num         = BtSpySceneNum,
};
