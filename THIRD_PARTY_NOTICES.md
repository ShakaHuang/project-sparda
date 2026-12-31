# Third-Party Notices

This repository contains clean-room runtime, launcher, build tooling, and JIT glue code licensed under the MIT License (see `LICENSE`). It contains **no** copyrighted game binaries or game assets from *Devil May Cry 5 (RE Engine)* (all rights belong to their respective owners).

Building the Android APK fetches and links the following open-source third-party projects:

## Cranelift (`cranelift-codegen`, `cranelift-frontend`)
- **Project**: Bytecode Alliance / Wasmtime — <https://github.com/bytecodealliance/wasmtime>
- **License**: Apache License 2.0 with LLVM Exception
- **Usage**: On-device x86-64 → ARM64 / x86-64 code generation in the clean-room Lazy JIT (`jit/`).

## `iced-x86`
- **Project**: <https://github.com/icedland/iced>
- **License**: MIT License
- **Usage**: x86-64 instruction decoding in `jit/`.

## DXVK Native 1.9.2b
- **Project**: <https://github.com/Joshua-Ashton/dxvk-native> (upstream <https://github.com/doitsujin/dxvk>)
- **License**: zlib/libpng License
- **Usage**: Direct3D 11 & DXGI translation layer over Vulkan (with Android WSI in `gfx/dxvk/`).

## DXVK 2.6.9 (GPLALL)
- **Project**: <https://github.com/Digger1955/dxvk-gplall> (upstream <https://github.com/doitsujin/dxvk>), branch `GPLALL-master-2.6.9`
- **License**: zlib/libpng License
- **Usage**: Optional Direct3D 11 translation backend (Vulkan 1.3, GPL + async pipeline compilation), fetched by `tools/fetch_deps.sh`.

## DXVK MaliBridge 3.2
- **Project**: ASEbrahim's DXVK build from MaliBridge (<https://github.com/ASEbrahim/MaliBridge>), upstream <https://github.com/doitsujin/dxvk>, revision `f7895bd`
- **License**: zlib/libpng License (with `dxbc-spirv`, MIT)
- **Usage**: Optional Direct3D 11 translation backend tuned for Mali GPUs. No public git repository exists for this fork, so the pinned source tarball is vendored at `gfx/dxvk/dxvk-malibridge-3.2-f7895bd-src.tar.zst` (SHA-256 `66d5f84ac476d4dd42834fced17848e87ba0277e91b7dbe9cddfd0427a08a40f`) and extracted by `tools/fetch_deps.sh`.

## MaliBridge Vulkan Layer
- **Project**: <https://github.com/ASEbrahim/MaliBridge>, pinned revision `e1728682838d`
- **License**: GPL-3.0
- **Usage**: Optional Vulkan compatibility layer for Mali drivers (`libVkLayer_malibridge_compat.so`, built by `tools/build_malibridge_layer.sh`).

## `bcn_layer`
- **Project**: <https://github.com/leegao/bcn_layer>
- **License**: MIT License
- **Usage**: Optional Vulkan layer for BCn texture format emulation (built by `tools/build_bcn_layer.sh`).

## SDL3 (3.2.12)
- **Project**: <https://github.com/libsdl-org/SDL>
- **License**: zlib License
- **Usage**: Android Activity/window lifecycle, touch/mouse/gamepad input, and audio playback (`android/`).

## `libadrenotools`
- **Project**: <https://github.com/bylaws/libadrenotools>
- **License**: BSD-2-Clause License
- **Usage**: Custom Vulkan driver loading on Android (Auto-Turnip on Adreno 6xx and user-imported `.zip`/`.so` drivers).

## Mesa Turnip (Freedreno Vulkan Driver)
- **Project**: Mesa 3D (<https://gitlab.freedesktop.org/mesa/mesa>) / AdrenoToolsDrivers packaging
- **License**: MIT License
- **Usage**: Optional bundled open-source Vulkan driver for Qualcomm Adreno 6xx GPUs (`libvulkan_turnip.so`).

## `stb_vorbis` / `stb`
- **Project**: <https://github.com/nothings/stb>
- **License**: MIT / Public Domain (Unlicense)
- **Usage**: Optional runtime utility headers.

## Game Trademarks & Copyright
All third-party engine and title trademarks belong to their respective owners. This is an independent, unofficial open-source compatibility project and is not affiliated with or endorsed by the original rights holders You must own a legal PC copy of the game (Steam DX11 non-RT branch) to supply the game files.

- pe-parse (trailofbits/pe-parse, MIT): PE resource parsing for
  user-supplied Lossless.dll shader extraction. Vendored as submodule under
  third_party/lsfg-vk-bionic/thirdparty/pe-parse.
