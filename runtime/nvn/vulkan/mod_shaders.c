#include "mod_shaders.h"
#include "../maxwell/shader.h"
#include "../../log.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

enum { MAX_RULES = 1024, MAX_SOURCE = 256 * 1024 };
typedef struct {
    uint64_t hash;
    int stage;
    RmShader edit;
} ShaderRule;
static ShaderRule rules[MAX_RULES];
static size_t n_rules;

static bool rule_name(const char *name, ShaderRule *rule) {
    if (strspn(name, "0123456789abcdef") != 16 || name[16] != '.') return false;
    rule->hash = strtoull(name, NULL, 16);
    if (!rule->hash) return false;
    const char *stage = name + 17;
    if (!strncmp(stage, "vert.", 5)) rule->stage = STAGE_VERTEX;
    else if (!strncmp(stage, "frag.", 5)) rule->stage = STAGE_FRAGMENT;
    else if (!strncmp(stage, "comp.", 5)) rule->stage = STAGE_COMPUTE;
    else return false;
    const char *mode = stage + 5;
    rule->edit.environment = rule->stage == STAGE_FRAGMENT && !strcmp(mode, "env.glsl");
    rule->edit.after = rule->edit.environment || !strcmp(mode, "after.glsl");
    return rule->edit.after || !strcmp(mode, "replace.glsl");
}

static char *read_source(const char *dir, const char *name) {
    char path[4096];
    int length = snprintf(path, sizeof path, "%s/%s", dir, name);
    if (length < 0 || (size_t)length >= sizeof path) return NULL;
    struct stat info;
    if (stat(path, &info) || !S_ISREG(info.st_mode)) return NULL;
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    char *source = NULL;
    if (!fseek(file, 0, SEEK_END)) {
        long size = ftell(file);
        if (size > 0 && size <= MAX_SOURCE && !fseek(file, 0, SEEK_SET)) {
            source = malloc((size_t)size + 1);
            if (source && (fread(source, 1, (size_t)size, file) != (size_t)size ||
                           memchr(source, 0, (size_t)size))) {
                free(source);
                source = NULL;
            }
            if (source) source[size] = '\0';
        }
    }
    fclose(file);
    return source;
}

static RmSceneFilter filter;
const RmSceneFilter *rm_scene_filter(void) { return filter.owner ? &filter : NULL; }

static void load_scene_filter(const char *id, const char *dir) {
    char *half = read_source(dir, "scene.half.glsl");
    char *mix = read_source(dir, "scene.mix.glsl");
    if (!half && !mix) return;
    char *owner = strdup(id);
    if (!owner || !half || !mix) {
        rt_log("[shader-mod] %s: need both scene.half.glsl and scene.mix.glsl\n", id);
        free(half);
        free(mix);
        free(owner);
        return;
    }
    if (filter.owner) rt_log("[shader-mod] %s overrides scene filter from %s\n", id, filter.owner);
    free((void *)filter.owner);
    free((void *)filter.half);
    free((void *)filter.mix);
    free((void *)filter.normal);
    free((void *)filter.post);
    free((void *)filter.environment);
    free((void *)filter.probes);
    static const char marker[] = "#define RELINK_FILTER_OPAQUE 1";
    const size_t len = sizeof marker - 1;
    bool early = !strncmp(half, marker, len) && (half[len] == '\r' || half[len] == '\n');
    filter = (RmSceneFilter){owner, half, mix, read_source(dir, "scene.normal.glsl"),
                            read_source(dir, "scene.post.glsl"), early,
                            read_source(dir, "scene.environment.glsl"), read_source(dir, "scene.probes.glsl")};
    rt_log("[shader-mod] %s registered scene filter\n", id);
}

void rm_shader_load(const char *id, const char *directory) {
    char dir[4096];
    int length = snprintf(dir, sizeof dir, "%s/shaders", directory);
    if (length < 0 || (size_t)length >= sizeof dir) return;
    DIR *folder = opendir(dir);
    if (!folder) return;
    load_scene_filter(id, dir);
    struct dirent *item;
    while ((item = readdir(folder))) {
        ShaderRule rule = {0};
        if (!rule_name(item->d_name, &rule)) continue;
        if (rule.edit.environment && (!filter.environment || !filter.owner || strcmp(filter.owner, id))) continue;
        ShaderRule *slot = NULL;
        for (size_t i = 0; i < n_rules; ++i) {
            if (rules[i].hash == rule.hash && rules[i].stage == rule.stage) {
                slot = &rules[i];
                break;
            }
        }
        // A material enhancement is optional. Never evict another mod's explicit stage.
        if (slot && rule.edit.environment && !slot->edit.environment) continue;
        // If a mod supplies both modes for one stage, replace takes precedence.
        if (slot && !strcmp(slot->edit.owner, id) && !slot->edit.after) continue;
        char *source = read_source(dir, item->d_name);
        if (!source || (!slot && n_rules == MAX_RULES)) {
            rt_log("[shader-mod] %s: cannot load %s (file or rule limit)\n", id, item->d_name);
            free(source);
            continue;
        }
        rule.edit.owner = strdup(id);
        rule.edit.source = source;
        if (!rule.edit.owner) {
            free(source);
            continue;
        }
        if (!slot) slot = &rules[n_rules++];
        else {
            if (strcmp(slot->edit.owner, id))
                rt_log("[shader-mod] %s overrides %s for %s\n", id, slot->edit.owner, item->d_name);
            free((void *)slot->edit.owner);
            free((void *)slot->edit.source);
        }
        *slot = rule;
        rt_log("[shader-mod] %s registered %s\n", id, item->d_name);
    }
    closedir(folder);
}

bool rm_shader_enabled(void) { return n_rules > 0; }

const RmShader *rm_shader_find(int stage, uint64_t hash) {
    for (size_t i = 0; i < n_rules; ++i)
        if (rules[i].stage == stage && rules[i].hash == hash) {
            const RmShader *e = &rules[i].edit;
            if (e->environment && (!filter.environment || strcmp(e->owner, filter.owner))) return NULL;
            return e;
        }
    return NULL;
}

char *rm_shader_wrap(const char *stock, const RmShader *edit) {
    static const char entry[] = "\nvoid main()";
    static const char rename[] = "\nvoid relink_stock_main()";
    const char *main = strstr(stock, entry);
    if (!main) return NULL;
    size_t prefix = (size_t)(main - stock);
    const char *body = main + sizeof entry - 1;
    const char *call = edit->after ? "relink_stock_main(); " : "";
    size_t size = strlen(stock) + strlen(edit->source) + 144;
    char *source = malloc(size);
    if (!source) return NULL;
    int length = snprintf(source, size, "%.*s%s%s\n#line 1 1\n%s\n#line 1 2\nvoid main() { %srelink_shader(); }\n",
                          (int)prefix, stock, rename, body, edit->source, call);
    if (length >= 0 && (size_t)length < size) return source;
    free(source);
    return NULL;
}
