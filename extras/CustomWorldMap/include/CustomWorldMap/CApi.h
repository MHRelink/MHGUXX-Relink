#ifndef CUSTOM_WORLD_MAP_C_API_H
#define CUSTOM_WORLD_MAP_C_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(CWM_STATIC)
#  define CWM_EXPORT
#elif defined(_WIN32)
#  if defined(CWM_BUILD_DLL)
#    define CWM_EXPORT __declspec(dllexport)
#  else
#    define CWM_EXPORT __declspec(dllimport)
#  endif
#else
#  define CWM_EXPORT __attribute__((visibility("default")))
#endif

#define CWM_C_API_VERSION 1u

typedef struct CwmDestinationBasicV1 {
    const char* destination_id;
    const char* provider_id;
    const char* display_name;
    const char* description;
    uint32_t destination_type;       /* 0=Vanilla, 1=CustomVillage, 2=CustomGatheringHub, 3=StandaloneScene */
    float map_x;
    float map_y;
    const char* icon_asset_path;
    const char* target_village_id;
    const char* target_gathering_hub_id;
    const char* target_scene_id;
    uint8_t retail_location_id;
    const char* spawn_point_id;
    uint32_t visibility_policy;      /* 0=Always, 1=WhenUnlocked, 2=LockedPlaceholder, 3=Hidden */
} CwmDestinationBasicV1;

typedef struct CwmApiV1 {
    uint32_t size;    /* sizeof(CwmApiV1) */
    uint32_t version; /* CWM_C_API_VERSION */

    /* Lifecycle */
    int32_t (*is_initialized)(void);

    /* Provider management */
    int32_t (*register_provider)(const char* provider_id, const char* display_name, const char* version);
    int32_t (*unregister_provider)(const char* provider_id);
    int32_t (*has_provider)(const char* provider_id);
    uint32_t (*provider_count)(void);

    /* Destination registry */
    int32_t (*register_destination_basic)(const CwmDestinationBasicV1* desc);
    int32_t (*unregister_destination)(const char* destination_id, const char* provider_id);
    int32_t (*has_destination)(const char* destination_id);
    uint32_t (*destination_count)(void);
    int32_t (*set_destination_visibility)(const char* destination_id, uint32_t visibility_policy, const char* provider_id);
    int32_t (*set_destination_unlocked)(const char* destination_id, int32_t unlocked, const char* provider_id);

    /* Travel API */
    int32_t (*request_travel)(const char* destination_id, const char* spawn_point_id);
    int32_t (*cancel_travel)(const char* reason);
    int32_t (*attempt_recovery)(void);
    uint32_t (*get_travel_state)(void);

    /* Condition state helpers */
    void (*mark_village_visited)(const char* village_or_dest_id);
    void (*trigger_story_event)(const char* event_id);

    /* Diagnostics */
    const char* (*error_to_string)(int32_t error_code);
    const char* (*travel_state_to_string)(uint32_t state);
    const char* (*get_last_error)(void);
} CwmApiV1;

typedef const CwmApiV1* (*CwmGetApiV1Fn)(void);

CWM_EXPORT const CwmApiV1* cwm_get_api_v1(void);

#ifdef __cplusplus
}
#endif

#endif /* CUSTOM_WORLD_MAP_C_API_H */
