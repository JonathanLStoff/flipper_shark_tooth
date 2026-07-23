#pragma once

#include <gui/scene_manager.h>

typedef enum {
#define ADD_SCENE(prefix, name, id) BtSpyScene##id,
#include "bt_spy_scene_config.h"
#undef ADD_SCENE
    BtSpySceneNum,
} BtSpyScene;

extern const SceneManagerHandlers bt_spy_scene_handlers;

// Forward-declare every scene's three callbacks.
#define ADD_SCENE(prefix, name, id)                                     \
    void  prefix##_scene_##name##_on_enter(void*);                      \
    bool  prefix##_scene_##name##_on_event(void*, SceneManagerEvent);   \
    void  prefix##_scene_##name##_on_exit(void*);
#include "bt_spy_scene_config.h"
#undef ADD_SCENE
