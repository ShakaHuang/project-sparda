# Changelog

## Unreleased
- **BCn emulation fix (`android/native/vk_driver.cpp`):** `bcnCreateDevice` now forwards the loader `VkLayerDeviceCreateInfo` chain to the BCn layer and resolves device functions via `vkGetDeviceProcAddr`. Fixes `VK_ERROR_INITIALIZATION_FAILED` at `vkCreateDevice` on GPUs without BC texture support (e.g. Mali-G615).
- **System Vulkan is now the default driver (`Launcher.java`, `Dmc5Activity.java`, `VulkanDriverManager.java`):** Auto (Turnip on Adreno 6xx / 7xx <Vk1.3), bundled Turnip, and custom drivers remain selectable in the DRIVER tab. Removing a custom driver now falls back to System.

## Earlier
- Devil May Cry 5 (Steam AppID 601150, DirectX 11 branch) running on Android ARM64 via on-device x86-64 to ARM64 recompilation, with Lazy JIT and optional AOT builds. No game data included.
