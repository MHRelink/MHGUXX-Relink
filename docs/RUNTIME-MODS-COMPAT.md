# Runtime Mods 兼容性报告 / Compatibility report

在 **F1 → 模组 → 运行时模组** 诊断页选择 **导出模组兼容性报告**。进入任务并触发想排查的功能后再导出，有助于捕获延迟注册和实际调用记录。文件位于当前运行时模组根目录的 `compatibility.json`。设置过 `MHGU_RUNTIME_MODS_DIR` 时请到该目录查找。

每次手动导出会替换上一次报告。若要比较两种加载顺序，先另存第一份，再重启并导出第二份。写入或替换失败时保留上次成功的文件，请确认界面出现“报告已保存”。如果上次异常退出遗留了 `compatibility.json.tmp`，请退出后先移走它。

当前导出 **schema 2**（2026-12-31，V18 B1.2 报告部分 + B1.2b 身份映射 + B4-min 接线 Slice 1 的 `handshake` 对象）。schema 2 是**加法扩展**：`format` 仍为 `mhguxx-rm-compat`，schema 1 的全部键（`launcher`、`platform`、`game`、`api`、`native_abi`、`hook_stats`、`modules`、`registrations`、`claims`、`conflicts`）保留原名、原顺序与原语义；新增 `host`、`modules[]` 扩展字段、`hook_order`、`identity`、`resources`、`formats`、`handshake`。**schema 只在破坏性变更时递增**；新增可选字段保持 2。只按 schema 1 读取的旧消费者应继续忽略未知键，并接受 `schema` 为 `2`（按 `format` 与 `schema >= 1` 判断，或按 `schema` 精确匹配时放宽到 `>= 2`）。B1.2b 在 schema 2 内补全 `identity`（映射/逻辑键/冲突）并在顶层 `conflicts` 追加 `identity`/预留行，不升 schema。**B4-min 接线 Slice 1（2026-12-31）**把 `handshake` 从恒 `null` 扩展为“未初始化/关闭后仍 `null`，运行时宿主已初始化则输出对象（禁用时 `enabled:false`）”的加法取值；仍不升 schema。字段/范围/限制见下表与 [B1.2 报告证据](evidence/2026-12-31-abi-v18-b12-report.md)、[B1.2b 身份映射证据](evidence/2026-12-31-abi-v18-b12-identity.md)、[B4-min 接线 Slice 1 证据](evidence/2026-12-31-abi-v18-b4min-wiring.md)。

The **Export compatibility report** action in the F1 Runtime Mods diagnostics view writes a local UTF-8 JSON file. It never uploads anything. Only an explicit export writes a file. It includes installed mod IDs and versions, including disabled ones. Review these before sharing. It omits absolute paths, logs, free-form error strings, configuration values, save data, raw addresses, register values, patch bytes, network data and resource contents.

## Schema 2 (current)

Report markers: `"format": "mhguxx-rm-compat"`, `"schema": 2`. Top-level keys in deterministic order:

`format`, `schema`, `launcher`, `platform`, `game`, `api`, `native_abi`, `hook_stats`, `host`, `modules`, `registrations`, `claims`, `conflicts`, `hook_order`, `identity`, `resources`, `formats`, `handshake`.

| Section | Status | Meaning |
| --- | --- | --- |
| `host` | new in 2 | Host contract and build facts; see below. |
| `modules` | v1 + additive fields | One row per discovered ID (including disabled/failed). Existing fields keep schema-1 meaning; new fields are appended after the v1 fields (and after the v1 `content` block when present). |
| `registrations` | unchanged from 1 | Active function hooks, instruction hooks and patches; see “Schema 1 fields”. |
| `claims` | unchanged from 1 | Live SDK reservations `{owner, type, id}`. |
| `conflicts` | v1 rows preserved; additive identity/reserved rows | Session conflict observations: existing kinds (`replace_multiple`/`replace_detour`/`short_circuit`/`patch_bytes`/`hook_write`/`content_claim`) keep schema-1 shape. `content_claim` rows caused by a mapping reservation add `"reserved":true,"key":"<key>"` and take `earlier`/`owner` from stored owner names (so a disabled/uninstalled mapping owner is still shown). B1.2b adds `kind:"identity"` rows: `{"kind":"identity","earlier":"<existing>","owner":"<acting>","type":"<kind>","id":N,"class":"identity","key":"<requested-key>","owners":[...]}` (see below). |
| `hook_order` | new in 2 | Ordered active observable registrations; see below. |
| `identity` | new in 2; completed by B1.2b | Mapping version/digest/implemented, mapped entries + uncovered unkeyed claims, numeric + identity conflicts, `unresolved: []`. See “`identity`” below. |
| `resources` | new in 2 | Static subset of host resources; empty arrays where the host does not expose owners/sockets yet. |
| `formats` | new in 2 | Static current format facts only (`content`, `wid`); not a format-v2 capability signal. |
| `handshake` | new in 2; B4-min Slice 1 object | `null` when no handshake host is bound/initialised (headless/unit reports and after `handshake_shutdown`); otherwise the deterministic HELLO/peer/stats object (`enabled:false` + empty peers when `MHGU_RM_HANDSHAKE=0`). See “`handshake`” below. |

### `host`

`host` reports what the host offers, not whether a subsystem resource is usable right now (same split as the capability query; see API §11.2). All fields are computed at export time.

| Field | Meaning |
| --- | --- |
| `api` | Host mod API version; same as top-level `api` (currently `1`). |
| `native_abi` | Latest Native ABI table; same as top-level `native_abi` (currently `18`). |
| `abi_min`, `abi_max` | Supported Native ABI view range: `13` and `18` (`RM_NATIVE_ABI_MIN`/`RM_NATIVE_ABI_MAX`). |
| `platform` | `android`, `ohos`, `windows`, `macos`, `linux` or `other`; same as top-level `platform`. |
| `game` | Game version string; same as top-level `game` (`1.4.0`). |
| `effects` | `true` when this host exports `rm_native_effects_v1` (Windows `EFFEKSEER=1` enabled build); ordinary/Linux builds report `false`. Only says the export exists, not that effect resources are ready. |
| `capabilities` | Six rows for IDs `0x0001..0x0006` in order, each `{id, supported, version, flags}`, produced by the same capability lookup as the SDK queries (`0x0001` lifecycle 1/1/0; `0x0002` environment 1/1/0; `0x0003` content32 0/0/0; `0x0004` icon16 1/1/0 since U29; `0x0005` render.effects dynamic; `0x0006` content32.catalog dynamic). |

`0x0006` is **not hardcoded** in the report: it mirrors the host capability lookup. With U28a merged it is `1/1/0`, and `0x0004` icon16 is `1/1/0` since U29 (`0x0003` content32 remains `0/0/0` until U28b). `effects` and the `0x0005` row are consistent (both derive from the same `rm_native_effects_v1` availability check).

### `modules[]` extension fields

The v1 row prefix is unchanged: `id`, `version`, `kind`, `state`, `batch`; loaded rows add `order`, `hooks_disabled` and (native only) `native_abi`; final content batches add `accepted_batches`, `batch_rc`, `notes_incomplete`, `content`. Schema 2 appends:

| Field | Meaning |
| --- | --- |
| `declared_abi` | `{min, max}` from the manifest's `native_abi_min`/`native_abi_max`, normalized so a single declared side fills both; `null` when neither is declared. Only reported when the manifest parsed; an invalid manifest reports `null`. Library-exported `rmod_abi_min/max` overrides manifest values during negotiation and is not separately visible here — `actual_abi` is authoritative for what the mod actually received. |
| `actual_abi` | The selected Native ABI view integer for a loaded native mod; `null` for Lua/WASM mods and for failed/disabled mods. |
| `capabilities` | `{required, optional, missing}`. `required`/`optional` are the manifest declarations as `{id, min}` objects in declaration order (empty if the manifest did not parse). `missing` is every declared requirement not satisfied by this host (`supported==0` or `version < min`), required list first then optional, each unmet `(id, min)` listed once. Optional-only misses do not fail a load; check `required` vs `optional` to interpret `missing`. |
| `registration` | `{batch, accepted, rejected, rc}`. `batch` is the same string as v1 `batch` (`none`, `pending`, `registered`, `rejected`, `unavailable`); `accepted` is the number of accepted content batches; `rejected` is `1` iff the final batch state is `rejected`, else `0`; `rc` is the last batch return code (`0` before any final result). Existing v1 `accepted_batches`/`batch_rc` remain unchanged for final batches. |
| `reason` | Optional, only for a failure/result; a short validated code, never free-form text: `missing_capabilities` (failed load with an unsatisfied required capability), `load_failed` (failed manifest, dependency/plan failure, init failure or any other failed load), `content_rejected` (final content batch rejected), `content_unavailable` (content adapter unavailable). Note `state` keeps schema-1 semantics: a content-rejected mod remains `"loaded"` with `batch: "rejected"` and `reason: "content_rejected"`. Detailed error text stays in logs/F1 and is never exported. |
| `identity` | `{claims}`: number of live content claims currently owned by this loaded mod (0 for failed/disabled/without claims). |

`kind` and `version` already existed in schema 1. Dependency lists, `error`, `rolled_back` and `identity.mapped` from the design proposal are **not** emitted yet; consumers must tolerate their absence. Logical-key mapping is exposed at top-level `identity` (B1.2b), not as a per-module `identity.mapped` summary.

### `hook_order`

Ordered observable registrations: currently active function hooks, instruction hooks and patches from the same snapshot domain as `registrations`, sorted by registration `seq` (ascending; tie-break by session handle). Each row:

`{seq, owner, target, kind, priority, phase, size}`

- `owner`: loaded mod ID.
- `target`: `{region, offset}` with `region` `main` or `sdk` and a hex text-relative offset, or `null` when there is no portable main/sdk text-relative location (for example heap/anonymous patches). Existing `registrations` rows still report `region: "other", offset: null` for those; only `hook_order` uses `null`.
- `kind`: `hook`, `insn` or `patch` (same vocabulary as `registrations`).
- `phase`: `exclusive`, `before`, `around`, `after`, `replace`; patches are `exclusive`.
- `priority`: routing priority; patches are `0`.
- `size`: patched byte count for `patch`, `4` for hooks/instruction hooks.
- `seq` is the host registration sequence; gaps are normal because events and other registrations also consume sequence numbers. Stage hooks, events, settings and raw memory writes are not in `hook_order`. `registrations` is unchanged from schema 1.

### `identity`

B1.2b (2026-12-31) completes `identity` with the host's real mapping store (`<runtime_mods>/.identity/mapping.json`). The contract is in [IDENTITY](RUNTIME-MODS-ABI-V18-IDENTITY.md) §2/§4 and API §5.3.3; the report never fabricates keys, digests or hashes. Mapping/claims are loaded before mods; a stale or tampered mapping is not rewritten.

| Field | Current value/meaning |
| --- | --- |
| `mapping_version` | Loaded mapping's version; `0` for an absent/empty mapping and when the mapping is unavailable. Incremented on every persisted change (new entry, aliases/content_hash update). |
| `digest` | Mapping `digest`: `sha256:` + first 16 bytes of SHA-256 over the canonical compact entries array only (not over the whole file). Empty mapping → `sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5`; unavailable → `""`. Compare digests/entries across ends, not version numbers alone. |
| `implemented` | `true` when the mapping layer loaded successfully — including an absent file (empty mapping, version 0, digest of `[]`). `false` when the mapping file failed parsing/validation/digest; keyed `content_meta` then fails, unkeyed behavior continues, and `entries`/`conflicts` degrade to the unkeyed subset below. |
| `entries` | Sorted by canonical `kind` name, then `id`, then `owner` (mapped rows before unkeyed for the same key): mapped entries — **including entries with no live claim** — `{owner, kind, id, key, status, aliases, legacy_ids, content_hash}` (field order as shown; `kind` canonical; `status` is the effective status: stored `active` → `active` when the owner is loaded, `disabled` when the owner is a known mod disabled for this boot, otherwise `orphan`; stored `disabled`/`orphan` are reported verbatim); plus active unkeyed claims not covered by the mapping `{owner, kind, id, key: null, status: "unkeyed"}`. A claim is covered when its `(kind,id)` is any mapping entry's `id` or `legacy_ids` (so a claim on a reserved legacy id is represented by the mapped row, not duplicated). Claims of failed/rolled-back mods are released and absent; an `orphan`/`disabled` entry can remain without a claim. `content_hash` is `"sha256:"` + first 16 bytes of SHA-256 over the raw `content_meta` JSON bytes (host meta only; not resources/definition files/mod version). |
| `conflicts` | Numeric content-claim conflicts first (sorted by kind, id, owners), then logical-key conflicts (sorted by kind, id, key, owners). Numeric: `{class: "numeric", kind, id, owners: [...]}`; normal first-claim conflicts have `[earlier, later]`; mapping-reservation conflicts have `[mapping-owner, requester]` (the owner may not be loaded). Identity: `{class: "identity", kind, id, key, owners: [...]}` where `id` is the requested id, `key` is the requested logical key, and `owners` is deduplicated (existing mapping/legacy owner first, then acting mod; same-owner key/id mismatches list one owner). Each event also appears in top-level `conflicts` (see below); identity conflicts never change the mapping. |
| `unresolved` | Read-only cross-mod reference diagnostics from `content_meta.online` (`requires`/`optional`). Empty `[]` when all declared references resolve to an active mapped entry (via `key`, `aliases`, `id`, or `legacy_ids`) or a unique live claim. Otherwise lists `{source, scope, severity, category, key, id, reason}` where `scope` is `"content_meta.online"`, `severity` is `"required"` or `"optional"`, and `reason` is `"missing"`, `"disabled"`, `"orphan"`, `"conflict"` (key/id mismatch), or `"ambiguous"`. Never mutates `mapping.json`. |

Top-level `conflicts`:

- Existing kinds keep their schema-1 shapes. A `content_claim` row for a mapping reservation adds `"reserved":true,"key":"<mapping-key>"` after `type`/`id`; its `earlier` is the mapping owner (from stored owner names, even if not loaded) and `owner` is the rejected mod.
- B1.2b adds `kind:"identity"` rows: `{"kind":"identity","earlier":"<existing owner>","owner":"<acting mod>","type":"<kind>","id":<requested id>,"class":"identity","key":"<requested key>","owners":[...]}` (field order as shown). `identity.conflicts` holds the same event with `class`/`kind`/`id`/`key`/`owners`. `runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY)` counts these rows too.

When the mapping is unavailable (`implemented:false`), `mapping_version` is `0`, `digest` is `""`, `entries` lists only active unkeyed claims, and `conflicts` lists only numeric claim conflicts (including ordinary first-claim conflicts).

Example (mapped entry + unkeyed claim + reserved numeric conflict + identity conflict):

```json
"identity": {
  "mapping_version": 1, "digest": "sha256:…", "implemented": true,
  "entries": [
    {"owner": "seed-owner", "kind": "item", "id": 28672, "key": "seed-owner/item/scale", "status": "disabled",
     "aliases": [], "legacy_ids": [28656], "content_hash": "sha256:…"},
    {"owner": "ident-other", "kind": "item", "id": 28673, "key": null, "status": "unkeyed"}
  ],
  "conflicts": [
    {"class": "numeric", "kind": "item", "id": 28672, "owners": ["seed-owner", "ident-other"]},
    {"class": "identity", "kind": "item", "id": 29184, "key": "ident-a/item/new", "owners": ["ident-a"]}
  ],
  "unresolved": []
}
```

### `resources`

Static diagnostic subset; counts/identifiers only, never paths or payloads.

| Field | Meaning |
| --- | --- |
| `effects_owners` | Live F21 client owners grouped by module id (U32): `[{"owner":"<module id>"|"null","count":N}]`, sorted by owner string with untagged/unknown tags last as `null`; `[]` when the host has no effects module or no owner is open. `host.effects` only says the export exists. |
| `guest_blocks` | Number of guest arena spans currently held by the host (live plus reusable free spans, matching the guest-block term in `native_registration_count`); not a byte count. |
| `ldn_sockets` | `[]`; the host net layer does not expose per-mod socket ownership to the report yet. |
| `claims` | Live content-claim count (equals top-level `claims` length at snapshot time). It no longer equals `identity.entries` length in general: mapping entries persist without a live claim and covered claims are not duplicated as unkeyed rows. |
| `instances` | Live content instance count. |
| `stage_hooks` | Active lifecycle stage hooks. Stage hooks are one-shot: hooks that already fired (`setup`/`ready`) are inactive and not counted; a still-pending `shutdown` hook is counted. |
| `content_batches` | Pending content batches not yet drained (`SETUP` phase); `0` after drain (accepted or rejected batches are reflected in module `registration`). |

### `formats` and `handshake`

- `formats` is `{"content": 1, "wid": 2}`: a **static** statement of the formats this host currently uses — content registration/catalog format generation 1 (no format v2) and WID2 weapon profile payload. It is not a capability offer and does not mean format v2 is supported. `save`, `icon`, migration/rollback summaries and dynamic negotiation belong to B2 and are omitted until then. When B2 lands, `formats` will gain fields (or a defined value set) without bumping schema 2 for additive fields. (The **handshake** object below has its own `formats` block for HELLO capability upper bounds: `{"content":1,"wid":2,"save":3,"icon":8}`; it is not the top-level `formats` section and does not change it.)

#### `handshake`

B4-min wiring Slice 1 (2026-12-31; [HANDSHAKE](RUNTIME-MODS-ABI-V18-HANDSHAKE.md) §5.4). The value is **nullable** and additive; schema stays 2. Wiring Slice 2b/2c (2026-12-31; HANDSHAKE §5.5) adds the optional `last_gate` object (only after a task gate ran in this process).

- **`null`**: no handshake host is bound/initialised — headless/unit reports (`test-runtime-mod`), and after `handshake_shutdown()` on exit. Consumers must keep treating `null` as “no handshake state available; do not infer peers/verdicts”.
- **Object** when the runtime handshake host is initialised (`handshake_init()` runs after `runtime_mods_init()` at boot):
  `{"enabled":bool,"protocol":1,"instance":"0x<16 lowercase hex>","peers":[...],"stats":{"hello_tx":N,"hello_rx":N,"drops":N,"malformed":N}}`
  - `enabled`: `true` by default; `false` when `MHGU_RM_HANDSHAKE=0` was set at start (switch read once at init; only the exact string `"0"` disables). A disabled host still reports its object with `enabled:false`, `peers:[]`, `hello_tx:0`, `hello_rx:0`.
  - `protocol`: handshake wire protocol version, currently `1`.
  - `instance`: this process's random per-start session id (`0x` + 16 lowercase hex digits; nonzero, not persisted, not an identity/authentication token).
  - `peers`: **fresh** HELLO peers only (age `< 5000 ms`), sorted deterministically by numeric IPv4 ascending (tie-break instance ascending). Each row:
    `{"ip":"a.b.c.d","instance":"0x<16 hex>","mapping_version":N,"mapping_digest":"<32 lowercase hex>","abi_actual":18,"abi_min":13,"abi_max":18,"formats":{"content":1,"wid":2,"save":3,"icon":8},"lag_comp":"on|off|unknown","age_ms":N}`
    - `ip`/`instance`: the peer's HELLO-claimed virtual IPv4 and session instance (core rejects a claimed `ip` that differs from the transport source; self/loopback is filtered).
    - `mapping_version`/`mapping_digest`: B1.2b identity snapshot the peer advertised (digest = first 16 bytes of its `sha256:<32hex>` mapping digest, lowercase hex). A peer with an unavailable mapping advertises `mapping_version: 0` + all-zero digest (no availability bit on the wire).
    - `abi_actual`/`abi_min`/`abi_max`, `formats`: peer HELLO capability/diagnostic fields; `formats` are upper bounds (not active format values). Current builds send `18/13/18` and `1/2/3/8`; header flags bit0 (content format v2) is **0** (B2 format v2 off).
    - `lag_comp`: peer's `LAG_COMP` TLV (`"on"`/`"off"`), or `"unknown"` when absent. Self-reported diagnostic, never proof.
    - `age_ms`: `now_ms - seen_ms` at export time, clamped to `0` if the clock is behind; `< 5000`.
  - `stats`: `hello_tx` = HELLO frames accepted by the broadcast-send callback (0 while disabled/offline or when sends fail); `hello_rx` = accepted valid HELLOs (new, duplicate and updated; core `hello_rx`); `drops` = all rejected inbound 47360 datagrams (disabled, self/loopback, rate-limited, malformed/unknown-type/oversized, spoofed, stale, offline; includes `malformed`); `malformed` = subset rejected as malformed/unknown-type/oversized frames. Valid QUERY frames are decoded by the core (`query_rx`) and ignored in Slice 1 — they are **not** counted in `drops`. Send failures and offline drops have host-only counters (`send_fail`/`dropped_offline`) that are not exported.
  - `last_gate` (optional, Slice 2b/2c; present only after at least one task gate ran in this process):
    `{"quest":N,"mode":"depart|join|midjoin","verdict":"OK|DEGRADE|BLOCK","peers":N,"timed_out":bool,"summary":"<aggregate summary>"}`
    — the result of the last `rm_hs_host_gate_begin()` (depart confirmation at `FN_START`/`0x8c02a4`, or XTH mid-join). `peers` counts the target peers evaluated, `timed_out` is `true` when at least one peer did not answer within 1500 ms and was evaluated as legacy, `summary` is the core aggregate summary (item tokens like `missing=map:<key>`; non-ASCII bytes become spaces, `"`/`\` escaped). Diagnostic only; never proof that the peer still matches at export time.
  - **Not present yet**: local `mapping{version,digest}` and per-item `missing[]`/`conflicts[]` arrays (only the aggregate `last_gate.summary` string exists; never fabricated). The report remains diagnostic-only and never changes game behavior.
  - **Privacy**: the report already omits paths/logs/settings/save data/raw bytes, but `peers[].ip` is the peer's plain virtual IPv4 and `instance`/`mapping_digest` are session/mapping identifiers. Review before sharing; masking/omission of peer IP is still an open question (HANDSHAKE §5.2/§8.1).
  - **Consumers**: old consumers ignore `handshake` or treat `null`; new consumers must accept both `null` and the object (and `enabled:false`), never require `peers` non-empty, and never treat the report as proof of compatibility. Export stays explicit (F1 action), atomic tmp+replace, deterministic for unchanged state.

## Schema 1 fields (preserved in schema 2)

Schema-1 consumers can keep using these fields; schema 2 only appends. `schema` is `2`.

| Section | Meaning |
| --- | --- |
| `modules` | One row per discovered ID. `state` is `loaded`, `disabled` or `failed`. Only loaded modules have a one-based `order` reflecting this boot, `hooks_disabled` and, for native mods, the selected `native_abi`. A changed menu selection takes effect on restart. |
| `registrations` | Currently registered function hooks, instruction hooks and patches, identified by `owner`, `kind`, session-local `handle` and registration sequence `seq`. Removed and rolled-back entries are omitted. `phase` and `priority` describe routing. Patches have phase `exclusive`, priority 0 and their own byte `size`. Other entries occupy 4 bytes. A registered callback may be gated or disabled. |
| `claims` | Live SDK reservations, with `owner`, canonical `type` and `id`. These have their own namespaces. A reservation alone does not establish that the game accepted a batch. |
| `conflicts` | Session observations. Kinds are `replace_multiple`, `replace_detour`, `short_circuit`, `patch_bytes`, `hook_write` and `content_claim`. `owner` identifies the acting mod and `earlier` identifies a preceding mod where known. A failed mod may still appear here. Only grouped writes report `occurrences` and `slot`. A short circuit is recorded once per registration and can be intentional. |

Use **only** `region: "main"` for GU main-text-relative offsets. SDK locations are relative to the SDK text. Other locations have `offset: null`. Offset strings are hexadecimal. A `scope` such as `style:4002:r0` identifies an explicitly installed SDK filter on the entry actor register. No scope is inferred from an ID, weapon type or observed call count.

### Registration states

`modules[].batch` (and schema-2 `registration.batch`) is `none`, `pending`, `registered`, `rejected` or `unavailable`. For a final result the report includes `accepted_batches`, `batch_rc`, `notes_incomplete` and `content` (and schema 2 adds `registration.accepted`/`rejected`/`rc`). A rejected later batch can leave earlier successful batches installed. A style-filtered callback is gated until all required submissions succeed. Unfiltered callbacks are independent.

The built-in GU adapter records selected resolved IDs for accepted batches only. The types covered are `style`, `item`, `quest`, `map`, `species` and `weapon_icon`. For `motion_bank`, `id` is the owning style and `path` is the logical `player/mot/…` path with forward slashes. Dynamic slot numbers and JSON payloads are omitted. A true `notes_incomplete` marks truncated notes. This is a subset even when false. Equipment tables, direct memory or vtable writes, conditional paths and ARC members can require separate evidence.

### Optional counters

Start with `MHGU_RM_HOOK_STATS=1` to include existing function-hook `stats` where available. Fields match [Hook statistics](RUNTIME-MODS-API.md) and `last` gives the last blocker by owner and handle. Export does not enable counters, time callbacks or suppress a mod. Missing rows and zero counts alone cannot establish compatibility.

### 登记库使用

使用支持 schema 2 的 [兼容登记工具](https://github.com/MHRelink/MHGUXX-Mod-Compatibility) 在本地比较版本差异。报告中的同址注册、实际写入冲突和登记库中的阻断规则有不同含义。手工登记的写入目标、配置条件和归属范围仍需作者确认。公开登记时只提交经过复核的元数据。

B1.2b 起 `identity` 的 `mapping_version`/`digest`/`entries[].key`/`status`/`aliases`/`legacy_ids`/`content_hash` 与 `conflicts` 可用于跨版本/跨端身份与内容一致性比对（`digest` 比较映射整体；`content_hash` 比较同一逻辑键的 meta；`status` 可见孤儿/禁用/冲突影响）。但 B1.2b **不做跨端合并或握手**：`content_hash` 只覆盖 `content_meta` 原始字节，不覆盖资源/定义文件/mod 版本；`unresolved` 恒为 `[]`；`legacy_ids` 只来自预置映射；两端映射不同步时报告只能暴露差异，不会自动修复。**B4-min 接线 Slice 1** 起 `handshake.peers[]` 可显示各 peer HELLO 的 `mapping_version`/`mapping_digest`/`formats`/`abi`/`lag_comp` 与本机 `handshake.instance`（便于对比两端映射差异）；但 QUERY/ANSWER 判定、逐项核对、联机拦截/降级与 `verdict/missing/conflicts` 仍**未实现**；B4-min 门禁未达成，B2 格式 v2 仍禁用。

### 离线校验/展示脚本：`rmod_compat.py`

`sdk/runtime-mod/rmod_compat.py` 是只读的 `compatibility.json` 消费者（Python 3，仅标准库；W11 的 `compatibility.json` 消费者子项）。它不连接宿主/游戏、不改报告、不改 ABI/导出/存档/网络，只按本文档校验并摘要一个已经导出的报告：

- **用法**：`python3 sdk/runtime-mod/rmod_compat.py [--json] [--strict] [--quiet] [path|-]`（`path` 默认 `./compatibility.json`；`-` 从 stdin 读取）。`--json` 输出确定性摘要（同一输入逐字节相同；含 `registrations`/`claims` 的分类型计数与 `modules`/`conflicts`/`identity`/`resources`/`formats`/`handshake` 摘要），`--strict` 把 warning 当作失败，`--quiet` 在（text 模式）合法时静默。退出码：`0` 结构合法（允许 warning）；`1` 有校验错误，或 `--strict` 下存在 warning；`2` 文件不可读/不是 UTF-8/不是 JSON。
- **校验范围**：schema 1/2 的顶层键、类型与版本（schema 2 还检查顶层顺序，乱序/未知键仅 warning）；`host` 与顶层 `api`/`native_abi`/`platform`/`game` 一致、`capabilities`（`0x0001`–`0x0006`，`supported`/`version`/`flags` 规则）、`host.effects` 与 `0x0005` 一致；`modules` 基础字段（`id`/`version`/`kind`/`state`/`batch`，已加载项的 `order`/`hooks_disabled`/native `native_abi`，最终批次的 `accepted_batches`/`batch_rc`/`notes_incomplete`/`content`）与 schema 2 扩展（`declared_abi`/`actual_abi`、`capabilities.required/optional/missing`——`missing` 不得被宿主实际支持的能力满足、`registration` 与 `batch` 一致、`identity.claims`、`reason` 与状态一致）；`registrations`（字段、`region`+`offset`、可选 `scope` 的 `style:<id>:r<0-3>` 形状 warning、可选 `stats` 的 `calls`/`next`/`skip`/`no_next`/`errors`/`missed` 与 `last{owner,handle}`）、`claims`、`conflicts` 各 kind 的形状（`identity`/`content_claim` 预留行、`hook_write`/`short_circuit` 及其它 kind 的 `region`+`offset`）、`hook_order`（升序 warning；schema 2 下与 `registrations` 的 `(seq, owner, kind)` 集合不一致 warning）、`identity`（`mapped`/`unkeyed`、`aliases`≤8、`legacy_ids`≤8 且不等于 `id`、`content_hash` 为 `sha256:<32 hex>`、`key` 前缀 warning、`conflicts`、`unresolved` 非空 warning）、`resources`（`effects_owners`/`guest_blocks`/`ldn_sockets`/`claims`/`instances`/`stage_hooks`/`content_batches`；`resources.claims` 与顶层 `claims` 数不等 warning）、`formats`（`content` 应为 1、`wid` 应为 2，否则 warning）、`handshake`（`null` 或对象：`enabled`/`protocol`（非 1 warning）/`instance`=`0x`+16 位小写十六进制/`peers[]` 字段与 IPv4/`age_ms < 5000` warning、`stats`、`malformed ≤ drops`、禁用时 `peers` 为空且 `hello_tx=hello_rx=0`、可选 `last_gate{quest,mode,verdict,peers,timed_out,summary}`）。
- **启发式 warning（不当作错误）**：未知顶层键、顶层乱序、非标准 `platform`、patch 的 `phase`/`priority` 非常规值、未知 claim/content 类型、非 `style:<id>:r<0-3>` 的 `scope`、`hook_order` 未按 `seq` 升序或与 `registrations` 不一致、`handshake.protocol` 非 1、`identity` 的 `key` 前缀/数量/`unresolved` 非空、`resources.ldn_sockets` 非空或 `resources.claims` 与 `claims` 数量不等、`formats` 非当前静态值、`handshake.peers[].age_ms ≥ 5000` 或未按 IPv4 升序、已加载模组同时把必需能力列为 `missing` 等。
- **不是兼容性判定器**：退出码 0 只表示报告结构符合本文档，不代表两端可以联机、B4-min 门禁通过或 B2 格式已启用；`--json` 摘要只是该脚本的输出，不是新的报告 schema。
- **测试**：`tests/test_rmod_compat.py`（35 个用例：schema 1/2、`handshake` `null`/对象/禁用/`last_gate`、各节错误与 warning、stdin/非 UTF-8 输入、CLI 退出码与确定性、真实宿主报告 fixture），`make test-rmod-compat` 已接入 `test-rmod-sdk` 与 `make ci`。`tests/fixtures/rmod_compat_host_schema2.json` 与 `rmod_compat_host_handshake.json` 取自 Linux 无头 `make test-runtime-mod` 真实导出的 `compatibility.json`（仅去掉 `disabled` 模块行使 fixture 可读，其余字段为宿主输出）；两个 fixture 与测试套捕获的 45 份真实导出均在 `--strict` 下 0 error / 0 warning。证据 [2027-01-01-rmod-compat-consumer.md](evidence/2027-01-01-rmod-compat-consumer.md)、[2027-01-01-rmod-compat-consumer-hardening.md](evidence/2027-01-01-rmod-compat-consumer-hardening.md)。

## 限制与后续

- **身份映射（B1.2b 已实现，但仅 host 侧无头验证）**：`<runtime_mods>/.identity/mapping.json` 承载逻辑键/映射版本/digest/content_hash/`legacy_ids`/`aliases`/`status`；所有映射 `id`/`legacy_ids` 预留（他人显式 claim 报 reserved 数字冲突，自动分配跳过）；逻辑键冲突记 `RM_CONFLICT_IDENTITY` 且不改映射；加载失败不改写文件并降级为 unavailable。**限制**：不自动创建 `legacy_ids`、不自动迁移/换号、无删除/孤儿清理 API、无引用解析（`unresolved` 恒 `[]`）、无跨端合并、无 per-mod 版本、无多存档目录隔离、无 F1 身份/映射展示；`content_hash` 只覆盖 `content_meta` 原始字节（不含资源/定义/mod 版本）；`status` 有效值由报告按加载情况计算，文件不被自动改写；未映射内容的数字 ID 首次归属仍受加载顺序/first-claim-wins/自动分配影响。真实游戏、Windows/Android、联机双实例未验证。
- **`resources` 是静态子集**：`effects_owners` 只列活动的 F21 client owner 及其所属模组 id（无归属的用 `null`），不是资源库状态；committed F22 resident 与排空状态不在报告里。`ldn_sockets` 为空（net 层未暴露 owner 归属）；`guest_blocks` 是 host arena span 数，不是 mod 级归属。`effects_owners` 在 Linux 无头以真实 `mailbox.inc` 状态机 + 假 ops 验证，Windows `EFFEKSEER=1` 实机未跑。
- **`formats`/`handshake` 不是实现声明**：`formats` 只述当前静态格式（content 1 / WID2），没有 save/icon/迁移信息；`handshake` 在运行时宿主初始化后为 HELLO/peer/stats 对象（未初始化/关闭后为 `null`），做过门禁后追加 `last_gate{quest,mode,verdict,peers,timed_out,summary}`（聚合摘要；**无**本地 `mapping` 摘要、逐项 `missing[]/conflicts[]` 数组，不伪造）；`enabled:false` 仅表示开关关闭；`peers` 为空可能只是尚无 HELLO 或离线。B4-min 门禁未达成，B2 格式 v2 仍禁用；真实游戏/双实例/Windows/Android 未验证。
- **`modules` 未导出的设计字段**：`dependencies`、`error`、`registration.result.rolled_back`、`identity.mapped` 未实现；`reason` 是粗粒度安全码（`missing_capabilities`/`load_failed`/`content_rejected`/`content_unavailable`），不替代 F1/日志里的完整原因与阶段。
- **采样而非原子快照**：各段在导出瞬间收集，可能相差极短时间；报告不含时间戳，同一状态重复导出应逐字节确定。写入仍是 `compatibility.json.tmp` + 原子替换；`.tmp` 已存在时导出失败并保留旧报告。
- **未实机**：Linux 无头/CI 验证；真实游戏、Windows/Android、联机、特效启用版对照未验证。
