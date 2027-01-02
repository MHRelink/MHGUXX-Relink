# MHGU CLOUD · MHGUXX-Relink

本目录的 CLOUD 集成和存档转换代码随本仓库采用木兰宽松许可证第 2 版（MulanPSL-2.0，见仓库根目录 `../LICENSE`），作者署名为 MEKCCK 与 NovemLaurant (CLOUD integration)，署名保留在仓库根目录 [`../THIRD_PARTY_NOTICES`](../THIRD_PARTY_NOTICES)。第三方依赖保留各自的许可，见 [`licenses/Android-dependencies.txt`](licenses/Android-dependencies.txt) 和 [`licenses/PC-dependencies.txt`](licenses/PC-dependencies.txt)。

安卓端云存档的以下改进移植自 **XTH** 的 **MHGU-Xth 0.2.6**（MIT），在作者许可下按本仓库的 MulanPSL-2.0 再许可，并在文件头部保留 XTH 的版权与来源说明：

- 暂存式下载/恢复事务（`CloudCore`：校验、pending 暂存、journal 记录存档目录与当前存档 SHA-256、下次启动前备份并替换 `system`/`system_backup`、下载后游戏又保存过则拒绝恢复）。
- 私有凭据持久化（`CloudAccount`：`AtomicFile` 权威存储、旧版偏好迁移、兼容镜像；凭据永不写入日志）。
- 游戏保存完成后的自动云存档提示（`CloudSavePrompt` + `runtime/services/fs.c` 的 Android 提交事件钩子 + `MHGUActivity.nativeCloudSaveSnapshot`/`onGameSaveCompleted`；鸿蒙端为同一 `fs.c` 钩子经 `ohos_ui_request(20)` 触发启动器的 `offerCloudSave()` 弹框并上传）。
- `CloudLayout` 的存档目录解析（适配本仓库的 `save/save_0` 布局，不是 XTH 的 `Saves/`）。

这些改进在 Android 和鸿蒙手机端生效；`cloud/pc` 与 Windows/Linux 云存档面板共用同一 Rust 库和面板代码。

## 实现说明

- 安卓端位于 `android/java/io/github/mhsave/`（`SaveConverter`、`SaveArchive`、`ZipExporter`、`WebDavClient`）和 `android/libs/` 的六个网络依赖 JAR。`WebDavClient` 按解码后的路径段匹配目录，兼容中文路径的大小写百分号编码，区分目录不存在和空目录。界面及存档写入由 `CloudActivity` 和 `CloudFiles` 负责。
- 安卓端云存档事务与自动提示位于 `android/java/io/github/morerokk/mhguxxrelink/`：`CloudCore`、`CloudAccount`、`CloudSavePrompt`、`CloudLayout`，由 `CloudActivity` 和 `MHGUActivity` 调用。`CloudFiles` 仍负责本地归档（`MHGUCloud/archives`）与实时存档读取。安卓端不新增任何 JAR 依赖。
- 存档槽为 `<存档目录>/save_0`。`CloudLayout` 按原生运行时相同的顺序解析存档目录：`env.txt` 中非空的 `MHGU_SAVE_DIR` → `mhguxx-relink.ini` 的 `[Android] SaveFolder`（非空）→ `<文件目录>/save`；相对路径以文件目录为基准。`runtime/settings_panel.cpp` 的 `open_cloud` 把实时 `system` 的绝对路径传给 `MHGUActivity.openCloud`，`CloudActivity` 用其父目录作为 `save_0` 槽。
- **鸿蒙手机端（OHOS）** 由 HAP 启动器实现，功能与 Android 端对齐：`ohos/mhgu-hap/entry/src/main/ets/pages/Cloud.ets`（全屏云存档页）、`common/CloudArchive.ets`（本地归档/打包）、`common/CloudCore.ets`（暂存/恢复事务）、`common/WebDav.ets`（WebDAV）、`common/SaveConvert.ets`（MHGU/MHXX 转换，与 XTH 逐字节相同）、`common/SecureStore.ets`（HUKS 加密凭据）。启动器入口同时处理 `ohos_ui_request(20)` 的自动保存后上传提示；与 Android 的逐项对齐记录见 `docs/PARITY-ANDROID-OHOS.md`。
- **Windows / Linux 桌面端**共用 `cloud/pc` 的独立 Cargo 包：`convert.rs` 负责存档转换，`local.rs` 负责本地备份和安全写入，`dav.rs` 处理 WebDAV 与下载后布局检查，`lib.rs` 与 `runtime/cloud.h`、`runtime/cloud_panel.cpp` 接入游戏设置界面。Windows 构建把 `cloud/pc` 编译为 `build/mhgu_cloud.dll`，Linux 构建编译为 `build/libmhgu_cloud.so`，面板从可执行文件旁加载（Windows 用凭据管理器保存账号；Linux 见下方“Linux 云存档”）。
- 桌面端、Android、鸿蒙均使用现有游戏存档作为目标格式模板，转换库可双向转换。游戏里的下载操作将 MHXX 转为 MHGU，上传写入 MHGU 目录。

## 云存档文件名：统一 `Relink_` 前缀，兼容 XTH 与无前缀

所有平台上传云存档时统一使用 **`Relink_<folder>_<timestamp>.zip`**，不再用文件名前缀区分设备来源：

- Android 自动云存档（`CloudCore.uploadSnapshot`）与手动上传（`CloudCore.upload`、`CloudActivity.backup`）：`Relink_MHGU_<毫秒时间戳>.zip` / `Relink_MHXX_<毫秒时间戳>.zip`。
- 鸿蒙手机（`CloudArchive.snapshotName`，手动上传与存档完成后的自动提示共用）：`Relink_MHGU_<毫秒时间戳>.zip`。
- Windows / Linux 面板（`runtime/cloud_panel.cpp`）：`Relink_MHGU_<yyyyMMdd_HHmmss_...>.zip`。

同步的**读取端不按前缀过滤**：云端目录里任何 `.zip` 都会被列出、可下载/恢复（Android、鸿蒙和 Windows/Linux 桌面端现在都只列出 `.zip`，不区分大小写；目录里的其他文件会被忽略），包括：

- 本项目各平台新上传的 `Relink_*`；
- XTH 上传的 `OHOS_MHGU_*.zip`、`Android_MHGU_*.zip`、`PC_MHGU_*.zip`；
- 旧的无前缀文件（如 `MHGU_2026...zip`、`save.zip` 等任意 `*.zip`）。

本地归档名（Android/鸿蒙 `MHGUCloud/archives` 下的 `MHGU_*`、`from_*`、`backup_*`，桌面端同目录下的 `Relink_MHGU_*`、`from_*`、`backup_*`）只在各机本地使用；上传到云端时使用上面的 `Relink_` 名称。`Relink` 前缀不代表特定平台，只表示“由 MHGUXX-Relink 上传”。

## XTH 云存档压缩包兼容

XTH 打包的云存档 ZIP 使用标准 ZIP method 8（deflate）：XTH Android 的 `ZipExporter` 用 Java `ZipOutputStream` 写出带 data descriptor 的 deflate 条目（本地头 CRC/大小为零，真实值在中央目录）；XTH PC 的 `pack_system` 写出 raw deflate 条目（本地头即带 CRC/大小）。这些 ZIP 和本项目的 ZIP 放在同一个坚果云目录里，所以**所有版本都必须能读取**：

- **Windows / Linux 云存档面板**（`cloud/pc/src/zip.rs`）：`flate2::DeflateDecoder` 支持 method 0（存储）和 method 8（deflate），data descriptor 以中央目录为准；`cargo test` 中的 `xth_java_style_deflate_with_data_descriptor_is_accepted`、`xth_pc_style_raw_deflate_is_accepted`、`xth_style_deflate_accepts_the_title_folder_and_backup_too` 覆盖 XTH Java/PC 两种布局及目录/备份条目。
- **Android**（`android/java/io/github/mhsave/SaveArchive.java`）：`java.util.zip.ZipInputStream` 支持存储、deflate 与 data descriptor；`cloud/tests/XthZipCompatTest.java` 覆盖 XTH Java/PC 布局、目录/备份条目、MHGU/MHXX 大小和 CRC 校验。
- **鸿蒙手机**（`ohos/mhgu-hap/entry/src/main/ets/common/CloudArchive.ets`）：自定义解析器已在 `4fe7d9b` 补上 method 8（HAP 的 NAPI 从 `libmhgucore.so` 的 zlib 做 raw inflate）；现在上传统一为 `Relink_MHGU_<毫秒>.zip`，XTH 的 `OHOS_*`、`Android_*`、`PC_*` 和无前缀旧包仍由各端列表接受（列表只看 `.zip`，不按前缀过滤）。

因此 XTH 早期版本上传的 deflate 压缩包现在 Windows、Linux、Android、鸿蒙四端都能下载/恢复；新增回归测试防止以后改动破坏兼容。

### Linux 云存档

- Linux 构建与 Windows 使用同一套面板代码（`runtime/cloud_panel.cpp`）和 Rust 库（`cloud/pc`）。`make` 会在构建 `build/mhguxx-relink` 时自动把 `cloud/pc` 编译为 **`build/libmhgu_cloud.so`**（需要 Rust stable + Cargo），并复制 `build/licenses/MHGUCloud-ThirdParty.txt`；`make dist` 的 Linux 包会一并带上 `libmhgu_cloud.so` 和许可文件。
- 启动后按 **F1 → Display → MHGU CLOUD**，界面/操作与 Windows 面板一致：选择 MHGU/MHXX 云端目录、本地存档，备份与上传、下载/覆盖/恢复、连接设置、使用说明和提示。
- Linux 没有 Windows 凭据管理器：邮箱、应用密码和“覆盖前备份原档”保存在 **`$XDG_CONFIG_HOME/mhguxx-relink/cloud.conf`**（未设置 `XDG_CONFIG_HOME` 时为 `~/.config/mhguxx-relink/cloud.conf`），权限固定为 `0600`，内容为明文（与界面中的明文输入一致；不会写入日志）。`MHGU_CLOUD_CONFIG_DIR` 环境变量可覆盖目录，供测试使用。点“清除已存凭据”会删除该文件并清空输入框。
- 本地归档目录与 Windows 相同：`<save_0 的上级目录>/MHGUCloud/archives`。自动上传提示（存档完成后弹窗）仍只在 Android/鸿蒙提供；Linux 用面板手动“备份与上传”。
- 构建若缺少 Rust/Cargo，`make` 会在构建 `libmhgu_cloud.so` 时停下；请先安装 Rust stable 或使用已带 `.so` 的发布包。若 `libmhgu_cloud.so` 缺失，面板会显示“无法加载 libmhgu_cloud.so，请检查版本”，其余功能不受影响。

### 安卓端安全恢复流程（XTH 改进）

- **下载只暂存，不直接覆盖**：从云端选择“下载并覆盖”，或从本地存档选择“覆盖本地存档”时，存档先校验（含完整的 Switch 分区表检查；MHXX 还会先检查 3DS 布局并用当前 MHGU 存档转换），随后写入 `MHGUCloud/pending/system` 与 `MHGUCloud/pending/restore.journal`。journal 记录 `save_0` 的规范路径和当前 `system` 的 SHA-256（没有当前存档时记为 `-`）。游戏存档此时完全不变。
- **下次启动应用**：`MHGUActivity.onCreate` 在原生运行时启动前调用 `CloudCore.applyPending`。它再次核对存档目录与当前 `system` 的哈希，先把当前 `system` 和 `system_backup` 备份到 `MHGUCloud/backups/<时间戳>/`，再以原子写入替换 `system` 和 `system_backup`，最后删除 journal 与 pending。两个文件始终一起替换。
- **拒绝覆盖**：如果下载/暂存之后游戏又保存过（当前 `system` 哈希与 journal 不符）、存档目录改变了、暂存文件损坏，恢复会被拒绝，当前存档保持不动，pending 被清除，并在 `MHGUCloud/pending/failed-<时间戳>.txt` 留下原因。`CloudActivity` 的“云存档恢复”页面会显示最近一次拒绝记录，菜单项也会提示。
- **未完成的游戏保存**：若上次退出时游戏正好在提交存档（`save_0/system.mhgu-commit` 或 `system_backup.mhgu-commit` 尚在），`applyPending` 会暂缓恢复并保留 pending，让原生运行时（`runtime/services/fs.c` 的 `fs_recover`）先完成那次保存，下次启动再判断是否恢复。
- **应用方式**：暂存完成后界面显示“云存档已暂存”，选择“重启并应用”会通过 `RestartActivity` 结束并重启应用，新进程启动时执行上述恢复。`云存档恢复` 页面可随时查看待应用状态并重启应用；带着未应用的暂存存档选择“返回游戏”时也会再次提醒。重启会关闭当前游戏，未保存的进度不会保留。
- 旧版的“下载覆盖前备份原档”开关已移除：恢复事务始终先备份当前存档，无需也无法关闭。
- 兼容性：`CloudFiles.restore` 保留给旧测试与工具使用；界面不再调用它。

### 自动云存档提示（XTH 新增）

- **事件驱动，无定时器/文件监视**：`runtime/services/fs.c` 仅在 Android 构建中挂接主存档槽（`save_0`）的 `Commit`。游戏保存分两次提交（先 `system`，约一秒后 `system_backup`）：第一次提交成功后记 `cloud_system_committed` 并保持互斥锁状态；第二次提交成功后才在释放锁后调用 `MHGUActivity.onGameSaveCompleted()`（通过 `SDL_GetAndroidActivity()` 的 JNI 静态方法）。其他存档槽、SD 卡写入、Linux/PC 构建完全不触发。
- **只上传不可变快照**：`nativeCloudSaveSnapshot`（JNI 符号 `Java_io_github_morerokk_mhguxxrelink_MHGUActivity_nativeCloudSaveSnapshot`）在 `cloud_save_mu` 保护下，仅当 `!fs_writing()` 且 `!cloud_system_committed` 时读取 `save_0/system`；文件必须正好 `0x4eb8bc`（5,159,100）字节。路径与 `open_cloud` 相同（非空 `MHGU_SAVE_DIR` 优先，否则 `g_save_dir`）。Java 侧最多重试 10 次、每次间隔 200 ms。
- **提示**：只有已保存凭据（`CloudAccount.authenticated` 非空）时才提示；否则静默跳过。提示标题“云存档 / Cloud save / Guardado en la nube / 클라우드 저장”，正文“游戏保存完成，是否保存一份云存档？ / Game saved. Upload a cloud copy?”，按钮“是/否”。语言取自 `mhguxx-relink.ini` 的 `[Application] Language`，回退到系统语言。
- **仅在玩家选“是”后上传**：确认后才创建单线程 worker；用 `CloudCore.uploadSnapshot` 打包为单个 `system` 的 ZIP，上传到 `/MH存档/MHGU/Relink_MHGU_<毫秒时间戳>.zip`（`WebDavClient` 上传后回读校验，且不覆盖同名文件）。上传失败只弹出“云存档上传失败，本地存档已保存，可到云存档页面重试”，不记录服务器响应或凭据，本地存档不受影响。提示生命周期跟随 `MHGUActivity`：`onCreate` 创建、`onResume` 恢复显示、`onPause` 暂停、`onDestroy` 关闭。上传进行中若游戏又完成一次保存，会排队到上传结束后再次询问；对话框显示期间到来的一次保存与当前提示合并——玩家点“是”时上传的是当下最新的原生快照，点“否”则不上传。
- 自动上传与云存档页的“备份并上传”互不冲突：前者只读原生快照，后者仍先写本地归档再上传。

### 凭据持久化（XTH 改进）

- 新版权威存储：应用私有目录 `<filesDir>/cloud-account.bin`，用 `android.util.AtomicFile` 写入（带魔数、邮箱、应用密码）；提交在 `CloudAccount.enableSavePrompt` 中同步完成，进程随后被 `RestartActivity` 结束时凭据已在磁盘上。
- 从旧版升级：旧版 `CloudActivity` 把邮箱和用 AndroidKeyStore 密钥 `mhrelink.cloud.dav` 加密的应用密码存在 `mhrelink-cloud` SharedPreferences（键 `user`、`secret`）。首次 `CloudAccount.load` 读不到新文件时会解密并迁移到新文件；密钥不可用时仅预填邮箱并提示重新输入应用密码。
- 降级兼容：保存新凭据时同时把邮箱与 AndroidKeyStore 加密后的应用密码写回 `mhrelink-cloud`（镜像）；新文件始终是权威来源，镜像失败不会丢失新凭据。
- 输入为空或不完整时不会清除已保存账号（例如生命周期回调里）；凭据、应用密码与 WebDAV 响应都不会写入日志。邮箱与应用密码在界面中仍按明文显示（与旧版一致），请勿在直播或截图中展示。

## 使用

安卓同时按 ＋ 和 －，Windows/Linux 按 F1。在显示设置中打开 MHGU CLOUD → 连接设置。

1. 登录坚果云网页版，进入账户信息 → 安全选项 → 第三方应用管理。
2. 添加应用 MHGU CLOUD，生成应用密码。在连接设置填写登录邮箱和应用密码，选择“测试连接”或“保存并返回”。旧版安卓端保存的账号会在首次读取时自动迁移；之后每次游戏完成保存都会询问是否上传云存档。输入框显示明文，请勿在直播或截图时展示。
3. 请先在本机建立 MHGU 存档。Windows/Linux 首次使用前，请在坚果云根目录创建 MH存档 文件夹，并在里面创建 MHGU 和 MHXX 两个子目录。安卓首次上传会自动创建 MHGU 目录。从对应目录选择 ZIP，存档文件为 system，支持根目录或 0100770008DD8000 子目录。仅下载的存档会进入本地存档。
4. 安卓：从云端“下载并覆盖”或从本地存档“覆盖本地存档”时，存档只校验并暂存，不立即改动游戏存档；回到标题界面后选择“重启并应用”。重启时会先自动备份当前存档到 MHGUCloud/backups，再替换三个角色槽（system 与 system_backup）。若暂存之后游戏又保存过，恢复会被拒绝，原因显示在“云存档恢复”页面（记录留在 MHGUCloud/pending 的 failed-*.txt）。仅下载、备份到本地、备份并上传和上传仍建议在标题界面进行，期间不要进入游戏或保存进度。
5. 安卓自动云存档：配置好账号后，游戏每次完成保存会弹出“游戏保存完成，是否保存一份云存档？”；选“是”会等待本次保存落盘后上传一份快照到 /MH存档/MHGU，选“否”则不上传。未配置账号时不会提示；上传失败不影响本地存档，可到云存档页面重试。该提示由游戏保存完成事件触发，不轮询文件。
6. Windows/Linux：覆盖会一起替换三个角色槽，默认开启覆盖前备份。操作完成后重新读取存档，不会强制退出；自动云存档提示仅 Android/鸿蒙端有。
7. 安卓本地归档放在所选文件夹的 MHGUCloud/archives，Windows/Linux 放在 save_0 的上级目录下的 MHGUCloud/archives。旧版备份可手动复制到新归档目录。

## 构建与验证

保留上游的常规构建环境。**Windows 与 Linux** 额外需要 Rust stable 与 Cargo：正常构建 Windows 程序会把 `mhgu_cloud.dll` 放在可执行文件旁（发布时一并提供 DLL 及 licenses 目录），Linux 构建会把 `libmhgu_cloud.so` 放在 `build/`（`make dist` 自动带上 `.so` 和 licenses）。在工程根目录执行 `cargo test --locked --manifest-path cloud/pc/Cargo.toml` 运行离线单元测试；`make test-cloud-names` 检查统一命名与 XTH/无前缀兼容约定。安卓按上游 android/apk.mk 构建，依赖位于 android/libs；`android/apk.mk` 的 `APP_JAVA` 通配符会自动收集新增的 `CloudCore`、`CloudAccount`、`CloudSavePrompt`、`CloudLayout`、`CloudNames`，无需修改构建规则或新增 JAR。

安卓 Java 可用 JDK 21 对全部应用源码做离线语法检查（需要 `android-36/android.jar` 与 SDL 的 Java 源码）：

```sh
javac -nowarn -Xlint:-options -source 8 -target 8 -encoding UTF-8 \
  -classpath "<android-sdk>/platforms/android-36/android.jar:android/libs/*" -d <类目录> \
  <SDL3 源码>/android-project/app/src/main/java/org/libsdl/app/*.java \
  android/java/io/github/morerokk/mhguxxrelink/*.java android/java/io/github/mhsave/*.java
```

`CloudCore` 的暂存/恢复事务与 `CloudLayout` 的路径、语言解析不依赖 Android 运行时，可在宿主机用普通 Java `main` 直接覆盖：暂存不改动实时存档、下载后存档改变/目录移动/暂存损坏时拒绝、`.mhgu-commit` 未完成时暂缓恢复、无实时存档时安装新档、MHXX 转换后应用、MHXX 模板导入校验、路径优先级（`MHGU_SAVE_DIR` > `[Android] SaveFolder` > `<文件目录>/save`）等。

交叉验证可使用自行准备的临时目录，目录内放解压后的 xx、gu 文件以及对应的 xx.zip、gu.zip。不要使用真实游戏存档目录作为测试目录。先运行 `cargo run --locked --manifest-path cloud/pc/Cargo.toml --example check -- <临时目录>`。用 javac 以 UTF-8 编译 android/java/io/github/mhsave 下的 SaveConverter、SaveArchive、ZipExporter，以及宿主包的 CloudFiles 和 cloud/tests/Check.java。运行 `java -cp <类目录> io.github.morerokk.mhguxxrelink.Check <临时目录>`。测试会写入对照输出和临时存档副本，不需要连接坚果云。

云存档 ZIP 兼容性测试（不需要游戏文件、网络或临时目录）：

```sh
javac -encoding UTF-8 -d build/xth-check \
  android/java/io/github/mhsave/SaveArchive.java android/java/io/github/mhsave/SaveConverter.java \
  cloud/tests/XthZipCompatTest.java
java -cp build/xth-check io.github.morerokk.mhguxxrelink.XthZipCompatTest
```

云存档命名测试（统一 `Relink_` 上传前缀；XTH 的 `OHOS_`/`Android_`/`PC_` 与无前缀 `.zip` 均可列出）：

```sh
make test-cloud-names
javac -encoding UTF-8 -d build/cloud-name-check \
  android/java/io/github/morerokk/mhguxxrelink/CloudNames.java cloud/tests/CloudNamingTest.java
java -cp build/cloud-name-check io.github.morerokk.mhguxxrelink.CloudNamingTest
```

Linux 云库存根测试（先构建 `build/libmhgu_cloud.so`，再用 Python ctypes 验证快照 ZIP、带备份恢复与错误路径）：

```sh
make test-cloud-linux
```

请勿向仓库提交个人存档、登录凭据、游戏文件或签名密钥。

## 安卓列表兼容性测试

从仓库根目录运行以下命令。Windows 使用分号分隔运行时类路径，其他系统请换成冒号。测试使用模拟的 WebDAV 目录响应，不需要联网。

```sh
javac -encoding UTF-8 -cp "android/libs/*" -d build/dav-check android/java/io/github/mhsave/WebDavClient.java cloud/tests/DavListTest.java
java -cp "build/dav-check;android/libs/*" DavListTest
```

## MHXX Switch (`MHXXS`)

The Rust crate also validates MHXX Switch saves (`MHXXS`, 4,726,188 bytes: the 3DS save with the Switch's 36-byte
header) and the `/MH存档/MHXXS` folder. This is used by the vendored MHXX runtime's cloud panel (`mhxx/cloud`); the
MHGU panel's own buttons still list MHGU and 3DS MHXX.


## Google Drive / 谷歌网盘支持（PC / Android / OHOS）

除了坚果云 WebDAV，MHGU CLOUD 现已支持 **Google Drive REST API v3**（适用于海外用户及三端互通），复用相同的云端目录结构 `My Drive / MH存档 / {MHGU, MHXX, MHXXS}`、相同的 ZIP 打包格式与上传后回读字节校验，且不覆盖同名云端文件。

### 凭据格式（三端通用，不破坏既有 C ABI 与坚果云凭据）
- **OAuth 2.0 刷新令牌模式（推荐）**：
  - `user = gdrive:<client_id>` 或 `gdrive:<client_id>:<client_secret>`
  - `password = <refresh_token>`
  - 每次操作自动向 `https://oauth2.googleapis.com/token` 换取短期 `access_token`。
- **临时 Access Token 模式**：
  - `user = gdrive:token`
  - `password = <access_token>`
- 仅使用最小权限范围 `https://www.googleapis.com/auth/drive.file`（仅读写 MHGUXX-Relink 自己创建的存档目录与文件，不读取网盘其他文件）。

### 平台用法
- **PC（Windows / Linux）**：在 F1 → 云存档 → 连接设置切换至 **Google Drive**，填写桌面端 OAuth Client ID（可选 Secret，亦可通过环境变量 `MHGU_GDRIVE_CLIENT_ID` / `MHGU_GDRIVE_CLIENT_SECRET` 预设），点击 **「浏览器登录 Google Drive」** 完成 PKCE 本地回环授权并自动保存刷新令牌。
- **Android / OHOS**：在云存档连接设置切换「云盘服务」为 **Google Drive**，填入 `gdrive:<client_id>[:<secret>]` + `refresh_token`（或 `gdrive:token` + 临时 `access_token`）即可与 PC 端共用同一份 Google Drive 云存档。
