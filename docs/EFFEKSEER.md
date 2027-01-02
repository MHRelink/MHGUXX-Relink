# Optional Effekseer Vulkan backend

This experimental backend is opt-in on Windows x64, Linux, and Android for trusted local Native Runtime Mods.
The normal build has no Effekseer dependency. The playback API is resolved by name and
leaves the existing `RmHostApi` layout unchanged. No effect pack, gameplay hook or
automatic effect replacement is installed.

## Build in UCRT64

Start with a working Windows build environment for Relink, plus CMake, Ninja, Git,
Python 3, GNU make, g++ and nm. Extract the official **EffekseerForCpp 1.80.8**
[release](https://github.com/effekseer/Effekseer/releases/tag/1808) outside this repository.
The pinned asset is `EffekseerForCpp1.80.8.zip` (6,201,082 bytes, SHA-256
`4206c2b3704fee9f84331e18c7f80d061f7989910b1fada82c7857b2b5efc035`, matching the release's
`SHA256SUMS`). Check it before extracting, and extract it byte-for-byte: do not re-save
files or convert line endings (the build helper pins the raw tree; see
[SDK pin and trust boundary](#sdk-pin-and-trust-boundary)). Use short paths without spaces
in make variables. From the repository root, adjust the first two paths to point at your
SDK and a fresh directory for its static libraries.

```sh
sdk=../EffekseerForCpp1.80.8
libs=../efk-vulkan-1808
cmake -G Ninja -S "$sdk" -B "$libs" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_CXX_FLAGS="-include algorithm -Wno-error=unknown-pragmas" \
  -DBUILD_VULKAN=ON -DBUILD_VULKAN_COMPILER=OFF -DBUILD_EXAMPLES=OFF -DUSE_OPENAL=OFF -DUSE_DSOUND=OFF -DUSE_XAUDIO2=OFF \
  -DBUILD_DX9=OFF -DBUILD_DX11=OFF -DBUILD_DX12=OFF -DBUILD_GL=OFF -DBUILD_SHARED_LIBS=OFF
cmake --build "$libs" --parallel 4 --target Effekseer EffekseerRendererCommon EffekseerRendererLLGI EffekseerRendererVulkan LLGI
make -j4 EFFEKSEER=1 EFK_SDK="$sdk" EFK_BUILD="$libs" effects-objects
make -j4 EFFEKSEER=1 EFK_SDK="$sdk" EFK_BUILD="$libs" build-efk/mhguxx-relink.exe
```

The optional build defaults to `obj-efk/` and `build-efk/`. Keep these separate from
`obj/` and `build/`, including when overriding the output directories. Rebuild in new
directories when changing the SDK or toolchain. The last command builds the host only.
The usual Relink requirements still apply to building the game library and running the game.
Omit `EFFEKSEER=1` to return to the regular build.

## Build on Linux

The same pinned **EffekseerForCpp 1.80.8** source tree builds on Linux with `clang`/`clang++`,
CMake, Ninja and Vulkan headers (`libvulkan` / `vulkan-headers` + `libxcb` headers for LLGI):

```sh
sdk=../EffekseerForCpp1.80.8
libs=../efk-vulkan-1808-linux
cmake -G Ninja -S "$sdk" -B "$libs" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_FLAGS="-include algorithm -DVK_USE_PLATFORM_XCB_KHR= -Wno-error=unknown-pragmas" \
  -DBUILD_VULKAN=ON -DBUILD_VULKAN_COMPILER=OFF -DBUILD_EXAMPLES=OFF -DUSE_OPENAL=OFF -DUSE_DSOUND=OFF -DUSE_XAUDIO2=OFF \
  -DBUILD_DX9=OFF -DBUILD_DX11=OFF -DBUILD_DX12=OFF -DBUILD_GL=OFF -DBUILD_SHARED_LIBS=OFF
cmake --build "$libs" --parallel "$(nproc)" --target Effekseer EffekseerRendererCommon EffekseerRendererLLGI EffekseerRendererVulkan LLGI
make -j"$(nproc)" EFFEKSEER=1 EFK_SDK="$sdk" EFK_BUILD="$libs" effects-objects
make -j"$(nproc)" EFFEKSEER=1 EFK_SDK="$sdk" EFK_BUILD="$libs" build-efk/mhguxx-relink
```

`-DVK_USE_PLATFORM_XCB_KHR=` ensures `<vulkan/vulkan.h>` and `<vulkan/vulkan.hpp>` see the
same platform macro in LLGI without modifying the pinned SDK tree. On Linux ELF, the six
effects units compile with `-fvisibility=hidden` while `api.h` / `mod_native_effects.h` mark
only `rm_native_effects_v1` and the 17 `fxlab*` entry points with default visibility, and
`-Wl,--exclude-libs,ALL` keeps symbols from the five static archives private.

## Android cross-build

Start with the [Android toolchain](research/android.md) and the same verified
EffekseerForCpp source tree as above. Use a standalone [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers/tree/v1.4.370)
checkout (tested with v1.4.370). Point to its `include` folder containing both
`vulkan/` and `vk_video/`. Keep host toolchain headers out of the NDK search path.
No desktop Vulkan library or prebuilt `EFK_BUILD` is needed.

```sh
abi=arm64-v8a             # or x86_64 for the emulator
export EFK_SDK="$sdk"
export EFK_VULKAN_HEADERS=/path/to/Vulkan-Headers/include
make -j4 PLATFORM=android ABI="$abi" EFFEKSEER=1 effects-objects
make -j4 PLATFORM=android ABI="$abi" EFFEKSEER=1 build-android-efk/lib/"$abi"/libmain.so
# With the normal Android game inputs, use the same options with the apk target.
```

The SDK is cross-compiled with CMake and Ninja under `obj-android-efk/<abi>/effects/`
after source validation. `EFK_JOBS` sets the inner build's parallelism (default 4).
Use fresh object directories when switching NDKs, SDKs or Vulkan headers. Keep
`NDEBUG` consistent across the renderer and SDK. Vulkan-Hpp's dynamic dispatcher
has a different layout in debug builds. Both the C entry points and Vulkan-Hpp
use the driver's existing instance and device, including when a custom driver
is selected. The normal Android build still uses `obj-android` and `build-android`.
The opt-in APK and its native libraries stay under `build-android-efk`.

To check for ABI or packaging regressions, build both hosts with the same NDK
and options. Set `LLVM` to the NDK toolchain's prebuilt `bin` directory.

```sh
make -j4 PLATFORM=android ABI="$abi" EFFEKSEER=0 build-android/lib/"$abi"/libmain.so
python3 tools/check_android_effects.py --readelf "$LLVM/llvm-readelf" \
  build-android/lib/"$abi"/libmain.so build-android-efk/lib/"$abi"/libmain.so
```

The check compares exported symbol names and types against the stock library and
the Windows playback list, checks 16 KiB load-segment alignment, and rejects
new shared dependencies or direct Vulkan imports. Also check the signed APK with
`zipalign -c -P 16 4` and `apksigner verify`. The probe below can distinguish
a missing backend from an empty bank on device. Neither check proves rendering.

## Review and test

Run `make test-effects test-license-bundle` in the default configuration. `test-effects`
runs three host-only suites without any game files, SDK or graphics device:

- `tests/test_effects.cpp` tests the playback state machine. It uses a synthetic container,
  a test material validator and a simulated ready transition, and checks bank ownership,
  camera time, pause, resume, tail, stop, client isolation and drain requests.
- `tests/test_effects_client.c` runs the Native probe against test hosts with and without
  the getter, including rejection of incompatible table sizes and versions.
- `tests/test_effects_sdk.py` is a portable Python `unittest` suite for the helper and
  pins: canonical tree digest, changed/missing/unexpected diagnostics, manifest schema,
  archive/lib verification, `--print-pins` and synthetic staging. It runs without an SDK;
  the real-source check runs only when `EFK_SDK` (and optionally `EFK_ARCHIVE`) is set.

`make ci`, `scripts/ci.sh` and Linux CI include the offline tests. The Windows
[workflow](../.github/workflows/windows-runtime.yml) runs on manual dispatch and
on pull requests touching the listed paths. Fork pushes that edit the Windows
workflow or its SDK setup script also run both variants. The two jobs build and
check the stock and enabled hosts. Only the latter runs
[`scripts/ci-effects.sh`](../scripts/ci-effects.sh). The script verifies the pinned ZIP
before extracting it, checks the raw tree, builds five static libraries, and records
the resulting hashes in `effekseer-pins.json` in the enabled artifact. For offline
use, set `EFK_ARCHIVE` to a trusted local copy and `PY` to a Windows Python executable.
Run `bash scripts/ci-effects.sh <fresh-directory>` from the repository root.
The MinGW flags disable unused audio backends and allow MSVC pragmas in LLGI.

The stock artifact remains `windows-runtime-no-gamedll`. The enabled variant adds
`-effekseer` to that name. Each includes its own import library and gamelib ID.
Neither contains game code. The checks verify exports and build inputs, without
running a game or GPU. `test-license-bundle` separately checks the OHOS license mirror.

The paired [SDK patch](../runtime/effects/sdk.patch) contains **local modifications** to
Effekseer and its bundled LLGI backend for MSAA coverage, GPU particle pool accounting and
fractional emission, sound requests, mip generation and descriptor reuse. The build helper
checks the source archive/tree and the input and output hashes in
[sdk.json](../runtime/effects/sdk.json), applies the patch to scratch files and never
writes into the SDK. The replacement objects must be linked before the original archives.
The texture upload and descriptor fixes are specific to these SDK sources. The SDK,
compiled shaders, effect assets and binaries are not vendored. The helper was verified on
Linux against the official 1.80.8 archive: all 1,406 source files matched, the patch
applied cleanly and all five post-patch hashes matched; see the
[2026-12-30 evidence](evidence/2026-12-30-effects-ci-sdk-pin.md). See
[THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES) for the Effekseer MIT license, Vulkan
runtime notices and LLGI attribution.

## SDK pin and trust boundary

[prepare_sdk.py](../runtime/effects/prepare_sdk.py) and
[sdk.json](../runtime/effects/sdk.json) define what the optional build trusts:

- **Source archive** — `source_archive` pins the official `EffekseerForCpp1.80.8.zip`
  (file name, 6,201,082 bytes, SHA-256
  `4206c2b3704fee9f84331e18c7f80d061f7989910b1fada82c7857b2b5efc035`). Passing
  `--archive ZIP` makes the helper verify it; nothing is downloaded or unpacked by the
  build itself.
- **Source tree** — `source_tree` pins every regular file under the SDK's `src/`:
  1,406 files, 18,182,326 bytes. [sdk-tree.sha256](../runtime/effects/sdk-tree.sha256) is
  a path-sorted `sha256sum`-compatible manifest of the **raw file bytes** (no line-ending
  conversion, because the official ZIP mixes CRLF text with binary SPIR-V/PNG files), and
  the pinned `source_tree.sha256` is the SHA-256 of that manifest. The helper hashes the
  tree it is given and, on mismatch, exits before staging anything and lists the changed,
  missing and unexpected files. The per-unit, Vulkan compatibility and patch hashes keep
  their older CRLF-to-LF normalization for text files. Verify the tree by hand:

  ```sh
  (cd "$sdk/src" && sha256sum -c /path/to/runtime/effects/sdk-tree.sha256)
  sha256sum runtime/effects/sdk-tree.sha256
  ```

- **Windows prebuilt libraries** — the five static archives under `EFK_BUILD` are built locally
  from the pinned source with the flags above. They are not vendored, and no "official"
  lib hashes are shipped: archives vary with the compiler, flags and toolchain. Without a
  `libs` map they are trusted local build inputs. To pin one specific build, record its
  hashes and paste them into `sdk.json`:

  ```sh
  python3 runtime/effects/prepare_sdk.py --print-pins "$sdk" --build-dir "$libs"
  ```

  When `sdk.json` contains a `libs` map, the helper (and therefore the Windows build,
  which passes `--build-dir "$(EFK_BUILD)"`) requires `--build-dir` and verifies every
  listed archive, failing with the missing or mismatching paths. `--verify-libs` requests
  the check explicitly and fails when no libs are pinned. Do not add local Windows
  binary pins to a cross-build. Android builds the libraries from source and the
  source validation step will reject prebuilt pins without a build directory.
- **Regenerating pins** — `--print-pins <sdk> [--archive ZIP] [--build-dir DIR]` prints
  JSON for `source_archive`, `source_tree` and `libs`; add
  `--tree-manifest runtime/effects/sdk-tree.sha256` to write the manifest. Update
  `sdk.json` and the manifest in the same change.
- **Not pinned** — compiler/CMake/Ninja versions, SDK build outputs beyond those five
  archives, shaders, effect assets and runtime behavior. The optional backend remains
  experimental; SDK parsing and custom shaders are not sandboxed.

## Who owns what

- The internal [scene interface](../runtime/effects/scene_effects.h) runs synchronously on
  the Vulkan render owner at the end of an eligible full-size scene pass. Attachment views,
  sources and the resolve callback may only be used during that call. Mods do not receive
  device, queue or image handles. A continuation loads the scene attachments and invalidates
  cached host drawing state when necessary.
- The effect graph requests background color for distortion and depth for soft particles.
  Only supported base images can supply copies. Under 4× MSAA the renderer resolves the
  requested planes and uses sample zero for depth. There is no automatic fallback for
  unsupported views. Regular depth testing uses the scene attachment.
- The render owner also polls retirement after submission, including in menus with no 3D
  scene. A bank remains live until its last GPU use completes. The final teardown hook runs
  only after a successful device idle wait.
- The native [playback declarations](../runtime/effects/api.h) are experimental.
  Owner handles distinguish cooperating clients inside one process. Use only trusted
  assets validated before import. SDK parsing and custom shaders are not sandboxed.

## Native Runtime Mods SDK

On Windows x64 and Android, compile with `-Iruntime -Isdk/runtime-mod` and include
[`rmod_effects.h`](../sdk/runtime-mod/rmod_effects.h). The
[example](../sdk/runtime-mod/examples/effects-probe/main.c) only probes capabilities.
It needs no effect assets, engine headers or import library.

```c
const RmNativeEffectsV1 *fx = rmod_effects_v1(host);
if (fx && fx->status() == F8_READY) {
    F21Api clients = {0};
    clients.bytes = sizeof clients;
    clients.abi = 1;
    if (fx->clients(&clients) == 0) {
        /* Use clients.open(), check the owner ID and close it when finished. */
    }
}
```

The helper resolves `rm_native_effects_v1` in the supplying module and checks
`size` and `abi`. A null result means skip visuals, including on older hosts.
Availability is independent of bank readiness. The host owns the read-only
[table](../runtime/mod_native_effects.h). Do not free it or use it after unload.
The existing 17 `fxlab*` exports remain available on the enabled build.
The native host layouts and existing WASM imports are unchanged.
[WASM playback](WASM-EFFECTS.md) is opt-in through guest exports.
[Lua playback](LUA-EFFECTS.md) uses the optional `rm.fx` table. A Lua mod
can play from a hit callback without registering a frame callback or
providing a camera. Both paths share the same bank and clock. The host
opens a tagged client for each participating module and handles its teardown.

U32 host binding: an owner token returned by `clients().open()` while a native
mod's `rmod_init`/`rmod_shutdown`/hook/event callback is running is tagged with
that mod through `runtime/effects_owner.h` / `runtime/effects/owner_bridge.c`.
If that mod fails to initialize or is unloaded, the host revokes only its owners
(stops their plays, cancels an in-flight staged route, frees the client slot):
other clients keep playing, and the provider's `fxlab8_release()` enters drain
once the last owner is gone. Owner state (live clients, an in-flight staged job,
committed F22 residents) is counted by `native_registration_count()` so a failed
attempt that acquired an owner never falls back to an older ABI. Owners opened
outside any native callback are untagged and are not revoked by mod rollback.
Committed residents remain charged until the render owner reclaims them after
their last GPU use (`hot22`). The stock build has no effects module: the bridge
is inert and reports zero owners. `tests/test_effects.cpp` covers this state
machine on Linux with a synthetic container; the real Windows enabled build and
GPU drain were not run here.

## Playback outline

1. A bank provider submits `F8Asset` entries with `fxlab8_bank`. Groups start at zero and
   each has one root `.efkefc`. Paths are relative to that group. Keep source materials
   paired with matching Vulkan caches. The bank copies inputs synchronously. Initial limits
   are eight groups, 256 files, 4 MiB per file and 16 MiB total.
2. Call `fxlab8_tick` with a valid camera during loading and priming. `age` is cumulative
   effect time in 60 Hz frames. Keep it constant while paused. Supply orthonormal forward/up,
   near and far distances and the projection scales. Wait for `F8_READY` before playing.
3. Use `fxlab8_play` and keep the nonzero instance ID. Use `fxlab8_edit` for movement,
   pause, resume, stopping emission or stopping playback. `fxlab30_transform` accepts an
   oriented pose. A mod provides its own transforms and trigger timing. Playback does not
   create an attack or a native game effect object.
4. Cooperating clients may request the versioned table with `fxlab21_get`, then open a
   client, bind ports and close the client before the bank provider requests release.
   A successful release request enters `F8_DRAIN`. Wait for `F8_EMPTY` before replacing
   the bank. `F8_FAIL` indicates a failed render-side operation.

The Windows x64 rendering scope is single-player SDR, 1× and 4× MSAA.
Android validation covers ARM64 and x86_64 builds, plus x86_64 emulator
loading and offscreen rendering at 1× and 4×. Check physical devices, custom
drivers, suspend/resume, HDR and multiplayer separately. First load and shader
preparation can still cause a visible stall.
