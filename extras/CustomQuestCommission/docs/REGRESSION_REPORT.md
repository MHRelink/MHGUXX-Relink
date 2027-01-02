# Regression Report — Custom Village API & Custom Gathering Hub API

## 1. Source Isolation Check

This PR only adds files under `extras/CustomQuestCommission/`. Zero lines were modified in:
- `runtime/gu/src/town.rs` (Custom Village API, PR #79 / #148)
- `runtime/gu/src/quest/*` (Relink native quest backend)
- `runtime/mod_native*.h` (ABI v17 / v18 host tables)
- `extras/CustomGatheringHub/*` (Custom Gathering Hub API, PR #94)

## 2. Live Regression Execution

| Component | Command | Result |
|---|---|---|
| Custom Gathering Hub API (`extras/CustomGatheringHub`) | `PATH=<llvm-mingw> python extras/CustomGatheringHub/build.py` | **PASS** — `82 passed, 0 failed`, DLL exports verified, `example_basic_hub_mod.exe` completed cleanly |
| Custom Village API (`runtime/gu/src/town.rs`) | Git diff isolation check (`git diff origin/master -- runtime/`) | **PASS** — 0 lines modified |
