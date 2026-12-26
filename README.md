<p align="center"><img src="docs/icon_512.png" width="160" alt="Project Sparda logo" /></p>

<p align="center"><img src="docs/icon_512.png" width="160" alt="Project Sparda logo" /></p>

# Project Sparda

<p align="center">
<a href="https://t.me/shakahuangrecomp">Telegram</a> ·
<a href="https://youtube.com/@thatkidhuang">YouTube</a> ·
<a href="https://github.com/ShakaHuang/project-sparda/releases/latest">Download</a>
</p>

<p align="center">
<a href="https://t.me/shakahuangrecomp">Telegram</a> ·
<a href="https://youtube.com/@thatkidhuang">YouTube</a> ·
<a href="https://github.com/ShakaHuang/project-sparda/releases/latest">Download</a>
</p>

Devil May Cry 5 (PC) running on Android ARM64 through on-device
x86-64 to ARM64 recompilation. No game data is included; bring
your own legally obtained copy.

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
2. Copy the whole game folder to `/sdcard/DMC5`, so that
   `/sdcard/DMC5/DevilMayCry5.exe` exists. A different location
   can be picked inside the launcher instead.
3. Open the app, check the PLAY tab shows the folder as found,
   then press PLAY. First launch compiles code and is slow.

## Launcher

- **PLAY**: game folder status and launch.
- **DISPLAY**: resolution scale and FPS cap.
- **DRIVER**: Vulkan driver selection, including custom Turnip.
- **SETTINGS**: graphics preset and cache clearing.
- **LOG**: last run log, copyable for bug reports.

## Notes

Saves live under the app user folder and survive updates.
Clearing the JIT cache forces a full recompile on next launch.
Report problems in the Telegram channel or GitHub Issues, with the LOG tab attached,
after removing anything personal from it.

Devil May Cry 5 is a trademark of Capcom. This is an unofficial
fan project with no affiliation.
