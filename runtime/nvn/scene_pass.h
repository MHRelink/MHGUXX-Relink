// A scene can span several render passes. A depth prepass, the moving-object
// mask (partial channel writes) and menu models are not the scene colour.
// Keep identity tokens only, never dereference guest or renderer objects here.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t frame;
    uintptr_t color, depth;
    unsigned writes;
    bool translucent, closed;
} ScenePass;

static inline void scene_pass_begin(ScenePass *s, uint64_t frame, uintptr_t color, uintptr_t depth, bool eligible) {
    if (!eligible || !color || !depth) {
        *s = (ScenePass){0};
        return;
    }
    if (s->frame != frame || s->color != color || s->depth != depth)
        *s = (ScenePass){.frame = frame, .color = color, .depth = depth};
    s->translucent = false;
}

static inline void scene_pass_clear(ScenePass *s) {
    s->writes = 0;
    s->closed = false;
    s->translucent = false;
}

static inline void scene_pass_draw(ScenePass *s, unsigned channels, bool write_depth, bool blend) {
    if ((channels & 7) != 7) return;
    if (write_depth) s->writes++;
    else if (blend) s->translucent = true;
}

static inline bool scene_pass_ready(const ScenePass *s) {
    return s->color && s->translucent && s->writes >= 16;
}

// Decide before issuing a blend. The separate geometry queue keeps its late boundary.
static inline bool scene_filter_boundary(const ScenePass *s, unsigned channels, bool write_depth, bool blend) {
    return s && !s->closed && s->color && s->writes >= 16 && (channels & 7) == 7 && !write_depth && blend;
}

// In Bherna's Hub all translucent geometry can leave the frustum. The
// transition to a colour-only post pass also closes the opaque scene.
// Target switches sharing depth and attachment feedback are continuations.
static inline bool scene_filter_ready(const ScenePass *s, bool resolving, bool post) {
    return s && !resolving && s->color && s->writes >= 16 && (s->translucent || post);
}

// A post filter can wait for the last translucent batch even if the game
// alternates colour targets between groups of opaque draws. Keep accounting
// separate from the geometry queue so its injection point never changes.
typedef struct {
    uint64_t frame;
    ScenePass pair[8];
} SceneFilterPasses;

static inline ScenePass *scene_filter_begin(SceneFilterPasses *f, uint64_t frame, uintptr_t color, uintptr_t depth) {
    if (!color || !depth) return 0;
    if (f->frame != frame) *f = (SceneFilterPasses){.frame = frame};
    for (unsigned i = 0; i < 8; i++) {
        ScenePass *p = &f->pair[i];
        if (!p->color) scene_pass_begin(p, frame, color, depth, true);
        if (p->color == color && p->depth == depth) return p;
    }
    return 0;
}

static inline void scene_filter_clear(SceneFilterPasses *f, uintptr_t color, uintptr_t depth) {
    for (unsigned i = 0; i < 8; i++) {
        ScenePass *p = &f->pair[i];
        if ((color && p->color == color) || (depth && p->depth == depth)) scene_pass_clear(p);
    }
}
