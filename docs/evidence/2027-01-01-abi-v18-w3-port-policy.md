# V18 B4-min W3 传输后续：可配置握手端口与 `rm.net_ldn_open` 保留端口冲突策略（仅离线）

- 日期：2027-01-01
- 分支：`feat/abi-v18-w3-port-policy`
- 议题：[#85](https://github.com/MHRelink/MHGUXX-Relink/issues/85)（`W3` 端口配置与冲突策略）
- 验证边界：**仅 Linux 无头 / 离线单测（未实机）**。F_AUX 可选路径与真实双实例联机投递仍待后续（不改动网络协议 wire format）。

## 1. 改动范围

1. **`runtime/mod_handshake.{h,c}`**：
   - 新增纯解析函数 `rm_hs_port_from_env(value, default_port)`：严格解析十进制 `1024..65535`，自动拒绝与既有 Relink 虚拟 UDP 端口（`47318` hitsync、`47319` latejoin、`47321`/`47322` live-join、`47350` MSYNC）冲突，非法/越界/冲突均回退 `default_port`（`47360`）。
2. **`runtime/net/net.h`、`runtime/net/handshake.c`、`runtime/net/vsock.c`、`runtime/net/ldn.c`**：
   - 新增 `handshake_udp_port()`（默认 `RM_HANDSHAKE_UDP_PORT=47360`，`handshake_init()` 启动时读取 `MHGU_RM_HANDSHAKE_PORT` 一次）。
   - `vsock_deliver()` 入站拦截与 `ldn_send()` B-entry 隔离放行统一使用 `handshake_udp_port()`。
3. **`runtime/net/ldn_mod.h`、`runtime/runtime_mod_net.c`、`runtime/main.c`**：
   - `RmNetLdnOps` 追加可选内部回调 `reserved_port`（`main.c` 绑定 `handshake_udp_port`）；`rm_host_net_ldn_open()` 明确拒绝模组绑定当前握手保留端口（默认 `47360`），返回清晰错误 `"net_ldn_open: UDP port <p> is reserved for runtime mod handshake"`，避免静默收不到包。
4. **测试**：
   - `tests/test_handshake.c`：+16 项断言（`1404 checks, 0 failures`）覆盖 `rm_hs_port_from_env` 边界、格式错误与 5 个既有保留端口冲突。
   - `tests/test_runtime_mod.c`：+2 项断言（`3384 checks, 0 failures`）覆盖 `rm_host_net_ldn_open(..., 47360)` 拒绝与报错文案。

## 2. 不变量守卫

- 公共 ABI 不变：`RmHostApi` v18 = 1016 B，v17 = 992 B，v13 = 944 B。
- 宿主导出不变：**73** 项。
- `compatibility.json` schema 不变：**2**；wire format、存档与默认行为（47360）不变。

## 3. 离线验证结果

- `make test-handshake`：`1404 checks, 0 failures`（`-Wall -Wextra -Werror`）
- `make test-runtime-mod`（LuaJIT & Lua 5.4）：`3384 checks, 0 failures`
- `PATH="/usr/bin:/bin:$PATH" make ci`：退出码 0
- `make test-docs-links`：0 断链
- `make -j$(nproc)`：主程序 `build/mhguxx-relink` 链接通过
