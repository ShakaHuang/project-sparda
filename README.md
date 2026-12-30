<p align="center"><img src="docs/icon_512.png" width="160" alt="Project Sparda logo" /></p>

<h1 align="center">Project Sparda</h1>


<p align="center">
<a href="https://t.me/shakahuangrecomp">Telegram</a> ·
<a href="https://youtube.com/@thatkidhuang">YouTube</a> ·
<a href="https://github.com/ShakaHuang/project-sparda/releases/latest">Download</a>
</p>

<p align="center">
  <img src="https://img.shields.io/github/v/release/ShakaHuang/project-sparda" alt="Latest release" />
  <img src="https://img.shields.io/github/downloads/ShakaHuang/project-sparda/total" alt="Downloads" />
  <img src="https://img.shields.io/github/stars/ShakaHuang/project-sparda" alt="Stars" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Android-ARM64-3DDC84?logo=android&logoColor=white" alt="Android ARM64" />
  <img src="https://img.shields.io/badge/Vulkan-AC162C?logo=vulkan&logoColor=white" alt="Vulkan" />
  <img src="https://img.shields.io/badge/DirectX_11-DXVK-76B900" alt="DirectX 11 via DXVK" />
  <img src="https://img.shields.io/badge/C%2B%2B-00599C?logo=cplusplus&logoColor=white" alt="C++" />
  <img src="https://img.shields.io/badge/Java-ED8B00?logo=openjdk&logoColor=white" alt="Java" />
  <img src="https://img.shields.io/badge/SDL3-173F4F?logo=sdl&logoColor=white" alt="SDL3" />
  <img src="https://img.shields.io/badge/CMake-064F8C?logo=cmake&logoColor=white" alt="CMake" />
  <img src="https://img.shields.io/badge/Gradle-02303A?logo=gradle&logoColor=white" alt="Gradle" />
</p>


Devil May Cry 5 (PC) running on Android ARM64. The game's x86-64 code is
recompiled to ARM64 on the device itself, and its DirectX 11 rendering
goes through DXVK to Vulkan.
No emulator, no streaming.

> [!IMPORTANT]
> No game files are included. You need your own legally obtained PC copy
> of Devil May Cry 5.

> [!WARNING]
> Experimental. Expect crashes, graphical glitches and slow first launches
> while code compiles.

| Item | Detail |
| --- | --- |
| Game | Devil May Cry 5, Steam AppID 601150 |
| Branch | DirectX 11 |
| Platform | Android ARM64, Vulkan |
| Package | com.shakahuang.dmc5recomp |
| Status | Experimental, expect crashes |

## Before you start

- A PC copy of the game, already downloaded and patched.
- A phone with a Vulkan-capable GPU; Adreno recommended.
- Around 35 GB free for the game files plus JIT cache.

## Setup

1. Install the APK from the Releases page.
2. Copy the whole game folder to `/internalstorage/DMC5`, so that
   `/internalstorage/DMC5/DevilMayCry5.exe` exists. A different location
   can be picked inside the launcher instead.
3. Open the app, check the PLAY tab shows the folder as found,
   then press PLAY. First launch compiles code and is slow.

## Launcher

- **PLAY**: game folder status and launch.
- **DISPLAY**: resolution scale and FPS cap.
- **DRIVER**: Vulkan driver selection. System Vulkan is the default; Auto (Turnip on Adreno 6xx / 7xx <Vk1.3), bundled Turnip, and custom drivers are optional. GPUs without BC texture support (e.g. Mali) get BCn emulation automatically.
- **SETTINGS**: graphics preset and cache clearing.
- **LOG**: last run log, copyable for bug reports.

## Notes

Saves live under the app user folder and survive updates.
Clearing the JIT cache forces a full recompile on next launch.
Report problems in the Telegram channel or GitHub Issues, with the LOG tab attached,
after removing anything personal from it.

## Thanks

Thanks to them, this exists at all:

- **[zwaetschge](https://github.com/zwaetschge)** — the original Android runtime and foundational port work.
- Everyone who tested on Mali, Adreno, and Xclipse and sent logs.

Open-source components retain their respective licenses; see LICENSE
and third-party notices.

Devil May Cry 5 is a trademark of Capcom. This is an unofficial
fan project with no affiliation.
