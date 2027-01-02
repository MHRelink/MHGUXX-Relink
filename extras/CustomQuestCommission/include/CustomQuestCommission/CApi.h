#ifndef CUSTOM_QUEST_COMMISSION_C_API_H
#define CUSTOM_QUEST_COMMISSION_C_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(CQC_STATIC)
#  define CQC_EXPORT
#elif defined(_WIN32)
#  if defined(CQC_BUILD_DLL)
#    define CQC_EXPORT __declspec(dllexport)
#  else
#    define CQC_EXPORT __declspec(dllimport)
#  endif
#else
#  define CQC_EXPORT __attribute__((visibility("default")))
#endif

#define CQC_C_API_VERSION 1u

typedef struct CqcApiV1 {
    uint32_t size;    /* sizeof(CqcApiV1) */
    uint32_t version; /* CQC_C_API_VERSION */

    /* Lifecycle */
    int32_t (*is_initialized)(void);
    uint32_t (*get_lifecycle_phase)(void);

    /* Provider management */
    int32_t (*register_provider)(const char* provider_id, const char* display_name, const char* version);
    int32_t (*unregister_provider)(const char* provider_id);
    int32_t (*has_provider)(const char* provider_id);
    uint32_t (*provider_count)(void);

    /* Quest management */
    int32_t (*register_quest_basic)(const char* quest_id,
                                    const char* provider_id,
                                    const char* display_name,
                                    const char* description,
                                    uint32_t category,
                                    uint32_t quest_type,
                                    uint8_t stars,
                                    uint8_t map_id,
                                    uint32_t native_quest_id,
                                    uint32_t reward_zenny,
                                    int32_t always_unlocked);
    int32_t (*unregister_quest)(const char* quest_id, const char* provider_id);
    int32_t (*update_quest_description)(const char* quest_id,
                                        const char* display_name,
                                        const char* description,
                                        const char* provider_id);
    int32_t (*has_quest)(const char* quest_id);
    uint32_t (*quest_count)(void);
    int32_t (*get_quest_state)(const char* quest_id);
    int32_t (*accept_quest)(const char* quest_id);
    int32_t (*start_quest)(const char* quest_id);
    int32_t (*cancel_quest)(const char* quest_id, const char* reason);

    /* Commission management */
    int32_t (*register_commission_basic)(const char* commission_id,
                                         const char* provider_id,
                                         const char* issuer_npc_id,
                                         const char* display_name,
                                         const char* description,
                                         uint32_t commission_type,
                                         const char* linked_quest_id,
                                         const char* prerequisite_commission_id,
                                         uint32_t reward_zenny,
                                         int32_t always_available);
    int32_t (*unregister_commission)(const char* commission_id, const char* provider_id);
    int32_t (*has_commission)(const char* commission_id);
    uint32_t (*commission_count)(void);
    int32_t (*get_commission_state)(const char* commission_id);
    int32_t (*accept_commission)(const char* commission_id, const char* issuer_npc_id);
    int32_t (*report_commission)(const char* commission_id, const char* issuer_npc_id);
    int32_t (*cancel_commission)(const char* commission_id, const char* reason);
    int32_t (*get_npc_dialogue_state)(const char* npc_id);

    /* Persistence */
    int32_t (*save_progress)(uint8_t slot);
    int32_t (*load_progress)(uint8_t slot);

    /* Diagnostics */
    const char* (*error_to_string)(int32_t error_code);
    const char* (*get_last_error)(void);
} CqcApiV1;

typedef const CqcApiV1* (*CqcGetApiV1Fn)(void);

CQC_EXPORT const CqcApiV1* cqc_get_api_v1(void);

#ifdef __cplusplus
}
#endif

#endif /* CUSTOM_QUEST_COMMISSION_C_API_H */
