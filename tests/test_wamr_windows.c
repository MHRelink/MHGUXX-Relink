// Windows WAMR regression. The host loads a mod on one thread, then calls it
// from a game thread. The two calls deliberately do not overlap.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>

#include "wasm_export.h"

// Implementation under test, declared in WAMR's platform_api_vmcore.h.
extern unsigned char *os_thread_get_stack_boundary(void);

// (module (func (export "probe") (result i32) i32.const 42))
static unsigned char code[] = {
    0, 97, 115, 109, 1, 0, 0, 0, 1, 5, 1, 96, 0, 1, 127, 3, 2, 1, 0,
    7, 9, 1, 5, 'p', 'r', 'o', 'b', 'e', 0, 0, 10, 6, 1, 4, 0, 65, 42, 11
};

static int invoke(wasm_module_inst_t inst) {
    // Checking the result alone can miss the regression when Windows happens
    // to place the worker's stack above the initial thread's stack.
    MEMORY_BASIC_INFORMATION stack;
    unsigned char *boundary = os_thread_get_stack_boundary();
    if (!VirtualQuery(&boundary, &stack, sizeof stack)) return 1;
    int own = (uintptr_t)boundary >= (uintptr_t)stack.AllocationBase &&
              (uintptr_t)boundary < (uintptr_t)&boundary;

    wasm_exec_env_t env = wasm_runtime_create_exec_env(inst, 64 * 1024);
    if (!env) return 1;
    wasm_function_inst_t fn = wasm_runtime_lookup_function(inst, "probe");
    uint32_t argv[1] = {0};
    int called = fn && wasm_runtime_call_wasm(env, fn, 0, argv);
    const char *error = wasm_runtime_get_exception(inst);
    printf("WAMR thread stack: own=%d result=%u exception=%s\n", own, argv[0], error ? error : "none");
    int failed = !own || !called || argv[0] != 42 || error;
    wasm_runtime_destroy_exec_env(env);
    return failed;
}

static DWORD WINAPI worker(void *inst) {
    if (!wasm_runtime_init_thread_env()) return 1;
    int failed = invoke(inst);
    wasm_runtime_destroy_thread_env();
    return failed;
}

int main(void) {
    char error[256] = {0};
    if (!wasm_runtime_init()) return 1;
    wasm_module_t mod = wasm_runtime_load(code, sizeof code, error, sizeof error);
    wasm_module_inst_t inst = mod ? wasm_runtime_instantiate(mod, 64 * 1024, 0, error, sizeof error) : NULL;
    DWORD failed = 1;
    if (!inst) {
        fprintf(stderr, "WAMR probe init: %s\n", error);
    } else if (!invoke(inst)) {
        HANDLE thread = CreateThread(NULL, 0, worker, inst, 0, NULL);
        if (thread) {
            if (WaitForSingleObject(thread, INFINITE) != WAIT_OBJECT_0) return 1;
            if (!GetExitCodeThread(thread, &failed)) failed = 1;
            CloseHandle(thread);
        }
    }
    if (inst) wasm_runtime_deinstantiate(inst);
    if (mod) wasm_runtime_unload(mod);
    wasm_runtime_destroy();
    return failed ? 1 : 0;
}
