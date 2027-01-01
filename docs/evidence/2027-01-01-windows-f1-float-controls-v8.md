# Windows x64 实机验证：F1 浮点滑块、精确输入与单项复位（W13/V8）

验证时间：2027-01-01（Asia/Shanghai）。

范围：在 Windows x64 桌面实机上，对 PR #109（`Add sliders, precise entry and individual reset for Runtime Mod floats in F1`，合并提交 `d506a39d`）合入后的 F1 设置面板做真实交互验证。只使用隔离构建和隔离运行目录，不改动本机已安装预览包，也不触碰并行任务目录。

被测基线：`master` `6502a6989271159de399131b03c61229e6bd9232`（Merge PR #114，包含 PR #109）。

补充复测（2027-01-01）：在同一隔离构建上补测确认键打开精确输入编辑器（§3.11），窗口 1920×1080；其余结果保留。

## 1. 构建与运行条件

- 构建：Windows x64，MSYS2 UCRT64，`RUSTUP_TOOLCHAIN=stable-x86_64-pc-windows-gnu`，`VERSION=1.1-preview`，`EFFEKSEER=1`，复用未变更对象缓存；构建退出码 0。
- 产物：`mhguxx-relink.exe`，63,937,024 字节，SHA-256 `A54269861CD07B59C09BF4C0B2057610ADD8D8DEAC936E17D036AD6B38440591`。
- 游戏：Windows x64 正版 1.4.0 数据；独立运行目录，`SaveLocation` 指向运行目录自身，启用单个隔离 Lua 探针，不改存档或已安装目录。
- 桌面实际分辨率 1024×768；请求 `MHGU_WINDOW=1280x720` 时窗口/截图被桌面钳制为 1008×567，日志仍记录配置尺寸 1280×720。多分辨率测试另覆盖 640×360（仅布局、已保存值回显、点击数值打开编辑器）与 340×360 窄布局（仅精确输入/键盘步进）；完整交互见 §3.9。
- 语言：中文；菜单缩放 100%（窄布局测试临时改为 120% 以触发 `rw < font*22` 的列表回退分支，测试后恢复 100%）。

## 2. 探针与行定义

隔离运行目录中只放一个 Lua 探针 `v8-f1-float-probe`（`rmod_check`：0 error / 0 warning），在 F1 → 模组 → Runtime-Mod → V8 F1 Float Probe → 设置中注册 5 行：

| 行 | 类型 | 默认值 | 约束/步长 |
| --- | --- | --- | --- |
| Wide range | float | 80 | 有界 50..10000，step 50 |
| Rate | float | 1.5 | 有界 0..10，step 0.5 |
| Unbounded | float | 2 | 未声明边界，step 0.25 |
| Neighbor toggle | bool | 开 | — |
| Mode | choice | Alpha | Alpha / Beta |

探针在宿主 `settings_save` 时把五个值写入日志；配置保存路径为隔离运行目录下的 `runtime_mods/v8-f1-float-probe/config.ini`（不随仓库提交）。原始截图编号（`v8_*.png`）与逐轮日志仅作为本次会话证据保留，不提交仓库；仓库仅附 4 张脱敏截图于 `v8-windows-f1/`（见 §5）。

## 3. 实测结果

### 3.1 初始布局与默认值（1008×567）

进入探针设置页后五行顺序、默认值与注册值一致：`wide=80`、`rate=1.5`、`free=2.00`、`neighbor=开`、`mode=Alpha`。有界浮点行显示滑块轨道、当前值、单项复位箭头（未改动时箭头为灰色）；`free` 未声明边界，不显示滑块与复位箭头，但保留步进能力。截图：`v8_05b_after_keys.png`。

### 3.2 滑块拖动、步长对齐与上下限

- 按住拖动 `wide` 滑块由 x=482 至 x=600：显示 4850（对齐到 step 50）。`v8_06_wide_drag_mid.png`。
- 继续拖至 x=800：显示 10000（上限）；松开鼠标后保持 10000。`v8_07_wide_drag_high.png`、`v8_08_wide_high_released.png`。
- 由 x=720 拖至 x=420：显示 50（下限）。`v8_09_wide_drag_min.png`。
- 单项复位箭头在悬停时显示提示 `重置 80`；滑块与复位箭头点击区域分离，拖动结束停在箭头上不触发复位。

### 3.3 精确输入与边界拒绝

- 点击 `wide` 数值区打开键盘编辑器，标题为 `Wide range [50 ... 10000]`，预填当前值。`v8_10_precise_keyboard.png`。
- 输入 `1234.5` 并确认：接受并显示 1234.5，不受 step 50 限制。`v8_11_precise_typed.png`、`v8_12_precise_applied.png`。
- 输入上限 `10000`：接受。`v8_13_precise_max.png`。
- 输入越界 `10000.5`：拒绝，键盘保持打开，红字显示允许范围 `[50 ... 10000]`，原值未被改写。`v8_14_precise_oob.png`。
- 输入下限 `50`：接受。`v8_15_precise_min.png`。

### 3.4 单项复位隔离

先构造混合状态：`rate=3.125`（精确输入）、`free=2.25`（聚焦后 Right 步进 +0.25）、`neighbor=关`、`mode=Beta`、`wide=50`。`v8_16_pre_reset_state.png`、`v8_16a_mode_dropdown.png`。

悬停 `wide` 复位箭头显示 `重置 80`（`v8_17_reset_hover.png`）；点击后仅 `wide` 恢复注册默认 80，`rate=3.125`、`free=2.25`、`neighbor=关`、`mode=Beta` 均保持不变。`v8_18_reset_wide.png`。

### 3.5 键盘与虚拟手柄步进

- 键盘：`wide` 行聚焦后 Right 使 80→130，Left 使 130→80。`v8_19_keyboard_step_right.png`、`v8_20_keyboard_step_left.png`。
- 手柄：附加虚拟手柄（日志 `[input] gamepad in use: Virtual pad 1 (1234:0001)`，`v8_21_vpad_attached.png`）；Dpad Right 使 `wide` 80→130，Dpad Left 使 130→80。`v8_22_gamepad_step_right.png`、`v8_23_gamepad_step_left.png`。

### 3.6 Discard（从未保存配置）

修改若干值后不保存，连续 Esc 回到主菜单时弹出中文“未保存的改动”对话框（取消 / 保存并关闭 / 放弃并关闭）。`v8_27_unsaved_dialog.png`。

点击“放弃并关闭”：overlay 关闭，`config.ini` 未生成；重新打开 F1 并进入探针设置，五行全部恢复注册默认值。`v8_28_after_discard_closed.png`、`v8_29_after_discard_reopen.png`、`v8_30_after_discard_defaults.png`。

### 3.7 Save 与重启持久化

- 通过精确输入/步进/下拉设置 `wide=1234.5`、`rate=3.125`、`free=2.25`、`neighbor=关`、`mode=Beta`，界面显示未保存改动状态。`v8_31_save_setup.png`。
- Ctrl+S 保存：界面显示“已保存”（`v8_32_after_save.png`），日志输出：
  `[rm:v8-f1-float-probe] v8-f1-float-probe saved wide=1234.5 rate=3.125 free=2.25 neighbor=false mode=Beta`
- 落盘 `config.ini` 精确为：
  `wide=1234.5` / `rate=3.125` / `free=2.25` / `neighbor=false` / `mode=Beta`（每行一项）。
- 结束进程并重启游戏，进入同一探针设置页：五个值均从配置文件恢复为上述已保存值。`v8_33_after_restart_persisted.png`。

### 3.8 重载后的 Reset 与 Discard 语义

- 已保存值 `wide=1234.5` 时再次进入设置，点击 `wide` 复位箭头：`wide` 回到“注册默认 80”，其余四项仍为已保存值。`v8_34_reset_after_reload.png`。
- 不保存，Esc 序列进入未保存改动对话框（`v8_35_discard_dialog_after_reload.png`），选择“放弃并关闭”后重开：`wide` 回到已保存值 1234.5，其余四项也保持已保存值，`config.ini` 未被改写。`v8_36_discard_restores_saved.png`。

### 3.9 多分辨率与窄布局

- **640×360（仅布局、回显、点击入口 3 项）**：本分辨率只验证以下 3 项——F1 → 模组 → Runtime-Mod → 探针设置布局正常，两个有界浮点行仍显示滑块与复位箭头；已保存值 1234.5/3.125/2.25/关/Beta 正确显示；点击 `wide` 数值区仍能打开精确输入键盘，标题显示 `[50 ... 10000]`。截图：`v8_37a_res640_f1.png`、`v8_37b_res640_mods.png`、`v8_37_res640_settings.png`、`v8_38_res640_precise_open.png`。滑块拖动、精确输入提交与越界拒绝、单项复位、键盘/虚拟手柄步进、Discard/Save/重启持久化等完整交互只在 1008×567 下运行（见 §3.1–§3.8、§3.10），640×360 未运行这些项目，不计入该分辨率的完整交互结论。
- **340×360 窄布局（MenuScale=120）**：行宽低于 `font*22`，两个有界浮点行按设计隐藏滑块轨道，改为普通数值行，值仍完整显示且可点击打开精确输入（标题 `Wide range [50 ... 10000]`）；输入 `77.5` 被接受（`v8_43_narrow_precise_applied.png`），随后 Right 步进到 `127.5`（+50，`v8_44_narrow_key_step.png`）。`v8_41d_narrow340_settings.png`、`v8_42_narrow_precise_open.png`。
- **窄布局限制**：在 340×360 的窄回退分支中，单项复位箭头随滑块一起不显示，未把“窄布局下的单项复位”计为通过；该布局下仅验证了布局、精确输入与键盘步进。PR #109 的说明明确窄布局保留步进控件，未承诺复位图标；若要覆盖小屏触控/窄窗口，建议后续单独评估是否把复位保留为独立入口。
- 另外尝试了 320×180：因窗口高度不足，F1 面板头部/标签区被压缩并裁切，属于窗口整体最小可用高度问题，与 PR #109 的浮点控件无关，未计入本轮通过项。

### 3.10 触屏模式的 −/+ 步进（可测范围内，1008×567）

Windows 桌面无真实触摸屏硬件。临时在隔离配置设置 `[Touch] Enable=On` 并重启，日志 `[touch] on-screen controls shown`，F1 设置页各行右侧出现 `−` / `+` 按钮；用桌面鼠标点击这些按钮验证触屏模式的步进路径（不等同于 Android/OHOS 真实手指触摸）：

- `wide` +：1234.5→1284.5（+50，`v8_50_touch_wide_plus.png`）；`wide` −：1284.5→1234.5（`v8_53_touch_wide_minus_ok.png`）。
- `rate` +：3.125→3.625（+0.5，`v8_52_touch_rate_plus.png`）；`rate` −：3.625→3.125（`v8_54_touch_rate_minus.png`）。
- `free`（无边界）+：2.25→2.50（+0.25，`v8_55_touch_unbounded_plus.png`）；说明未声明边界的浮点在触屏模式也有步进按钮。
- 本轮触屏修改未执行保存，测试后恢复 `[Touch] Enable=Off` 并结束进程，已保存配置仍为 3.7 的 `config.ini`。

### 3.11 确认键打开精确输入键盘（补充复测，1920×1080）

在同一个隔离构建（SHA-256 `A54269861CD07B59C09BF4C0B2057610ADD8D8DEAC936E17D036AD6B38440591`）与隔离运行目录上补充复测；本次窗口/截图尺寸为 1920×1080，配置沿用已保存的 `wide=1234.5`、`rate=3.125`、`free=2.25`、`neighbor=false`、`mode=Beta`。进入探针设置页后 `Wide range` 行默认聚焦：

- **键盘确认**：按 `Return`，打开精确输入键盘，标题 `Wide range [50 ... 10000]`，预填当前值 `1234.5`，光标位于末尾。原始截图 `v8c_08_confirm_kb_editor.png`，缩略附件 [confirm-key-keyboard-editor.png](v8-windows-f1/confirm-key-keyboard-editor.png)。
- **手柄确认**：附加虚拟手柄（日志 `[input] gamepad in use: Virtual pad 1 (1234:0001)`）。宿主按 `runtime/menu_confirm.h`/`overlay.cpp` 沿用游戏菜单确认策略，把物理确认按钮映射为 ImGui 语义 `GamepadFaceDown`；本次运行的菜单提示为 `B 确认`、`A 返回`（Runtime-Mod 列表页底部提示见 [confirm-key-gamepad-prompt-b.png](v8-windows-f1/confirm-key-gamepad-prompt-b.png)）。按提示的确认键（物理 East/B，虚拟手柄 SDL button 1）后同样打开精确输入键盘，标题与预填值一致。原始截图 `v8c_14_pad_confirm_b_editor.png`，缩略附件 [confirm-key-gamepad-confirm-b-editor.png](v8-windows-f1/confirm-key-gamepad-confirm-b-editor.png)。按提示的返回键（物理 South/A）取消编辑器并回到探针设置页，`Wide range` 仍为 `1234.5`，其余四项不变（`v8c_15_after_pad_cancel.png`）。
- 确认键验证过程中未输入或保存任何值；结束后 `config.ini` 仍为 `wide=1234.5` / `rate=3.125` / `free=2.25` / `neighbor=false` / `mode=Beta`，SHA-256 `64F2F49646FF55252E92BF49BB6CB21F6966793DD07E40065C6A4711A9DA996E` 与测试前一致。
- 本轮为 1920×1080 窗口，F1 探针设置页定位、聚焦与上述确认键路径正常；不等同于 2560×1600 覆盖，更大分辨率仍保留待验。

## 4. 结论

- **Windows x64 实机（1008×567）**：PR #109 的完整交互通过——有界浮点滑块拖动可跨越 50..10000、按步长对齐并到达两端点；点击数值可精确输入且拒绝越界；单项复位只改目标行；键盘与虚拟手柄步进正常；Save/Discard/重启持久化以及重载后的 Reset/Discard 语义一致；触屏模式 −/+ 仅用鼠标点击验证。补充复测（1920×1080）：键盘 `Return` 与手柄提示的确认键（本次为 B）均可打开精确输入键盘，取消后配置不变。
- **640×360**：仅验证布局、已保存值回显、点击数值打开编辑器 3 项；其他交互未运行。
- **340×360 窄布局**：滑块与单项复位入口隐藏；仅精确输入与键盘步进通过，单项复位未计入通过项。
- 本次未观察到宿主崩溃、错误回退、配置格式异常或影响其他设置行的副作用；未修改 ABI、导出、存档或配置格式。
- 未覆盖/限制：真实触摸屏硬件/移动端真机触摸（仅鼠标点击触屏模式按钮）；2560×1600 等更大桌面分辨率（首轮本机桌面 1024×768 限制，覆盖 1008×567、640×360、340×360；补充复测覆盖 1920×1080 的布局与确认键路径，仍未覆盖 2560×1600）；320×180 因整体最小高度不足未纳入；340×360 窄布局下单项复位入口隐藏。

## 5. 附件截图（脱敏）

以下截图只包含游戏画面与探针设置面板，不含本地路径、账号名或配置文件内容：

- 精确输入越界 `10000.5` 被拒绝，键盘保持打开并红字显示允许范围 `[50 ... 10000]`：[precise-out-of-range.png](v8-windows-f1/precise-out-of-range.png)。
- 单项复位前：`wide=50`，`rate=3.125`、`free=2.25`、`neighbor=关`、`mode=Beta`，悬停显示“重置 80”：[reset-before.png](v8-windows-f1/reset-before.png)。
- 单项复位后：仅 `wide` 恢复注册默认 80，其余四项保持不变：[reset-after.png](v8-windows-f1/reset-after.png)。
- 340×360 窄布局：隐藏滑块与单项复位入口，值完整显示：[narrow-340x360.png](v8-windows-f1/narrow-340x360.png)。
- 键盘 `Return` 打开精确输入键盘（标题 `Wide range [50 ... 10000]`，预填 `1234.5`）：[confirm-key-keyboard-editor.png](v8-windows-f1/confirm-key-keyboard-editor.png)。
- 手柄确认键（本次菜单提示为 B）打开精确输入键盘（标题与预填值同上）：[confirm-key-gamepad-confirm-b-editor.png](v8-windows-f1/confirm-key-gamepad-confirm-b-editor.png)。
- 本次运行手柄菜单提示 `B 确认 / A 返回` 的放大裁切：[confirm-key-gamepad-prompt-b.png](v8-windows-f1/confirm-key-gamepad-prompt-b.png)。
