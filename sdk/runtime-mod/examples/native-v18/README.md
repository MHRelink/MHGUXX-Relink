# Native V18 Example (`native-v18`)

Minimal C11 Native ABI V18 example demonstrating:

- Explicit ABI range negotiation (`rmod_abi_min() == 18`, `rmod_abi_max() == 18`, plus `native_abi_min/max = 18` in `mod.ini`).
- Required and optional capability checks via `api->capability_query` (`0x0001` lifecycle, `0x0002` environment, `0x0004` icon16, `0x0005` render.effects, `0x0006` content32.catalog).
- Runtime environment query via `api->environment_get` (`RM_ENV_CLIENT`).
- Lifecycle stage callbacks (`SETUP`, `READY`, `SHUTDOWN`) via `api->lifecycle_register`.
- Optional host export lookup (`rm_mod_ready_v1`) via `rm_native_lookup.h`.

## Build & Test

```sh
# Build shared library (Linux)
cc -std=c11 -O2 -fPIC -shared -I../../../../runtime native.c -o native-v18.so

# Run offline fake-host test (also covered by `make test-sdk-helpers` / `make ci`)
cc -std=c11 -O1 -Wall -Wextra -Werror -I../../../../runtime test.c -o native-v18-test && ./native-v18-test
```
