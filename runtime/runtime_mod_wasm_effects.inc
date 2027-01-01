// Only the guest export protocol lives here. Playback and ownership are shared with Lua.
// Reject a malformed optional export without invoking a mismatched signature.
static wasm_function_inst_t fx_export(RmWasm *w, const char *name, int completion) {
    wasm_function_inst_t fn = wasm_runtime_lookup_function(w->inst, name);
    if (!fn || wasm_func_get_param_count(fn, w->inst) != (uint32_t)completion ||
        wasm_func_get_result_count(fn, w->inst) != (uint32_t)!completion) return NULL;
    wasm_valkind_t type;
    if (completion) wasm_func_get_param_types(fn, w->inst, &type);
    else wasm_func_get_result_types(fn, w->inst, &type);
    return type == WASM_I32 ? fn : NULL;
}

static void fx_init(RmWasm *w) {
    if (!rm_script_fx_available()) return;
    wasm_function_inst_t get = fx_export(w, "rmod_fx_port_v1", 0);
    if (!get) return;
    uint32_t argv[4] = {0};
    char err[256];
    if (wasm_invoke(w, get, 0, argv, NULL, err, sizeof err) || !argv[0] || (argv[0] & 3)) return;
    RmFxPortV1 *port = wasm_buffer(w, argv[0], sizeof *port);
    if (!port || port->size != sizeof *port || port->abi != RM_FX_ABI_V1) return;
    uint32_t n = port->file_count;
    const void *files = n && n <= RM_FX_FILES && !(port->files & 3)
                            ? wasm_buffer(w, port->files, n * sizeof(RmFxFileV1)) : NULL;
    if (rm_script_fx_load(w->owner, files, n, NULL, &port->reply) <= 0) return;
    w->fx_offset = argv[0];
    w->fx_complete = fx_export(w, "rmod_fx_complete_v1", 1);
}

// A frame or receipt trap may follow memory.grow. Always re-resolve the port.
static void fx_trap(RmWasm *w) {
    rm_script_fx_disable(w->owner);
    rm_script_fx_batch(w->owner, wasm_buffer(w, w->fx_offset, sizeof(RmFxPortV1)));
}

static int fx_flush(RmWasm *w, char *err, size_t errsz) {
    RmFxPortV1 *port = wasm_buffer(w, w->fx_offset, sizeof *port);
    uint32_t ack = rm_script_fx_batch(w->owner, port);
    // No lock or guest pointer retained across the optional completion call.
    if (ack && w->fx_complete && wasm_call(w, w->fx_complete, ack, NULL, err, errsz)) {
        fx_trap(w);
        return -1;
    }
    return 0;
}
