# F1 分组展开状态隔离

2027-01-01，基于 [0eb0c1f](https://github.com/MHRelink/MHGUXX-Relink/commit/0eb0c1f645e2de04062b62d46535ad6a38dd129f)，跟进 [#113 审查意见](https://github.com/MHRelink/MHGUXX-Relink/pull/113#issuecomment-8269627810)。本轮仅 Linux 无头测试。

## 复现与修复

在两个 Lua 模组中各注册一个布尔设置 `flag`，分别在 `settings_groups.ini` 中配置以下分组。进入第一个模组的设置页，展开分组，返回列表后进入第二个模组。面板按行 ID 在 `rm_open_groups` 中记录展开状态，旧代码为两组生成了同一个键。

| 模组 ID | 分组配置 | 旧行 ID | 新行 ID |
| --- | --- | --- | --- |
| `a.b` | `c = First \| flag` | `rm-group.a.b.c` | `rm-group.a.b:c` |
| `a` | `b.c = Second \| flag` | `rm-group.a.b.c` | `rm-group.a:b.c` |

两段 ID 均允许点号，`name_ok` 均拒绝冒号。新格式只替换两段之间的分隔符。最长行 ID 为 89 字节，含结尾空字符可放入 96 字节缓冲区。普通设置 ID、配置文件、翻译键和 ABI 均未改动。展开状态仅保存在面板内存中。

## 回归检查

- 在旧实现上用 Lua 5.4 读取两个真实设置页，比较分组行 ID 的不等断言失败，3340 项中仅此一项失败。修复后分别断言两个完整 ID。
- `make ci` 通过。[宿主测试](../../tests/test_runtime_mod.c) 在 LuaJIT 和 Lua 5.4 下各 3341 项零失败，覆盖独立分组行、空组、重复组回退及平铺页。
- `make test-settings-panel` 通过。[面板测试](../../tests/test_settings_panel.cpp) 用模拟行和手柄输入展开第一组，切换到第二页确认初始折叠，展开再收起第二组，返回第一页确认子项仍可选。整个操作未置脏。
- 未安装 wamrc，跳过 WASM AOT。未在原生 Windows、Wine 游戏、Android 或 OHOS 上复测本次修复。
