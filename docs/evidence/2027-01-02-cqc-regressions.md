# CustomQuestCommission: offline regression checks

Base: MHGUXX-Relink #155, `3388b2eb0b2662995e50f3ba8800bbce54cbd879`. This is an optional extension, not a change to the Relink host, its exports or the retail save format.

## Reproduction and result

The original eight portable suites passed. Three additional suites failed against the original tree and passed with the patch:

- **TestNativeSelectorOwnership**: given an existing retail order, the bridge accepted a different custom quest. The fixed implementation refuses to overwrite another order, checks read/write results and attempts rollback on a failed flag update. The test uses an in-memory selector on both mock ABI versions.
- **TestSingleSettlement**: two completion calls gave two grants for a non-one-time quest. Repeat commands no longer repeat side effects and a zero reward remains zero.
- **TestSlotIsolationAndDuration**: a quest missing from the newly loaded slot kept its completion count from the previous slot. The new load replaces runtime state after parsing, selects the loaded slot, resets interrupted hunts without granting credit, and restores timed commissions. Loading while a quest is active is refused.

## Linux x86-64, C++17

From `extras/CustomQuestCommission` with a native Clang toolchain and the matching repository headers:

```sh
c++ -std=c++17 -O2 -Wall -Wextra -pthread -DCQC_STATIC -Iinclude -I../../runtime -I../CustomGatheringHub/include src/*/*.cpp tests/test_main.cpp -ldl -o /tmp/cqc-tests
/tmp/cqc-tests
```

11 portable suites and both mock examples passed. Separate review harnesses verified C11 header parsing, linking a static consumer with its own native entry points, and loading/unloading the Linux shared library with v17/v18 mock tables. These are not the Windows loader test. No live game, player save, real quest assets, Android, multiplayer, or full host CI was used. See the [registration notes](../../extras/CustomQuestCommission/docs/DEVELOPER_GUIDE.md).

## Windows x64 binaries under Wine (offline)

MinGW-w64 GCC 13 POSIX cross-build, C++17, -O2, static runtime. Confirmed all six required DLL exports. The test executable loaded the DLL under Wine 11.0 and passed 12 suites, including the v17/v18 mock lifecycle; both reference executables passed. GCC warned on GetProcAddress function-pointer casts in the existing Windows test. This is **not** native Windows, game or network validation.
