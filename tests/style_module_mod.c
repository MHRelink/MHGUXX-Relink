#include "style_module_fixture.h"
#ifdef __wasm__
#include "rmod_wasm.h"
#define submit(ptr, n) rm_register_style_module_v1(style_json, sizeof style_json - 1, ptr, n)
RM_EXPORT("rmod_init") int rmod_init(void) {
    if (submit(0, sizeof style_code) != -1) return -1;
#else
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_lookup.h"
#define submit(ptr, n) send_style(api, style_json, sizeof style_json - 1, ptr, n)
RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    RmNativeRegisterStyleModuleV1 send_style = (RmNativeRegisterStyleModuleV1)
        rm_native_lookup(api, "rm_native_register_style_module_v1");
    if (!send_style) return -1;
#endif
    if (submit(style_code, 4) != -1 || submit(style_code, sizeof style_code) ||
        submit(style_code, sizeof style_code) != -1) return -1;
    style_code[0] = 0;  // drain must see the original bytes
    return 0;
}
