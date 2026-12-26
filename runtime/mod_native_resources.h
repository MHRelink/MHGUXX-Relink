// Optional native Runtime Mod exports. Resolve them on the host executable.
#pragma once
#include <stdint.h>

typedef struct RmGuestArenaStats {
    uint32_t size, version;
    uint32_t live_bytes, live_blocks;
    uint32_t reusable_bytes, free_blocks, largest_free;
} RmGuestArenaStats;

// Set size and version=1 before calling. Returns 0 on success, -1 for an
// unsupported version or a short buffer. Byte counts include 64-byte rounding.
// Reusable bytes exclude any unallocated space in the shared HLE heap.
typedef int (*RmNativeGuestArenaStatsFn)(RmGuestArenaStats *out);

typedef struct {
    uint32_t size, version;
    const char *mod_id, *name;
    uint32_t abi, min_size;
} RmInterfaceQuery;

// Each provider-defined table starts with this header. The ABI is specific
// to the interface name. Size lets consumers request a compatible prefix.
typedef struct { uint32_t size, abi; } RmInterfaceHeader;

// Resolve rm_native_query_interface on the host. Set size and version=1.
// Call on the game thread. The returned table is borrowed from an active
// provider. Use it synchronously and look it up again for future calls.
typedef const RmInterfaceHeader *(*RmNativeQueryInterfaceFn)(const RmInterfaceQuery *query);

// Providers opt in by exporting rmod_query_interface with this signature.
// The query itself only selects a static, immutable table or returns NULL.
typedef const RmInterfaceHeader *(*RmProviderQueryFn)(const char *name, uint32_t abi);
