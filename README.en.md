<p align="center">
  <img src="docs/images/app-icon.svg" alt="MHGUXX-Relink app icon" width="128">
  &nbsp;
  <img src="docs/images/logo.webp" alt="MHGUXX-Relink" width="560">
</p>

<p align="center"><a href="README.md">简体中文</a> · <b>English</b> · <a href="README.ja.md">日本語</a> · <a href="README.ko.md">한국어</a> · <a href="README.es.md">Español</a> · <a href="README.fr.md">Français</a> · <a href="README.de.md">Deutsch</a> · <a href="README.ru.md">Русский</a></p>

<p align="center">
  <a href="#installation"><img src="https://img.shields.io/badge/builds-netdisk%20only-c58a2e?style=flat-square&labelColor=1d1e22" alt="Compiled builds are distributed via netdisk, not in this repository"></a>
  <a href="#requirements"><img src="https://img.shields.io/badge/platforms-Windows%20%C2%B7%20Linux%20%C2%B7%20Android%20%C2%B7%20HarmonyOS-c58a2e?style=flat-square&labelColor=1d1e22" alt="Platforms: Windows, Linux, Android and HarmonyOS"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/MHRelink/MHGUXX-Relink?style=flat-square&labelColor=1d1e22&color=c58a2e" alt="License: MulanPSL-2.0"></a>
  <a href="https://github.com/MHRelink/MHGUXX-Relink/stargazers"><img src="https://img.shields.io/github/stars/MHRelink/MHGUXX-Relink?style=flat-square&label=stars&labelColor=1d1e22&color=c58a2e" alt="GitHub stars"></a>
</p>

<p align="center">
  <a href="https://discord.gg/mdNPWfKBXf"><img src="https://img.shields.io/badge/Discord-MHGU%20Mod%20Community-5865f2?style=flat-square&logo=discord&logoColor=white&labelColor=1d1e22" alt="Join the MHGU Mod Community Discord"></a>
  <a href="https://github.com/Oddity-git/MHGURecomp-mods"><img src="https://img.shields.io/badge/mods-tested%20mod%20list-2ea44f?style=flat-square&logo=github&labelColor=1d1e22" alt="Mods tested with MHGUXX-Relink"></a>
</p>

<p align="center">
  <a href="#installation"><b>Download</b></a> ·
  <a href="#installation">Install</a> ·
  <a href="#android">Android</a> ·
  <a href="#harmonyos">HarmonyOS</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#settings">Settings</a> ·
  <a href="#mods">Mods</a> ·
  <a href="#building-from-source">Build from source</a> ·
  <a href="FAQ.en.md">FAQ</a>
</p>

# MHGUXX-Relink

A native recompilation runtime for **Monster Hunter** on Nintendo Switch. It currently runs **Monster Hunter
Generations Ultimate** (Switch, version 1.4.0); the **XX** in the name is because the runtime is being extended to
run **Monster Hunter XX** (Switch) as well. MHXX support is planned, not available yet.

The game's 32-bit ARM code is statically recompiled to C and run on a host runtime. Switch system services and the
NVN graphics API are reimplemented on Windows, Linux, Android and HarmonyOS phones, with Vulkan for rendering. **HarmonyOS PC (2in1 / x86_64) is supported** via `PLATFORM=ohos-x86_64` (`ohos/ohos-x86_64.mk`), with keyboard/mouse and windowed 2in1 mode; see [HarmonyOS](#harmonyos).

> **No game files are included.** You need your own copy of the game, dumped from your own Switch. This project does
> not explain how to dump it and does not provide game files, keys or links to them.

**Status: fully playable**, singleplayer and multiplayer. There will probably be some bugs here and there, please [open an issue](https://github.com/MHRelink/MHGUXX-Relink/issues/new/choose) with your `log.txt` if you run into one.

## What it adds over the Switch version

| Area | What you get |
| --- | --- |
| **Graphics** | Resolution, render resolution (supersampling), MSAA, FXAA, FSR 3.1 upscaling, HDR output, VSync, longer draw distance |
| **Screens** | Any widescreen aspect ratio (16:10, 16:9 or anything wider), with HUD adjustment options for ultrawide |
| **Frame rate** | Framerates anywhere between 30-240 fps, with fixes for bugs that GU normally has on emulators at high frame rates |
| **Controls** | Almost any controller is supported (SDL), as well as native keyboard+mouse support. |
| **Touch controls (Android / HarmonyOS phones)** | On-screen sticks (the right stick and D-pad start hidden behind toggle buttons), camera drag, face and shoulder buttons, six optional combined buttons and shortcuts, with 32 icon sets (112 icons each), icons that follow your weapon, complete drawn/sheathed state, style and Prowler, Hunter Art taps, item-bar swipe/tap, monster lock-on (target icon tap/hold, R3, padlock button) and a localized layout editor. Details: [docs/TOUCH-CONTROLS.md](docs/TOUCH-CONTROLS.md) |
| **Cloud saves (Windows / Linux / Android / HarmonyOS phones)** | **MHGU CLOUD**: back up, upload, download and restore your save with JianguoYun (Nutstore) WebDAV, keep local ZIP archives, and convert between MHGU and 3DS MHXX saves in either direction. Windows and Linux open the panel inside the settings menu; Android and HarmonyOS phones use the full-screen page. On Android and HarmonyOS phones, finishing a game save offers to upload a fresh cloud copy right away, and downloaded saves are staged and applied safely at the next start (cloud-save improvements and automatic cloud-save prompt adapted from XTH). Details: [cloud/README.md](cloud/README.md) |
| **Multiplayer** | Online play through the "Local Wireless" feature. Comes preloaded with an online server, but you can also host your own or directly connect to friends by forwarding port 39500. |
| **Federated hub servers** | The hub server comes as the original Go implementation and as Go, Python and Rust **MHGF v3** federated implementations for linking hubs across servers over TLS with signed advertisements and direct/relayed peers: [server/README.md](server/README.md), [docs/FEDERATION.md](docs/FEDERATION.md) |
| **Multiplayer options** | Small monsters are synced between players, monster HP optionally scaled by player count, Village quests playable in Multiplayer Hubs, Urgent and Deviant Quest credit for everyone. **Mid-join** (adapted from XTH): players already together in a room can join a quest that is already in progress from the Network settings page (see [docs/MIDJOIN.md](docs/MIDJOIN.md)) |
| **Quality of life** | Fast-forward unskippable cutscenes with A, an in-game PC settings menu (F1 or `Plus`+`Minus`), Discord Rich Presence |
| **Lag compensation** | Networking fixes and improved netcode, similar to newer-gen Monster Hunter games. |
| **Custom drivers (Android)** | The settings' Android tab runs the game on a Vulkan driver you supply (a Mesa Turnip build, say): `drivers/` folder, `.zip` import, system driver when none is chosen. Details: [docs/CUSTOM-DRIVERS.md](docs/CUSTOM-DRIVERS.md) |
| **Mods** | [Forge plugins](#mods) and [Runtime Mods](#runtime-mods-rm-api-lua--wasm--native) (Lua, Native and WASM) can coexist. Register weapons, styles, Hunter Arts, monsters, quests and maps with Relink’s built-in registry. |
| **Cheat codes** | Almost all emulator cheat codes work here, too. See ([Cheats](#cheats)). |

**For AMD FSR 4 support, use this module: https://github.com/Huss3A/mhguxx-relink-fsr4-module**

## Requirements

- OS: Windows 10/11 64-bit, or Linux 64-bit with glibc 2.39 or newer. The following Linux distros are known to work (Vulkan support required):
    - Ubuntu 24.04
    - Linux Mint 22
    - Debian 13
    - SteamOS 3.7
    - Arch
    - Fedora 40
- CPU: Any CPU from 2009 or newer (needs SSE4.2 support: Intel Core i3/i5/i7 1st generation or newer, AMD FX or Ryzen or newer)
- GPU: Any GPU from 2016 or newer (needs Vulkan 1.2 support), and at least 1GB of VRAM
- RAM: 4GB
- Android (experimental): a 64-bit ARM device with Android 10+ and Vulkan 1.1, with a controller or the on-screen touch controls. See [Android](#android).
- HarmonyOS phone: a 64-bit ARM HarmonyOS NEXT phone with Vulkan 1.1 support, with a controller or the on-screen touch controls. The OHOS port lives in `ohos/`; see [HarmonyOS](#harmonyos). **HarmonyOS PC (2in1 / x86_64) is supported** via `PLATFORM=ohos-x86_64` (`ohos/ohos-x86_64.mk`), with keyboard/mouse and windowed 2in1 mode; see [HarmonyOS](#harmonyos).
- The game files for Monster Hunter Generations Ultimate, version 1.4.0. You can extract these from your Switch or Ryujinx with patches pre-applied.
    - (Title ID `0100770008DD8000`, the `main` executable's build ID starts with `FB08F1D20FD1204F`)
 
**For Mac OSX support, please check out mhvuze's fork! https://github.com/mhvuze/MHGURecomp/releases**

## Installation

**This repository is source only.** Official releases (Windows, Linux, Android and HarmonyOS phones) are distributed through our **netdisk** — netdisk reshares support the project's development costs; see our community post or ask the maintainers for the download address. **Preview (pre-release) builds, such as `0.29.0-preview`, may be published directly on GitHub Releases** with source and buildable artifacts (e.g. Linux archive, Windows package, Android APK; see the release assets). The repository itself does not host game files or build products. You can also [build from source](#building-from-source).

You need the `exefs` and `romfs` folders from Monster Hunter Generations Ultimate 1.4.0. If you are coming from Ryujinx, you can right-click the game (make sure the 1.4.0 title update is applied), and Extract the game files with the patches pre-applied. Similar functionality also exists in Yuzu, or you can use other tools to extract the game files.

You may be able to extract the files with another tool, just make sure that you extract both the base game files and the 1.4.0 title update. The title update's `exefs` and `romfs` files should be copied on top of the base game's.

1. Extract the release zip anywhere, for example `C:\Games\MHGUXX-Relink\`.
2. Put the game's `exefs` and `romfs` folders in the `data` subfolder. It should look like this:

   ```
   MHGUXX-Relink\
     mhguxx-relink.exe
     mhgugame.dll
     (other .dll files)
     data\
       exefs\
         main
         main.npdm
         rtld
         sdk
         subsdk0
       romfs\
         nativeNX\
         (the rest of the game's romfs)
   ```

   `exefs` must come from the 1.4.0 update, and `romfs` must be the base game's romfs with the update's files
   merged over it. You should have about 35,500 files, 12.3 GB.
3. Start `mhguxx-relink.exe`.

### Staying up to date

New builds are posted on our netdisk; **preview (pre-release) builds may also be downloaded directly from GitHub Releases**. To update, download the new package from there and unpack it over the old files (Windows/Linux) or install the new APK over the old app (Android/HarmonyOS phone); saves, mods, game files and settings stay. The GitHub-release auto-updater (`mhguxx-relink-updater`) only follows official latest releases; pre-release/preview builds are not installed automatically—install them manually.

### Where things are

| What | Where |
| --- | --- |
| Settings | `mhguxx-relink.ini` (safe to delete if you need to reset your settings) |
| Save data | `%APPDATA%\MHGUXX-Relink\save\` (Linux: `~/.local/share/MHGUXX-Relink/save/`), or the folder set as Save folder in the settings menu (Menu Options tab, `SaveLocation` in `mhguxx-relink.ini`) |
| Log | `log.txt`, please attach this file when opening an issue |
| Screenshots | `shots\` (press F12) |
| Mods | `mods\` one folder per mod (see below) |
| Engine modules | `engine_modules\` (see below) |
| Cheats | `cheats\` `.txt` files with cheat codes (see below) |
| Shader cache | `cache\` |

To import your existing saves from the Switch, put the `system` and `system_backup` files in `%APPDATA%\MHGUXX-Relink\save\save_0\` (Linux: `~/.local/share/MHGUXX-Relink/save/save_0/`).

### Android

**The Android version is experimental!** You need:

- A phone, tablet or Android TV device with a 64-bit ARM processor, Android 10 or newer, and a GPU driver with Vulkan
  1.1 (FSR needs Vulkan 1.2). Expect a recent mid-range or high-end device (Snapdragon 865 or better) with 6 GB of RAM or
  more; an NVIDIA Shield TV Pro 2019 (3 GB) runs it too, at 41-45 fps in a hunt.
- A controller (Bluetooth or USB), or the on-screen touch controls (on by default on Android; the 32 icon sets, layout
  editor and touch-friendly settings menu are described in [docs/TOUCH-CONTROLS.md](docs/TOUCH-CONTROLS.md)).
- About 13 GB of free storage for the game files (26 GB while the app copies them in from another folder).

1. Download `Android-MHGUXX-Relink.<version>.apk` from our netdisk and open it on the device. Android asks you to
   allow installing apps from your browser or file manager the first time.
2. Put the game's `exefs` and `romfs` folders anywhere on the device (for example in `Download`, or on an SD card),
   both in one folder. Start **MHGUXX-Relink**: it says the game files were not found and offers **Import game files**.
   Pick the folder that holds `exefs` and `romfs`, and the app copies them into its own folder (a few minutes). You
   can delete your copy afterwards.

   Not enough room, or the files are on a USB drive or SD card? Choose **Use where they are** instead: nothing is
   copied, and the game reads them from that folder, so the drive has to stay connected while you play. Android asks you
   to allow "All files access" for the app. With a large USB drive, the first start can take a couple of minutes.
3. Or copy them from a PC instead: start the app once (it makes its folder), connect the device to your PC with USB
   and choose **File transfer** on the device. On the PC, open the device's storage, go to `Android\data\io.github.morerokk.mhguxxrelink\files\` and copy the game's `exefs` and `romfs` folders
   into the `data` folder there:

   ```
   Android/data/io.github.morerokk.mhguxxrelink/files/
     data/
       exefs/
         main
         (main.npdm, rtld, sdk, subsdk0)
       romfs/
         nativeNX/
         (the rest of the game's romfs)
   ```

   If the PC doesn't show the `files` or `data` folder, restart the device and connect it again (or create `data`
   yourself). The device's own file manager can't open `Android/data` on Android 11 and newer, so use a PC.
   With [adb](https://developer.android.com/tools/adb) you can push them from a terminal instead:
   `adb push exefs romfs /sdcard/Android/data/io.github.morerokk.mhguxxrelink/files/data/`
4. Connect your controller (if you use one) and start the game.

The first-start choices, folder prompts, permission notes, copy progress and errors use the app's own dark
bronze/gold dialogs (app icon, wordmark, and Chinese text on Chinese systems or when the menu language is 中文);
Android's own folder picker follows the system language. Other system languages show these dialogs in English for now.

### HarmonyOS

**HarmonyOS phones are supported** through the OHOS port in `ohos/`: the same runtime is built as `libmhgucore.so`
(`make PLATFORM=ohos`) and started by the native HAP launcher in `ohos/mhgu-hap` (bundle `com.mhgu.relink.ohos`). The
touch controls, settings menu, cloud saves, mods and the Android-side layout/UI work are shared or aligned with the
Android port; the build, signing and installation steps and the device validation notes are in
[docs/PORT-OHOS-MIGRATION.md](docs/PORT-OHOS-MIGRATION.md), [ohos/docs/PORT-VALIDATION.md](ohos/docs/PORT-VALIDATION.md)
and [docs/PARITY-ANDROID-OHOS.md](docs/PARITY-ANDROID-OHOS.md). Compiled builds are not published in this repository or GitHub Releases: Windows, Linux, Android and HarmonyOS phone
builds are distributed through our netdisk (HarmonyOS phone builds can also be built from source with the OHOS
toolchain). You still need your own `exefs` and `romfs` game files.

**HarmonyOS PC (2in1 / x86_64) is supported**: build the x86_64 `libmhgucore.so` with `make PLATFORM=ohos-x86_64` (`ohos/ohos-x86_64.mk`); the `ohos/mhgu-hap` NAPI module loads it, the HAP lists `2in1` in `deviceTypes`, and 2in1 devices/PC emulators run windowed with keyboard/mouse. Phones keep `PLATFORM=ohos` (arm64). Build/signing notes: [docs/PORT-OHOS-MIGRATION.md](docs/PORT-OHOS-MIGRATION.md) and `ohos/ohos-x86_64.mk`; as with phones, no PC artifacts are published in this repository or GitHub Releases—build from source.

## Controls

On Android and HarmonyOS phones the on-screen touch controls work beside a controller (and by themselves): see
[docs/TOUCH-CONTROLS.md](docs/TOUCH-CONTROLS.md).

Almost every controller under the sun should work, as long as it has SDL support. With more than one connected (a Steam Deck with a controller plugged in, say), press a button on the one you want to use. If you really want to swap the face buttons on non-Nintendo controllers, open the .ini file and set `FaceButtons = Label`, but I recommend installing a mod to match the button prompts instead.

Keyboard and mouse support is also implemented, and currently surprisingly viable. Default keybinds:

| Key | Switch button |
| --- | --- |
| W A S D | left stick (hold Left Shift to walk) |
| Mouse | camera |
| Left click / Right click | X / A |
| Space / R or middle click | B / Y |
| Mouse wheel | item bar: up = the item to the left, down = to the right (in a hunt, no need to hold L) |
| Q / E | L / R |
| Tab / T | ZL / ZR |
| Enter / Backspace | Plus / Minus |
| Arrow keys | d-pad |
| Ctrl / Alt | left / right stick click |

You can change them in the Settings menu (F1), Controls, Keybinds. You can bind up to 2 keys at a time for a single action.

Escape, Insert, F1 and F7 to F12 cannot be bound, as they are reserved by the recomp.

Sometimes the game might ask for keyboard input, such as naming your hunter or renaming item sets. Use the keyboard to enter text, `ENTER` to confirm, or `ESC` to cancel. You can use the `/` key to free-chat in multiplayer lobbies. In an online Hub or Hunters' Pub, the button prompts at the bottom right show that key as **Chat** (a keyboard key, also when playing on a controller), and the game's own ZR prompt for the shoutouts and the chat history is called **Chat Log**.

Other useful keybinds:

- F1: settings menu
- Alt+Enter or F11: switches between windowed and full screen
- F7: Cycle MSAA
- F12: screenshot
- Pause: pauses the game, with **PAUSED** over the dimmed picture; Pause, `ESC` or `ENTER` resumes it. Offline only:
  it does nothing in a Hub, with Hunter Search on, or while the game saves. Its key is **Pause/Suspend** in Controls,
  Keybinds (`[Controls] PauseKey`)

## Settings

You can open the settings menu with F1 on keyboard, or `Plus`+`Minus` (`Start`+`Select`) on controller.

Every setting is also in `mhguxx-relink.ini`, with a comment above each one that explains it. Details:
[docs/SETTINGS_UI.md](docs/SETTINGS_UI.md).

<details>
<summary><b>All settings, by section of <code>mhguxx-relink.ini</code></b></summary>


- `[Display]`: `Mode` (Borderless / Fullscreen / Windowed), `Resolution`, `RenderResolution` (the 3D resolution),
  `AspectRatio` (Auto follows the window: 16:10 and anything wider fill it, narrower gets 16:10 with bars), `FOV`
  (1.0 = the game's), `UIAnchor` (Center keeps the HUD in the middle 16:9 on an ultrawide screen, Edges spreads it
  to the sides). The window opens where it was when the game last closed, at that size (until `Resolution` changes) and on
  the same monitor (full screen too), windowed or full screen as it was left with F11 / Alt+Enter (until `Mode`
  changes),
  kept in `window.txt` beside `mhguxx-relink.ini` (not on Wayland, where programs can't place their windows)
- `[Anti-aliasing]`: `MSAA` (Off / 2x / 4x / 8x), `FXAA` (On / Off), `FXAAMode` (Original / 3_11: FXAA 3.11 in
  place of GU's FXAA, sharper textures; default Original)
- `[Upscaler]`: `FSR` (Off / On, default Off), `Method` (FSR3 / SGSR2, default FSR3), `FSRQuality` (NativeAA /
  Quality / Balanced / Performance / UltraPerformance), `Sharpness`. The upscaler replaces MSAA and FXAA while it
  is on. SGSR 2 is Qualcomm's mobile upscaler for Adreno GPUs. Details: `docs/FSR-PORT.md`, `docs/SGSR2-PORT.md`
- `[Graphics]`: `DrawDistance` (how far away people in the villages and the Hubs are still drawn: 1 = the game's,
  2 = twice as far, 0.5 = half, 0 = no limit; up to 10)
- `[HDR]`: `HDR` (Off / On, default Off: native HDR10 or scRGB output on an HDR display, a port of the RenoDX HDR mod
  for this game; turn HDR on in the system's display settings first), `PeakBrightness`, `GameBrightness`,
  `UIBrightness` (nits), `ToneMapper` (Vanilla / None / RenoDRT), `GammaCorrection` (Off / 2.2 / BT.1886),
  `Exposure`, `Highlights`, `Shadows`, `Contrast`, `Saturation`, `HighlightSaturation`, `Flare`, `Bloom`,
  `UnclampedScene`, `HDRFormat` (ini only). Use it with FSR off. Details: [docs/HDR.md](docs/HDR.md)
- `[Performance]`: `FPS` (30 to 240), `VSync` (Off / On / Smooth. On, "Low latency" in the settings menu: no tearing and little delay, but with FPS at your
  monitor's refresh rate it can stutter now and then. Smooth: every frame is shown in turn, the steadiest picture at
  that FPS, with a frame more delay. Above your monitor's refresh rate, turn VSync off), `ShaderPrewarm`
  (On / Off: translate all of the game's shaders in the background at startup, so fewer things are drawn black the
  first time they appear; the first start takes about 20 s for it, during the logos, and the cache folder needs about
  340 MB). `pipelines.list` next to the exe lists the shader combinations the common areas use; with the prewarm on,
  they are prepared in the background as well, so entering those areas for the first time no longer shows surfaces
  briefly black. Only made with MSAA Off; the rest is still prepared the first time it is needed. Recording more of
  it: [docs/PIPELINE_LIST.md](docs/PIPELINE_LIST.md). `LoadingIndicator` (On / Off: the "Loading" box in the bottom
  right corner while the game starts up and prepares its shaders; only in the ini, not in the settings menu)
- `[Controls]`: `FaceButtons` (Position / Label), `MenuConfirm` (the settings menu's confirm button),
  `BackgroundInput` (On / Off: the controller keeps working while the game's window is in the background, such as
  with a wiki in front of it; default On), `ComboInputWindow` (Lenient / Strict: how long the game waits for a
  second button for inputs like the Hunting Horn's X+A; Lenient, the default, as long as at 30 fps at any frame
  rate, Strict a fixed number of frames, shorter the higher the frame rate)
- `[Mouse]`: `MouseSensitivity` (1 = default, 0.1 to 10)
- `[Multiplayer]`: `Port`, `Join` (addresses of hosts outside your LAN), `Server` (hub server for internet hubs:
  empty = the default `hub.mekcck.online`, `Off` = none, or `host[:port]`), `Key` (matchmaking key: only players with the same key see
  each other's hubs; empty = public), `SyncSmallMonsters`,
  `ShareUrgentCredit` (default On: an Urgent quest someone else posted counts for you too when you clear it, if you
  have unlocked it yourself), `ShareDeviantCredit` (default On: the same for Deviant / Special Permit quests, so the
  next level unlocks for you too), `AcceptModdedDamage` (default Off: use the hit reports of hunters whose weapon,
  style, moves or damage your game doesn't have, for rooms where players use different mods; this trusts their damage
  numbers, so use it only with people you trust, and turn `AutokickCheaters` off too)
- `[Monster HP]`: factors on monster HP and part HP (flinches, breaks, severs) for 1 to 4 hunters in Hub quests, and per-quest exceptions (default: all 1, the
  original game). The F1 menu's Rebalanced button sets 0.74, 1, 1.26, 1.48: Monster Hunter Rise's 1, 1.35, 1.7, 2 with
  2 hunters as the game's own HP. In a hub, the values of the player who created it are used
- `[Village Quests]`: `VillageQuestsInHub` (default On), `HubHP` (default 1.5: Village quests posted in the Hub
  multiply their monsters' HP and part HP by this first, then by the `[Monster HP]` factor)
- `[Quest Rewards]`: `HoldASend` (default On: at the end of a quest, hold A on the Reward Box's Send to the Item Box
  screen to send the items to the box one after another; the same on the Palico Trader's and the Meownster Hunters'
  boxes)
- `[Discord]`: `RichPresence` (default On: your Discord profile shows where you are, the monsters you're hunting
  and the map, how many are in your hub or quest; Discord must be running on the same computer), `ShowHunter`
  (default On: your hunter's name, HR and weapon type too)
- `[Bonus Content]`: `BonusContent` (default On), see below
- `[Audio]`: `Volume` (0 to 100: the whole game), `MuteInBackground` (On / Off, default Off: no sound while the
  game's window is in the background), `Output` (Stereo, the default / 5.1: the game mixes its sound in 5.1 as on the
  Switch's surround output; 5.1 plays it on a surround system, Stereo folds it down to two channels; applies on Save),
  `Device` (Default, the default: the system's default device, followed when it changes while the game runs / a
  device's name as the settings menu lists it: always that device, silent while it's unplugged; applies on Save)
- `[Application]`: `ConfirmExit` (ask before the window closes), and the settings menu's `Language` (English /
  Spanish / 中文, Simplified Chinese / 한국어, Korean / 日本語, Japanese / Français, French / Deutsch, German /
  Русский, Russian; a new player gets the system's language when it is one of these,
  else English, and a saved Language always stays. The UI fonts are bundled beside the program: `JetBrainsMapleMono-Regular.ttf`
  is the primary font (Latin, Chinese/Japanese, Cyrillic, Nerd Font icons and symbols), `mhguxx-relink-cjk.otf` adds Korean and
  missing glyphs, and `NotoEmoji-Regular.ttf` provides monochrome emoji (colour emoji are not supported); the system fonts
  (Android: Noto Sans CJK) are only fallbacks if a bundled file is missing. A Forge mod can bring its own as romfs
  `nativeNX/forge/fonts/MHGU-CJK.ttf`; Runtime Mods can load their own or the bundled fonts for custom UI with `rm.ui_font*`),
  `ButtonIcons` (Xbox / Switch /
  PlayStation), `Theme` (Hunter, the default / Gold / Blue: the settings menu's colours) and
  `MenuScale` (50 to 200 percent), and `Updates` (Ask / Auto / Off: what `mhguxx-relink-updater` does, see "Staying up
  to date"). With the mouse, drag the top of the settings menu (its tabs) to move it, and the grip at its bottom right
  corner to size it; Menu Options > Attach menu puts it back in place.

</details>

## Multiplayer

Over LAN or a VLAN, this should work out of the box. You can automatically see other hubs that are on the same network as you.

The game also comes with my own LDN server preloaded (server software for hosting your own is included in this repo). By default, this lets you see other online players and hubs by using the ingame "Local Wireless" option.

If you only want to play with friends or premade groups, set a matchmaking key in the F1 menu. Everyone who has a matchmaking key set, can only see each other.

See [server/original/README.md](server/original/README.md) if you want to host your own LDN server. If the hub server can't be reached, a notice at the top of the screen will tell you. I try to keep the LDN server up 24/7.

### Federated hub servers

Next to the original Go server in [server/original/](server/original/) ([build and run](server/original/README.md)), the repository carries federated hub servers in Go, Python/asyncio and Rust/tokio under [server/federated/](server/federated/). They keep the game-facing protocol of the original server and add **MHGF v3**: a TLS control plane, signed server advertisements, peer discovery (`PEERS3`) and direct or hole-punched connections with the relay as fallback, so players on different hub servers can find and join each other's hubs (and the five supported games share the game port). See [server/README.md](server/README.md), [docs/FEDERATION.md](docs/FEDERATION.md), [docs/FEDERATION-V3.md](docs/FEDERATION-V3.md) and the release notes in [docs/RELEASE-V3.md](docs/RELEASE-V3.md). The federation implementations were written by MEKCCK / MHRelink and are under the repository's MulanPSL-2.0 license; the original hub server's MIT notice is retained in `THIRD_PARTY_NOTICES`.

You can also play multiplayer without an LDN server if you want to play with your friends. The host needs to forward the right port (39500 TCP/UDP by default), and all clients need to configure the host's IP address in their .ini file. (`Join = xxx.xxx.xxx.xxx`)

Choose the "Local Wireless" multiplayer options, as this port pretends to be a local nearby Switch with a wireless connection. The online options are unavailable and are unnecessary.

### Session codes and friends

These need a hub server that knows them (the default one does). In the F1 menu, Friends page:

- **Session code**: every hub you host gets a code like `ABCD-EFGH`. Share it, and others enter it in **Join by code**: the game joins the hub right away, with or without your matchmaking key (from a quest, once they're back in a town). If that fails, the hub comes first in Join Hub for 10 minutes. Confirm on the row copies the code.
- **Friends**: in a hub, the other hunters are listed there: Confirm on one sends them a **friend request**, which they accept or reject on the same page (a notice tells them). You can also give your **friend code** (`ABCD-EFGH-JKMN-PQRS`) to anyone and add theirs with **Add a friend**. Once you've both added each other, you see whether they're online or in a hub, Confirm on a friend in a hub joins it the way a code does, and the game itself counts them as friends: a hub's passcode for "everyone but friends" lets them in. Notices can tell you when a friend opens a hub (**Friend hub notices**) or comes online (**Friend online notices**); both are off by default.
- **Friend requests** (On by default): a request you reject stays rejected until you restart the game, unless you add that player yourself. Turn it off to get no requests at all; your friend code is then not shared in hubs either, and you can still add others by code.
- **Remove friends**: a friend you remove is kept in a removed list (in `friends.txt`), so their requests don't come back until you add them again yourself, and their game drops you from its list too (with an up-to-date hub server).
- **Discord**: with Rich Presence on, friends on Discord can use "Join" on your profile while you're in a hub with room left.
- Your friend code and friends list are kept in the save folder (`friends-id.bin`, `friends.txt`), not in `mhguxx-relink.ini`, so sharing your settings never shares them. Keep `friends-id.bin` when you move your saves to keep your friend code.

### Crossplay with emulators (experimental)

You can also play with people on Ryujinx / Ryubing, and on suyu, yuzu, Eden, Citron and the other forks that kept their multiplayer rooms. This is still experimental: it has been tested against the emulators' server software, but not yet in real hunts with real emulator players. Please [open an issue](https://github.com/MHRelink/MHGUXX-Relink/issues/new/choose) with your `log.txt` if something goes wrong.

Some things to know first:
- Crossplay is set up in the F1 menu, on the Network page under Emulator Crossplay, or in `mhguxx-relink.ini` under `[Multiplayer]` (the settings below). Changes take effect after a restart.
- Everyone needs game version 1.4.0, the emulator players too.
- This port's extras (small monster sync, HP scaling) are off in a hub with emulator players: only players on this port understand them.

**The easy way: one player on this port hosts everything.** The host turns on the servers that are built into the game:

```ini
RyuServe = On        ; for Ryujinx / Ryubing players (TCP port 30456)
RoomServe = On       ; for suyu, yuzu, Eden, Citron... players (UDP port 24872)
RoomPassword =       ; optional: a password for the room
```

These only run while Local Wireless play is open, so the host creates a hub as usual. To play over the internet, the host forwards those ports, or everyone uses a VPN such as Radmin. Then:
- **Ryujinx players** set their LDN server to the host's address (port 30456) and search for hubs in Local Play.
- **suyu / Eden / Citron players** connect to a multiplayer room at the host's IP, port 24872 (with the room password, if there is one).
- **Other players on this port** set `RyuServers = <the host's address>`, so the hub shows up in their Search Hubs.

With both servers on, Ryujinx players and room players all play in the same hub.

**Using a server that already exists:**
- `RyuServers = host[:port], ...`: Ryujinx LDN servers whose lobbies show up in Search Hubs (default port 30456).
- `RyuHost = host`: hubs you create are made on that server, so Ryujinx players on it can join them.
- `RoomServer = host[:port]` and `RoomHost = On`: the same for a suyu-style multiplayer room (default port 24872). `RoomName` is your name in the room, `RoomPassword` its password.
- `RyuHost` and `RoomHost` together make one hub that both Ryujinx and room players can join.
- Please don't use Ryujinx's own public LDN server for this, it's meant for Ryujinx users. Run your own Ryujinx LdnServer, or just use `RyuServe`.

**Good to know:**
- For a private group with Ryujinx players, set `RyuPassphrase` to `Ryujinx-` followed by exactly 8 hex digits (for example `Ryujinx-1a2b3c4d`), and have the Ryujinx players enter the same one. Anything else (a typo too) counts as no passphrase, which means your lobby is **public**. Ryujinx does the same.
- Hubs with both Ryujinx and room players are the least tested. If something odd happens there (players not seeing each other in a quest, for example), try a hub with only Ryujinx players or only room players.
- If things get strange after someone left and rejoined a crossplay hub, make a new hub.

## Cloud saves (MHGU CLOUD)

The build also includes **MHGU CLOUD**, a cloud save panel for Windows and Linux (inside this settings menu) and a full-screen cloud save page on Android and HarmonyOS phones. It backs up your save to a local ZIP, uploads it to JianguoYun (Nutstore) WebDAV, lists, downloads and restores saves, and converts between MHGU and 3DS MHXX saves in either direction. Local archives are kept in `MHGUCloud/archives` (beside `save_0` on Windows/Linux; in the chosen files folder on Android and HarmonyOS phones). Restoring replaces all three character slots and makes a backup of the current save first unless you turn that off.

- Open it from the settings menu: **F1** (or `Plus`+`Minus`) → **MHGU CLOUD** at the top of the Display page. On Windows and Linux it draws the MHGU CLOUD panel over the menu; on Android and HarmonyOS phones it opens the MHGU CLOUD screen.
- In **Connection settings**, enter your JianguoYun login email and an application password made for "MHGU CLOUD" (Nutstore website → Account information → Security → Third-party apps), then save and test the connection. Credentials are kept in the Windows Credential Manager / a Linux local file (`$XDG_CONFIG_HOME/mhguxx-relink/cloud.conf`, default `~/.config/mhguxx-relink/cloud.conf`, mode `0600`, plain text) / Android Keystore / HarmonyOS secure storage (HUKS), not in `mhguxx-relink.ini`.
- **Create an MHGU save first**, and return to the game's title screen before restoring or overwriting a save; don't enter the game or save while an upload, download or restore runs. On Windows/Linux, before the first use create the `MH存档` folder in the root of your Nutstore drive with the `MHGU` and `MHXX` folders inside; Android and HarmonyOS create `MHGU` on the first upload.
- **Windows** needs `mhgu_cloud.dll` beside `mhguxx-relink.exe`, and Cargo (Rust stable) to build it; the normal build and release archive put it there. **Linux** uses the same panel and Rust library: the build produces `libmhgu_cloud.so` beside `mhguxx-relink` (`make dist` includes it) and also needs Rust stable + Cargo. **Android** has the screen and its network libraries built in (`android/libs/`); **HarmonyOS phones** have the cloud save page and WebDAV client built into the HAP launcher (`ohos/mhgu-hap`, `Cloud.ets` / `WebDav.ets`), with the same post-save upload prompt.
- All platforms upload cloud files as `Relink_<folder>_<timestamp>.zip`; readers do not filter by prefix, so XTH's `OHOS_*`, `Android_*` and `PC_*` archives and older unprefixed `.zip` files are still listed, downloadable and restorable.
- The full guide — directory conventions, how each action works and where archives go, build and offline check commands, and the mobile WebDAV list compatibility tests — is in [cloud/README.md](cloud/README.md). The feature is under the repository's MulanPSL-2.0 license; its authors' attribution (MEKCCK and NovemLaurant, CLOUD integration) is retained in `THIRD_PARTY_NOTICES`, and its third-party dependency notices are in [cloud/licenses/](cloud/licenses/) (shipped in `licenses/` as `MHGUCloud-ThirdParty.txt`). Never commit personal saves or account credentials.

## Bonus content

By default, the `bonus` subfolder in releases contains a savegame with all the free online content (event quests, item packs, palicoes), which will be copied into your savegame when the game starts the 2nd time.

If you don't want this, set `BonusContent = Off` or don't provide a savegame in the `bonus` subfolder. You can also provide your own savegame instead if you want. Note that this port will not attempt to copy bonus content if such bonus content already exists.

## Mods

**Runtime Mods (all platforms):** With the game closed, put a trusted folder in `runtime_mods/` (`runtime_mods/<id>/mod.ini`; in the app's files folder on Android, beside the program on desktop/OHOS). **Every platform auto-loads drop-in mods on the next start; no `enabled.txt` is needed.** Delete the folder to uninstall; stale `enabled.txt` lines are ignored without errors. Mods → Runtime Mods can disable a mod (`# off: <id>`, kept across restarts). Mods can run code with the game's privileges.

To install a mod, put the mod folder in `mods\`. Remove the folder to uninstall said mod. Mods are layered over the game at startup.
- romfs mods (files that replace or add game data) are found inside the mod's folder, including the
  `atmosphere\contents\0100770008DD8000\romfs` layout.
- When several mods ship the same game archive (such as `resident_eng.arc`), only the entries each mod changed from the
  game's are applied, so mods that change different files in it work together. If two mods change the same entry,
  the one later in load order wins, and the log says so ("changes ..., which an earlier mod changed too"). Mods load in
  alphabetical order. To choose the order, make `mods\load_order.txt` with one mod folder name per line: then only
  the mods listed load, in that order. The merged archives are kept in `cache\arcmerge\`.
- Partial `.arc` files supported (so `.arc` files that only contain a single entry to replace also work). Entries match the game's by their internal name and type, and
  the archive's version must be the game's (17). An archive that holds none of the game's entries still replaces it
  entirely.
- The **Mods** tab of the settings menu does this without editing files: it lists the mod folders, turns each on or
  off, and lets you drag a row or choose **Move up** or **Move down**. On a touch screen, drag the dots at the left
  of a row to move it, or swipe elsewhere to scroll. The menu writes `mods\load_order.txt` when Save is pressed (restart to apply; mods you add
  later load too, after the listed ones, until you turn them off; a mod turned off keeps its place in the order). It also compares the mods and lists the ones that change the same game files (and which of
  the two is used), and can apply a suggested order, with the mods that change the most files first.
- exefs patches (`.pchtxt`, `.ips` / IPS32) are applied, to data and to code. The game's code is precompiled, so a
  function a patch changes runs in an interpreter instead (a little slower, only that function). A mod's own code
  modules (`exefs\subsdk1` and so on, as in the
  [MH4U Port](https://github.com/Scrimas/MH4U-port-to-MHGU)) are loaded and run in the interpreter too. The log says
  what was patched and loaded (`[mods]` lines).
- Forge plugins (`.nro` in `romfs\nativeNX\plugins\`) are loaded. Forge's own loader (the `exefs\subsdk9` that

- Forge coexistence is a **narrow bridge**, not a full Forge compatibility layer: old `.nro` plugins keep running under the built-in Forge loader; native Runtime Mods can stage scoped, trusted Forge companions (`rm_native_forge_v1`); legacy `mhgu-sdk.nro` content plugins share GU tables with Relink’s built-in registry. For troubleshooting, start with `MHGU_DISABLE_FORGE=1` for a **safe start** (no Forge `.nro` plugins or companions; the Forge menu, RM and built-in registry still work). Rules, limits and the migration table: [docs/FORGE-COEXISTENCE.md](docs/FORGE-COEXISTENCE.md).
  Forge and mods with Forge plugins include) is not needed and is passed over: the port runs the plugins itself. Forge's menu with the plugins' settings opens with
  Insert, or the key set as **Forge menu** in Controls, Keybinds (`[Controls] ForgeMenuKey`; Numpad 0 with Num Lock
  off counts as Insert; Forge's own `config.ini`, if a mod includes Forge's files, can still set `[log] level`),
  or, with a controller alone, with **Open the Forge menu** at the bottom of the settings' Mods tab;
  use the mouse, keyboard or controller in it. On a controller, the button that cancels in the game's menus (when
  nothing in the Forge window is left to cancel) or Start + Back closes it. While it is open the game gets no controller input. Window positions
  are kept in `forge_imgui.ini`.
- For mod makers: besides Forge's API, the port gives mods the mouse: `forge_input_getMouse` (the pointer on the
  1280x720 screen and the buttons), `forge_input_getMouseMove` (the movement, also while the hunt camera has it) and
  `forge_input_setMouseFree` (no capture while a mod's own menu is open), and keybinds: `forge_input_setKeybind` (other
  keys for a `[Keybinds]` row for a while, without changing the player's settings), `forge_input_getKeybind`,
  `forge_input_getModKeybind` (what a mod has set for a row, if any) and `forge_input_getKeyPressed` (the key just
  pressed, by name, for a mod's own keybind menu). The settings menu shows which rows a mod has. See `runtime/forge.c`.
- You do not need any resolution, FPS cap or connection fix mods. These features are included with this port.

**Places to get mods:**

- [The MHGURecomp-Mods Repo](https://github.com/Oddity-git/MHGURecomp-mods)
- [MHGU GameBanana](https://gamebanana.com/mods/games/17088)

**Modding resources:**
- [MHGU-Modding Wiki](https://github.com/RTHKKona/MHGU-Modding/wiki)
- [Fexty's Forge](https://github.com/Fexty12573/forge)

### Runtime Mods (RM API: Lua / WASM / native)

This port ships **Runtime Mods** alongside romfs/Forge mods: scripts and native modules that hook the game at runtime,
register weapons/styles/icons/content, add HUD panels/F1 settings/full pages, read/write saves and mod data, use TCP/UDP,
call guest functions and more. A mod lives in `runtime_mods\<id>\` with `mod.ini` plus an entry file. Backends:

- `kind = lua`: LuaJIT (Linux default) or Lua 5.4 (Windows/Android default) with the full stdlib;
- `kind = wasm`: WAMR (`wasm = mod.wasm`), with Fast-JIT by default on Linux and the interpreter or AOT on Windows and Android;
- `kind = native`: ABI **v17** (`.so`/`.dll`; Linux/Windows; Android loads from app-private storage since PR #16; OHOS disabled for now) with optional exports that preserve the v17 and v13 tables.

**Lua, Native and WASM share Relink’s built-in registry.** New mods do not require Forge or `mhgu-sdk.nro`. Leave existing SDK plugins in place, put new mods in `runtime_mods/<id>/` and restart. Both APIs write to the same game tables. If two entries claim the same ID in a table, the later registration fails. **Back up the entire save directory before switching setups.**

| Feature | GU 1.4.0 support |
| --- | --- |
| Weapons, styles and Hunter Arts | Register weapons, independent weapon classes, styles, items, armor and Hunter Arts. Each equipped custom art has its own gauge and cost. |
| Monsters and rewards | Register variants or independent species, tune status buildup and set capture and part-break rewards. Independent species can use a behavior file or a [motion graph with per-frame decisions](docs/RUNTIME-MODS-MONSTERS.md). |
| Trades, quests and maps | Buy, forge, upgrade and branch equipment. Register quests, localized maps and private icons. |
| Equipment customization | Configure talisman tiers, skill pools, socket probabilities and effect/trait presets. Presets require matching templates. Eligible high-ID melee weapons support 14 infusions and ZR ashes. |
| Saves, resources and interactions | Store extra data per character, preload ARC, MOD, TEX and LMT resources at quest start and select battle BGM per species. Monster callbacks can toggle gather nodes and walkable surfaces attached to the body or a watched joint. |
| Custom moves and SP arts | Use `moves` for inputs, hits, ground and air combos, landing follow-ups and projectiles. Moves support stamina costs, steering and optional blade sweeps. `hunter_arts` can use stock SP effects. |
| Multiplayer playback | Custom moves default to offline play. Players in the same area with matching style packs and `sync` revisions can replay animations. Peers do not deal damage, spend resources or fire projectiles a second time. **This is not full combat state synchronization.** |

All three backends accept the same JSON and can use callbacks to select moves per instance, play independent PCM sounds and submit scene effects with private atlases. In offline solo play, `carry` lets hunters press A to pick up or put down a mod-drawn object without adding it to their pouch. In mixed sessions, Relink reads a legacy sidecar only if the character has no Relink sidecar. It writes only the new file and never merges the two. Mod authors supply the assets.

For declarative Lua mods, the [SDK](sdk/runtime-mod/README.md) provides `mhgu.*` helpers. F1 → Mods → Runtime Mods shows dependencies, load order, settings and conflicts.
Under **Load order on restart**, drag a row or use **Move up** or **Move down**. Save writes the order to `runtime_mods/enabled.txt`. **Current load order** shows what actually loaded this session. Dependencies and manifest ordering rules still apply on restart. Use `rmod_list.py` for an offline check. External mods such as Eden Browser and Anime Toon are not bundled.

**External weapon styles:** Lua, Native and WASM mods can register a bundled [RMS1 controller](sdk/runtime-mod/README.md#外部武器风格模块-rms1). Once the client supports this API, adding or updating a style takes a mod folder and a restart, not a client rebuild. Controllers execute guest code. Only install trusted packs.

**Try it:** The [three examples](sdk/runtime-mod/examples/README.md#原生内容示例三选一) demonstrate Cross Grip, Twin Arc and Anchor Cut. They use the same IDs, so **enable only one**. Look for `[rm] register_content <id>: registered (rc=0)` at startup. See [API §5.3.8](docs/RUNTIME-MODS-API.md#538-relink-内置原生内容注册lua--native--wasm) for fields and compatibility rules.

**Minimal Lua example:** Create these two files in `runtime_mods/hello/`. This registers an item without adding it to the item box. Check that no other mod uses item ID `5350`.

`mod.ini`:

```ini
[mod]
id = hello
version = 1.0.0
kind = lua
api = 1
game = 1.4.0
lua = main.lua
```

`main.lua`:

```lua
assert(rm.register_content([[
  {"items":[{"id":5350,"name":"Workshop Token","description":"A crafting sample."}]}
]]))
```

**Verification:** GU 1.4.0 offline replay covers all three backends, coexistence with a legacy plugin, trades, icon slots, save round trips, moves, projectiles and SP arts. Multiplayer has only been tested through local packet replay. The full client still needs menu, combat, save and multiplayer checks. Runs 171/172 verified BGM replacement, not custom voice playback. The old `tests/gu_content_replay.py` replay fixture was removed with the built-in ports (run205).

Docs: [RM API reference](docs/RUNTIME-MODS-API.md) · [Guide](docs/RUNTIME-MODS-GUIDE.md) · [Roadmap](docs/RUNTIME-MODS-ROADMAP.md) ·
[Status & evidence](docs/RUNTIME-MODS-STATUS.md) · [Native ABI policy](docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md) · [Preview release notes](docs/RELEASE-P2-PREVIEW.md) · [Help wanted / unfinished work (PRs welcome)](docs/P2-HELP-WANTED.md) · [Architecture layers](docs/RUNTIME-MODS-ARCHITECTURE.md) · examples under
[`sdk/runtime-mod/examples/`](sdk/runtime-mod/examples/)

### For mod authors

Please refer to the [mod guidance document](modmaker-guidance.md) for guidelines on how to develop your mod.

## Engine modules

Engine modules are native programs that extend the port itself, not the game (for example a different upscaler). They aren't
mods or Forge plugins, and **they run with the same rights as the game, so only install ones you trust**. Nothing loads unless
you ask for it: put the module's folder in `engine_modules\` and add its folder name on a line of its own in
`engine_modules\enabled.txt`. `log.txt` lists what was loaded. Details for module authors: [docs/ENGINE-MODULES.md](docs/ENGINE-MODULES.md).

For mod makers: mods of the game should always be Forge plugins (or data mods), not engine modules. Forge can already do just
about anything with the game, and its plugins also run on a Switch and on emulators. Engine modules are for what only makes
sense in the port, such as another upscaler or Steam Friends integration ([more](docs/ENGINE-MODULES.md#use-forge-for-game-mods)).

Launchers and mod managers can tell from the game's exit code whether it closed normally or crashed, and whether the crash
was in the game, the port, a Forge plugin, a subsdk mod or an engine module: [docs/EXIT-CODES.md](docs/EXIT-CODES.md).

## Cheats

You can configure cheats in the F1 menu. You can also manually configure them by putting .txt files in the `cheats/` subfolder.

Every cheat starts enabled by default, but can be disabled in the F1 menu. Any cheat code for GU should work, the same way as on an emulator. A file can hold any number of cheats, each
starting with its name in square brackets:

```
[Skill points x2]
04000000 000DFAB4 E1A00080
```

- Turn single cheats on and off in the settings menu (F1), on the Cheats tab. It takes effect immediately when you press Save. Cheat files added, edited or removed count the next time the settings menu opens.
- To turn off a file without deleting it, start its name with `_`.
- Cheats that change the game's code also work, but for each one used, you may experience *very* slight performance loss. For the vast majority of cheat codes, this won't matter.
- `log.txt` lists the cheats it loaded, and any it couldn't read.
- There are some example cheats listed in `extras\cheats\`. [For more, check out the Cheat Codes page on the MHGU Modding Wiki.](https://github.com/RTHKKona/MHGU-Modding/wiki/Cheat-Codes)
    - The Valor Sheathe cheat in this repo does nothing unless you have MHGU Rebalanced installed.
- **Please** notify other players in multiplayer if you're using cheat codes, and what codes you're using. Be nice.

## Building from source

The build recompiles the game code from your own copy of the game. Nothing in this repository contains game code or data, so you will need the extracted game files first (see above).

### 1. Tools (Windows)

1. Install [MSYS2](https://www.msys2.org/) to `C:\msys64`.
2. In the **MSYS2 UCRT64** shell, install the compiler and libraries:

   ```bash
   pacman -S --needed make git diffutils \
     mingw-w64-ucrt-x86_64-clang mingw-w64-ucrt-x86_64-lld mingw-w64-ucrt-x86_64-pkgconf \
     mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-libusb mingw-w64-ucrt-x86_64-shaderc \
     mingw-w64-ucrt-x86_64-nasm mingw-w64-ucrt-x86_64-vulkan-headers mingw-w64-ucrt-x86_64-vulkan-loader \
     mingw-w64-ucrt-x86_64-vulkan-memory-allocator
   ```

   FFmpeg (for the game's movies) isn't installed: the first build downloads its source and builds the small part the
   movies need into the executable (see "FFmpeg" below). SDL3 isn't either: the first build downloads SDL's release
   and builds `SDL3.dll` with libusb, which MSYS2's SDL3 package lacks and the Switch 2 controllers need (`SDL3=system`
   uses MSYS2's package instead).

3. Install [Python](https://www.python.org/) 3.10 or newer for Windows. Then, in a Command Prompt in the repository
   folder, make the tools' virtual environment (the Makefile uses `tools\venv` when it exists):

   ```bat
   py -3 -m venv tools\venv
   tools\venv\Scripts\pip install -r tools\requirements.txt
   ```

4. All client builds need [Rust](https://rustup.rs/) stable with Cargo and `rustup target add armv7a-none-eabi`
   for the [built-in GU adapter](runtime/gu/README.md). To build the Windows or Linux MHGU CLOUD save panel, `cargo`
   must run in the UCRT64 shell on Windows and in the Linux build environment. The Windows build compiles `cloud/pc`
   into `mhgu_cloud.dll` beside `mhguxx-relink.exe`; the Linux build compiles it into `libmhgu_cloud.so` beside
   `mhguxx-relink` (see [cloud/README.md](cloud/README.md)).

### 2. Recompile and build

From the UCRT64 shell, in the repository folder, with your game files in a folder holding `exefs\` and `romfs\` (as
under [Installation](#installation)):

```bash
make gen GAME=/c/path/to/game      # translate the game code to C in generated/ (~300 MB)
make -j4 GAME=/c/path/to/game      # compile everything into build/
```

The first full build takes a while (about 8 minutes on a 4-core Haswell with `-j4`; more cores: higher `-j`). Later
builds only recompile what changed.

`make` turns `build\` into a ready-to-run game folder, and puts nothing else there (the compiler's own files go
to `obj\`):
- `mhguxx-relink.exe`, the runtime;
- `mhgugame.dll`, the recompiled game code;
- the MSYS2 DLLs they need;
- `mhgu_cloud.dll`, the MHGU CLOUD save panel's Rust library (loaded from beside the exe; see [Cloud saves](#cloud-saves-mhgu-cloud)); the Linux build produces `build/libmhgu_cloud.so` instead;
- `data\exefs` and `data\romfs`, hard links to your game files, so they take no extra disk space.

To play from another folder, copy the contents of `build\` there; to update that folder, copy them over it (`data\`
can be skipped when it is already there). The build never contains settings, caches, mods or logs, so your
`mhguxx-relink.ini` and the rest stay as they are. Or start `run-game.bat`: it runs `build\mhguxx-relink.exe` with the
settings, caches, `mods\` and `log.txt` in `run\` (`MHGU_HOME`), keeping `build\` clean. Starting
`build\mhguxx-relink.exe` directly also works, but then it writes those into `build\`.

Useful targets and options:

- `make test-lift`: checks the recompiler against the Unicorn CPU emulator on thousands of the game's instructions.
- `make clean`: removes the compiled files (`obj\` and the program files in `build\`). It keeps `build\data`.
- `GENARCH=-march=x86-64-v3`: compiles the game code with AVX2 + FMA (Haswell or newer) instead of the default
  SSE4.2 (`-march=x86-64-v2`). Not measurably faster in tests so far.
- `FFMPEG=system`: links the system's FFmpeg libraries instead of building them (see below).
- `SDL3=system`: links the system's SDL3 (Windows: MSYS2's, without the Switch 2 controllers) instead of building it.
- Linux: `SHADERC=system`: links the system's shaderc instead of building it (see Linux).

### FFmpeg

The game's movies are MP4 files with H.264 video and AAC audio. The first build downloads FFmpeg's source
(`third_party/ffmpeg/`, a pinned release checked against its SHA-256), builds only the MP4 reader and those two
decoders into `obj/`, and links them into the executable. Nothing of FFmpeg needs to be installed or shipped, and the
Linux build runs on any distribution whatever FFmpeg version it has (or none). This needs `curl` and, for FFmpeg's
fast x86 code, `nasm` (without it FFmpeg uses plain C, which is fast enough for these movies). It takes a few minutes,
once. FFmpeg is LGPL 2.1; its license goes into `build/licenses/`.

`make FFMPEG=system` links the system's avformat / avcodec / avutil instead (FFmpeg 5.1 or newer), as a
distribution package would; that build then only runs with that FFmpeg version.

### Making a release

<details>
<summary>For maintainers: building and publishing a release</summary>

`make dist VERSION=<the release's tag>` builds everything with that version and packs it for distribution:

```bash
git fetch --tags                          # (so builds between releases know the last one)
make dist VERSION=0.10.4 BONUS=<path to the bonus savegame's system file>
```

On Windows that writes `dist\Windows-MHGUXX-Relink.0.10.4.zip`; on Linux (or in WSL, with `B=build-linux
O=obj-linux`) `dist/Linux-MHGUXX-Relink.0.10.4.tar.gz`, which keeps the programs executable. Each holds one folder
with `mhguxx-relink(.exe)`, `mhgugame.dll` / `.so`, `mhguxx-relink-updater(.exe)`, the bundled DLLs (Windows) / `libmhgu_cloud.so` (Linux), `licenses\`,
`bonus\system` (from `BONUS`, else left empty), and empty `data\`, `mods\` and `cheats\` folders; never anything of
the game's, or the build folder's settings, caches or mods. `make dist` prints each archive's SHA-256. It stops if
`tools/gen.py` or the other translator sources changed since the last `make gen`: run that first.

On Windows, when the Android SDK is installed (see [docs/research/android.md](docs/research/android.md)), `make dist`
then also writes `dist\Android-MHGUXX-Relink.0.10.4.apk`: arm64 only, with `pipelines.list`, `licenses`, `touch-icons`, the
MHGU CLOUD screen (with `android/libs/`) and the bonus save inside, signed with the release key. `ANDROID_DIST=` leaves it out. Android only installs an update signed with
the same key as the installed app, so every release needs that key: `%USERPROFILE%\.android\mhguxx-relink-release.keystore`
and its password in `mhguxx-relink-release.keystore.pass` beside it. Keep both backed up and copy them to every PC that
makes releases. `make dist` stops when the key isn't there; it never makes a new one by itself. A new key means
players have to uninstall first, and uninstalling deletes their game files and saves. (`make PLATFORM=android
release-key` made it once.)

Upload the archives (and the APK/HAP) to our **netdisk**, not to the repository or GitHub Releases: the repository
stays source only, and netdisk reshares support the project's development costs. Keep the package version consistent
with the tag. The GitHub-release/auto-updater flow is not used for these builds.

The version comes from `git describe --tags`; a build that isn't exactly a tag (`0.10.3-4-gabc1234`) is a development
build and should not be distributed as a release.

`make` fills `licenses\` with everything a copy has to carry: this project's `LICENSE.txt` (MulanPSL-2.0),
`THIRD_PARTY_NOTICES.txt` (third-party notices, upstream and original-contribution attribution/MIT notices and code compiled in), FFmpeg's license, and on Windows
the licenses of the MSYS2 packages behind the bundled DLLs and the libraries linked in. MHGU CLOUD's third-party
dependency notices are shipped as `MHGUCloud-ThirdParty.txt` (also inside the APK's `assets/licenses/`). `licenses\README.txt` lists
those with their versions and where their exact source is, and
holds a written offer for the source of the LGPL DLL among them (libusb, which SDL3 uses): whoever publishes the
release makes that offer, so keep those sources at hand for three years (the MSYS2 address it gives is one copy).

The exe creates the `mods` and `cheats` folders and the ini on first start. Players then add their own `data\` as
described above.

</details>

### Linux

Releases include a native Linux build (the Windows build also runs under Proton / Wine). The Makefile picks
`runtime/platform/linux.c` when `uname -s` isn't Windows and everything else is shared. Besides `make`, `git`, `clang`, `lld`, Python 3.10 or newer, and Rust stable with Cargo (builds `libmhgu_cloud.so` for the Linux MHGU CLOUD panel; `make` does it automatically) it
needs:

- the Vulkan loader and headers, plus `curl` and optionally `nasm` for building FFmpeg (see "FFmpeg" above; no
  FFmpeg package needed);
- `cmake` and the development files of what SDL uses on a desktop: X11 (with Xcursor, Xext, Xfixes, Xi, Xrandr,
  Xss, Xtst), Wayland (wayland-protocols, libxkbcommon, libdecor), PipeWire, PulseAudio, ALSA, libudev, D-Bus and
  libusb (the Switch 2 controllers; SDL loads the system's libusb-1.0.so.0 when one is plugged in).
  Like FFmpeg, the first build downloads pinned releases of SDL3 and shaderc (with glslang and SPIRV-Tools) to
  `third_party/`, checked against their SHA-256, and links them in statically, so the game runs on distributions
  that have neither (Ubuntu 24.04 has no SDL3) and the release needs nothing besides glibc, libstdc++ and the
  Vulkan loader. SDL still loads X11 / Wayland and the audio server from the system when it runs, and when the system
  has an SDL3 of the same version or newer (new controllers, fixes), the game uses that one instead: `log.txt` says
  which (`[ui] SDL ...`), and `MHGU_SDL=bundled` keeps the built-in one. That takes a few
  minutes, once; the build stops if SDL didn't find one of those (`SDL3_NEED`). `make SDL3=system SHADERC=system`
  links the system's `libSDL3.so.0` / `libshaderc_shared.so.1` instead, as a distribution package would;
- `vk_mem_alloc.h` (3.4.0) in `third_party/vk_mem_alloc/`, which the Makefile has on the include path (a
  distro package that installs the header where the compiler looks by default works just as well);
- `zenity` or `kdialog` for the dialog on a fatal error. Without either, the message goes to the terminal and
  to `log.txt` as usual;
- for the updater: zlib's headers to build it, and `libcurl.so.4` (curl) when it runs, which SteamOS and the
  usual desktop distributions have. It loads libcurl itself, so without it the updater just starts the game.

```bash
python3 -m venv tools/venv && tools/venv/bin/pip install -r tools/requirements.txt
make gen GAME=../mhgu/game       # as above: the folder holding exefs/ and romfs/
make -j8 GAME=../mhgu/game
cd build && ./mhguxx-relink
```

`build/` becomes the game folder exactly as on Windows: `mhguxx-relink`, `mhgugame.so` with the recompiled game
code, `libmhgu_cloud.so` (the cloud panel library) and `data/` as hard links to your game files, nothing else; the ini, caches and `mods/` are written beside
them when it runs (`MHGU_HOME=<folder>` puts those there instead). Saves go to
`$XDG_DATA_HOME/MHGUXX-Relink/save`, default `~/.local/share/MHGUXX-Relink/save` — the folder the Windows build
keeps them in under `%APPDATA%`, same layout, so moving a save across is copying `save_0`.

From Windows, the Linux build can be made in WSL with Arch Linux (`wsl --install -d archlinux`), straight from the
Windows checkout, into its own folders so the Windows build is left alone:

```bash
pacman -Syu --needed make git clang lld python cmake vulkan-headers vulkan-icd-loader nasm vulkan-swrast \
    libx11 libxcursor libxext libxfixes libxi libxrandr libxss libxtst wayland wayland-protocols libxkbcommon \
    libdecor pipewire libpulse alsa-lib systemd-libs dbus libusb rust
mkdir -p /usr/local/include/vma && cp /mnt/c/msys64/ucrt64/include/vma/vk_mem_alloc.h /usr/local/include/vma/
make -j16 B=build-linux O=obj-linux     # in the repository, under /mnt/c/...
```

Arch has no package for `vk_mem_alloc.h`; MSYS2's (3.4.0) is the one the Windows build uses. `build-linux/data` can
hold links to the game files (`ln -s /mnt/c/.../exefs build-linux/data/exefs`, same for `romfs`, then
`touch build-linux/data/.complete`) instead of a second copy. It also runs there, in a WSLg window, slowly: WSL's
own Vulkan driver (dzn, Vulkan on Direct3D 12) can't create the renderer's pipeline layouts, so use Mesa's software
one with `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json`. WSLg can't capture the mouse (clicks still work as
buttons), and screenshots come out black there.

## Repository layout

| Folder | What's in it |
| --- | --- |
| `tools/` | the recompiler: `lifter.py` (ARM to C), `neon.py` (NEON / VFP), `gen.py` (whole modules), `nso.py`, test and research tools |
| `runtime/` | the host side: CPU state, kernel and threads, Switch services (`services/`, `hle/`), networking (`net/`), the NVN graphics API on Vulkan (`nvn/`), settings, input, mods, the touch controls and the Windows/Linux cloud panel |
| `updater/` | `mhguxx-relink-updater`: the GitHub-release updater; our compiled builds are distributed via netdisk, so it is not used for them |
| `docs/` | `STATUS.md`: progress, design notes, reverse-engineering findings, debug options; `TOUCH-CONTROLS.md`, `FEDERATION.md`, `FEDERATION-V3.md`, `RELEASE-V3.md`, `SETTINGS_UI.md` |
| `android/` | the Android app: manifest, Java activities (including the MHGU CLOUD screen and `mhsave` converters), `android/libs/` cloud JARs and the APK build (`apk.mk`) |
| `ohos/` | the HarmonyOS (OHOS) port: runtime build rules (`ohos/ohos.mk`), the HAP launcher project (`ohos/mhgu-hap/`), build/sign scripts and validation/parity notes (`ohos/docs/`, `docs/PORT-OHOS-MIGRATION.md`, `docs/PARITY-ANDROID-OHOS.md`) |
| `server/` | the hub (LDN) servers for online multiplayer: `server/original/` (original Go server, [build and run](server/original/README.md)) and `server/federated/` (Go, Python and Rust MHGF v3 federation); overview in [server/README.md](server/README.md) |
| `cloud/` | MHGU CLOUD: Windows/Linux desktop Rust crate (`cloud/pc`), Android/HarmonyOS implementations, Java converters and tests, `cloud/licenses/` dependency notices and the [cloud/README.md](cloud/README.md) guide |
| `tests/` | host-only tests (settings, settings menu, translations) that need no game files |
| `third_party/` | pinned sources of the libraries built in (SDL3, shaderc, FFmpeg, ImGui, FSR) |
| `extras/` | `cheats/`: cheat files players can copy into their `cheats` folder; `pipelines.list`; `touch-icons/`: the 32 touch-control icon sets (GPL-3.0-only, see [docs/TOUCH-CONTROLS.md](docs/TOUCH-CONTROLS.md)) |

## License

MHGUXX-Relink in this repository — including the MHGU CLOUD save feature (`cloud/`) and the federated hub servers
(`server/federated/`) — is under the Mulan Permissive Software License, Version 2 (MulanPSL-2.0, `LICENSE`),
Copyright (c) 2026 MEKCCK. This repository is a fork of
[morerokk/MHGURecomp](https://github.com/morerokk/MHGURecomp), Copyright (c) 2026 Rokk (originally published under
the MIT License); the original upstream MIT notice is retained in `THIRD_PARTY_NOTICES`. The MHGU CLOUD feature
was written by MEKCCK and NovemLaurant (CLOUD integration); the federated hub servers were written by MEKCCK /
MHRelink and are based on the original hub server, Copyright (c) 2026 Rokk. The mid-join feature and the Android
cloud-save improvements and automatic cloud-save prompt were adapted from MHGU-Xth 0.2.6 by XTH, with permission,
and are distributed under MulanPSL-2.0 with attribution to XTH. Their attribution is retained in
`THIRD_PARTY_NOTICES`, which also keeps the MIT notices of the upstream project and the original hub server.
Third-party code (LAS Recomp, Forge, cimgui, Dear ImGui, AMD's FidelityFX SDK (FSR 3.1), FSR-Vulkan, and the cloud
save dependencies) keeps its own license, reproduced in `THIRD_PARTY_NOTICES` and `cloud/licenses/`. The license does
not cover the game or its code, including the recompiled game code a build produces (`mhgugame.dll` / `mhgugame.so`).
The touch-control icon sets in `extras/touch-icons` are a separate work, Copyright (C) 2026 MEKCCK and MHRelink,
licensed under GPL-3.0-only (`extras/touch-icons/LICENSE`); the `official*` sets' weapon art belongs to CAPCOM and
is not covered by that license. The app icon (`extras/icon/app-icon-h.svg` and the copies rasterized from it) is
Copyright (C) 2026 MEKCCK and MHRelink and licensed under GPL-3.0-only (`extras/icon/LICENSE`; see
`extras/icon/README.md`); it is a separate work from the MulanPSL-2.0 code.

## Legal

This project is not affiliated with or endorsed by Capcom or Nintendo. Monster Hunter is a trademark of Capcom. The
repository contains no game code, data or keys; the build reads them from a copy you provide. Please support the
developers by owning the game.
