// F1 settings bridge for Runtime Mods (C, no ImGui/Lua dependencies).
// runtime_mod.c binds a RmUiOps table at load; settings_panel.cpp only includes this header and
// links runtime_mod_ui.o, so the existing settings-panel test needs no game/Lua objects and
// zero-row pages stay byte-for-byte unchanged when no runtime mods are loaded.
#ifndef MHGU_RUNTIME_MOD_UI_H
#define MHGU_RUNTIME_MOD_UI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RM_UI_PAGE_MANAGE 100  // internal page for the Runtime Mods management/conflict subview
#define RM_UI_PAGE_LIST 101
#define RM_UI_PAGE_SETTINGS 102  // plus the loaded mod index, independent of draft load order
#define RM_UI_TEXT_MAX 128     // text setting value capacity (bytes incl. NUL)

enum {
    RM_UI_BOOL = 1,
    RM_UI_INT = 2,
    RM_UI_CHOICE = 3,
    RM_UI_ACTION = 4,
    RM_UI_HEADER = 5,
    RM_UI_TEXT = 6,
    RM_UI_FLOAT = 7,
    RM_UI_ORDER = 8,  // adjust by a signed row offset; applies on restart
    RM_UI_SETTING_GROUP = 9,  // collapsible heading in an individual mod's Settings view
};

typedef struct RmUiRow {
    char id[96];        // "rm.<modid>.<setting id>" (also used as the Row id)
    char title[200];
    char value[160];
    char help[512];
    int on, movable;    // RM_UI_ORDER switch and drag handle
    int settings_page;  // list rows only, zero if there are no options
    int kind;           // RM_UI_*
    int enabled, cold, menu, header, action;
    int nchoices, selected;
    char choices[8][96];
    double fmin, fmax, fstep, fdefault;  // RM_UI_FLOAT bounds, step and registered default
} RmUiRow;

typedef void (*RmUiEmit)(void *ctx, const RmUiRow *row);

typedef struct RmUiOps {
    void (*rows)(int page, int language, RmUiEmit emit, void *ctx);
    void (*adjust)(const char *row_id, int delta);
    void (*activate)(const char *row_id);
    void (*set_choice)(const char *row_id, int index);
    double (*get_float)(const char *row_id);
    void (*set_float)(const char *row_id, double value);
    const char *(*get_text)(const char *row_id);
    int (*set_text)(const char *row_id, const char *text);  // 0 ok, non-zero error
    int (*dirty)(void);
    int (*save)(void);              // 0: saved; non-zero: error
    int (*reset_page)(int page);    // 0: done
    void (*discard)(void);
    const char *(*last_error)(void);
} RmUiOps;

void rm_ui_bind(const RmUiOps *ops);  // runtime_mods_init; NULL unbinds (tests)

void rm_ui_rows(int page, int language, RmUiEmit emit, void *ctx);
void rm_ui_adjust(const char *row_id, int delta);
void rm_ui_activate(const char *row_id);
void rm_ui_set_choice(const char *row_id, int index);
double rm_ui_get_float(const char *row_id);
void rm_ui_set_float(const char *row_id, double value);
const char *rm_ui_get_text(const char *row_id);
int rm_ui_set_text(const char *row_id, const char *text);
int rm_ui_dirty(void);
int rm_ui_save(void);
int rm_ui_reset_page(int page);
void rm_ui_discard(void);
const char *rm_ui_last_error(void);

// Maps a manifest page name to the F1 page index; -1 if unknown.
// 0 display, 1 graphics, 2 controls, 3 multiplayer, 4 friends, 5 misc, 6 mods, 7 cheats, 8 menu, 9 touch.
int rm_ui_page_index(const char *name);

#ifdef __cplusplus
}
#endif
#endif
