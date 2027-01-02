#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvn/maxwell/shader.h"
#include "nvn/vulkan/mod_shaders.h"

int main(int argc, char **argv) {
    assert(argc == 2);
    char path[512];
    uint64_t id = UINT64_C(0x0011223344556677);
    const char *stock = "#version 460\nlayout(location=0) out vec4 c0;\nvoid main() { c0=vec4(0.5); }\n";
    assert(!rm_shader_enabled());
    assert(!rm_scene_filter());
    assert(!rm_shader_find(STAGE_FRAGMENT, id));
    snprintf(path, sizeof path, "%s/first", argv[1]);
    rm_shader_load("first", path);
    assert(rm_scene_filter() && !strcmp(rm_scene_filter()->owner, "first"));
    assert(strstr(rm_scene_filter()->half, "inputImage"));
    assert(rm_scene_filter()->normal && strstr(rm_scene_filter()->normal, "sceneDepth"));
    assert(rm_scene_filter()->opaque);
    assert(rm_scene_filter()->environment && strstr(rm_scene_filter()->environment,"env.light"));
    assert(rm_scene_filter()->probes && strstr(rm_scene_filter()->probes,"envTest"));
    const RmShader *material = rm_shader_find(STAGE_FRAGMENT, id + 2);
    assert(material && material->environment && material->after);
    assert(!rm_shader_find(STAGE_VERTEX, id + 2));
    assert(rm_scene_filter()->post && strstr(rm_scene_filter()->post, "scene.p"));
    assert(rm_shader_enabled());
    const RmShader *edit = rm_shader_find(STAGE_FRAGMENT, id);
    assert(edit && edit->after && !strcmp(edit->owner, "first"));
    char *after = rm_shader_wrap(stock, edit);
    assert(after && !strncmp(after, "#version 460\n", 13));
    assert(strstr(after, "void relink_stock_main() { c0=vec4(0.5); }"));
    assert(strstr(after, "void main() { relink_stock_main(); relink_shader(); }"));
    free(after);
    assert(!rm_shader_wrap("#version 460\n", edit));

    const RmShader *vertex = rm_shader_find(STAGE_VERTEX, id);
    const RmShader *compute = rm_shader_find(STAGE_COMPUTE, id);
    assert(vertex && !vertex->after && compute && compute->after);
    assert(!rm_shader_find(STAGE_FRAGMENT, id + 1));
    snprintf(path, sizeof path, "%s/second", argv[1]);
    rm_shader_load("second", path);
    // A mix shader without a half shader cannot take over a pair.
    assert(!strcmp(rm_scene_filter()->owner, "first") && strstr(rm_scene_filter()->mix, "vec4(0.0)"));
    assert(rm_scene_filter()->normal && rm_scene_filter()->post);
    edit = rm_shader_find(STAGE_FRAGMENT, id);
    assert(edit && !edit->after && !strcmp(edit->owner, "second"));
    assert(rm_shader_find(STAGE_VERTEX, id) == vertex);
    char *replacement = rm_shader_wrap(stock, edit);
    assert(replacement && strstr(replacement, "void main() { relink_shader(); }"));
    assert(strstr(replacement, "c0 = vec4(1.0)"));
    free(replacement);
    puts("shader modes, stage selectors and precedence passed");
}
