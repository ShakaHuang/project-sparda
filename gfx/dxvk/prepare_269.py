#!/usr/bin/env python3
"""Prepare Digger1955/dxvk-gplall (DXVK 2.6.9 Vulkan 1.3 + GPL + Async + Low Latency)
for Android arm64 DXVK-Native shared library build (libhp_dxvk_269.so).

Usage: prepare_269.py <src third_party/dxvk-gplall> <dst build/dxvk-269>
"""
import hashlib, pathlib, shutil, subprocess, sys

src = pathlib.Path(sys.argv[1]).resolve()
dst = pathlib.Path(sys.argv[2]).resolve()

if not (src / "src" / "dxvk").is_dir():
    sys.exit(f"Missing dxvk-gplall source at {src}")

if dst.exists():
    shutil.rmtree(dst)
dst.mkdir(parents=True)

for sub in ("include", "src"):
    shutil.copytree(src / sub, dst / sub, symlinks=False)

def replace(rel, old, new, optional=False):
    p = dst / rel
    t = p.read_text()
    if old not in t:
        if optional:
            return
        sys.exit(f"prepare_269.py: pattern not found in {rel}:\n{old[:200]}")
    p.write_text(t.replace(old, new, 1))

# 1. Generate version.h & buildenv.h
gen = dst / "generated"
gen.mkdir(exist_ok=True)
(gen / "version.h").write_text('#pragma once\n#define DXVK_VERSION "2.6.9-gplall-android"\n')
(gen / "buildenv.h").write_text(
    '#pragma once\n#define DXVK_TARGET "android-arm64"\n'
    '#define DXVK_COMPILER "clang"\n#define DXVK_COMPILER_VERSION "ndk"\n'
)

# ---- SGSR1 upscale in the present blit (HP_SGSR=1) ----------------------------------------------
_sgsr = (pathlib.Path(__file__).resolve().parent / "sgsr1.glsl").read_text()
_f = "src/dxvk/shaders/dxvk_present_frag_blit.frag"
replace(_f, "void main() {", "layout(constant_id = 8) const bool c_sgsr = false;\n" + _sgsr + "\nvoid main() {")
replace(_f, "  o_color = composite_image(o_color);",
        "  if (c_sgsr && all(lessThan(delta, vec2(1.0f))))\n"
        "    o_color = input_to_sc_rgb(vec4(sgsr1(coord, src_offset, src_offset + src_extent - 1), 1.0f));\n\n"
        "  o_color = composite_image(o_color);")
_h = "src/dxvk/dxvk_swapchain_blitter.h"
replace(_h, "      VkBool32 compositeCursor;\n    };", "      VkBool32 compositeCursor;\n      VkBool32 sgsr;\n    };")
_c = "src/dxvk/dxvk_swapchain_blitter.cpp"
replace(_c, "std::array<VkSpecializationMapEntry, 8> specMap", "std::array<VkSpecializationMapEntry, 9> specMap")
replace(_c, "      { 7, offsetof(SpecConstants, compositeCursor),sizeof(VkBool32) },\n",
        "      { 7, offsetof(SpecConstants, compositeCursor),sizeof(VkBool32) },\n"
        "      { 8, offsetof(SpecConstants, sgsr),           sizeof(VkBool32) },\n")
replace(_c, "    specConstants.compositeHud = key.compositeHud;\n",
        "    specConstants.compositeHud = key.compositeHud;\n"
        "    const char* sgsrEnv = std::getenv(\"HP_SGSR\");\n"
        "    specConstants.sgsr = sgsrEnv && sgsrEnv[0] == '1';\n")

# 2. Compile built-in GLSL shaders (Vulkan 1.3) to C header arrays
shader_dirs = ("src/dxvk/shaders", "src/dxvk/hud/shaders", "src/d3d11/shaders")
n_sh = 0
for d in shader_dirs:
    sd = dst / d
    if not sd.is_dir():
        continue
    for sh in sorted(sd.iterdir()):
        if sh.suffix not in (".comp", ".frag", ".vert", ".geom"):
            continue
        spv = gen / (sh.stem + ".spv")
        hdr = gen / (sh.stem + ".h")
        subprocess.run(
            ["glslangValidator", "--quiet", "--target-env", "vulkan1.3", str(sh), "-o", str(spv)],
            check=True,
        )
        subprocess.run(
            ["glslangValidator", "--quiet", "--target-env", "vulkan1.3", "--vn", sh.stem, str(sh), "-o", str(hdr)],
            check=True,
        )
        n_sh += 1
print(f"[dxvk-269] compiled {n_sh} built-in shaders for Vulkan 1.3")

# 3. Custom Vulkan driver hook (libadrenotools Turnip / custom .so) in vulkan_loader.cpp
replace(
    "src/vulkan/vulkan_loader.cpp",
    "  static std::pair<HMODULE, PFN_vkGetInstanceProcAddr> loadVulkanLibrary() {",
    '  static PFN_vkGetInstanceProcAddr g_android_gipa = nullptr;\n'
    '  extern "C" void dxvkAndroidSetInstanceProcAddr(void* entry) {\n'
    '    g_android_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(entry);\n'
    '  }\n\n'
    '  static std::pair<HMODULE, PFN_vkGetInstanceProcAddr> loadVulkanLibrary() {\n'
    '    if (g_android_gipa)\n'
    '      return std::make_pair(nullptr, g_android_gipa);\n',
)

# 4. Forward DXVK Logger::emitMsg to host runtime.log with deduplication
replace(
    "src/util/log/log.cpp",
    "  void Logger::emitMsg(LogLevel level, const std::string& message) {",
    '  extern "C" void hp_dxvk_log(int level, const char* line);\n\n'
    '  void Logger::emitMsg(LogLevel level, const std::string& message) {\n'
    '    if (level >= LogLevel::Warn)\n'
    '      hp_dxvk_log(int(level), message.c_str());\n',
)

# 5. Wire Win32 Semaphore / Event / CloseHandle compatibility to host Win64 runtime handles
replace(
    "src/util/util_win32_compat.h",
    """inline HANDLE CreateSemaphoreA(
        SECURITY_ATTRIBUTES*  lpSemaphoreAttributes,
        LONG                  lInitialCount,
        LONG                  lMaximumCount,
        LPCSTR                lpName) {
/*
  dxvk::Logger::warn("CreateSemaphoreA not implemented.");
*/
  return nullptr;
}""",
    """extern "C" {
  void* hp_dxvk_sem_create(uint32_t initial, uint32_t max);
  void  hp_dxvk_sem_release(void* h);
  void  hp_dxvk_event_set(void* h);
  void  hp_dxvk_handle_close(void* h);
}

inline HANDLE CreateSemaphoreA(
        SECURITY_ATTRIBUTES*  lpSemaphoreAttributes,
        LONG                  lInitialCount,
        LONG                  lMaximumCount,
        LPCSTR                lpName) {
  (void)lpSemaphoreAttributes; (void)lpName;
  return reinterpret_cast<HANDLE>(hp_dxvk_sem_create(
    uint32_t(lInitialCount > 0 ? lInitialCount : 0),
    uint32_t(lMaximumCount > 0 ? lMaximumCount : 1)));
}""",
)
replace(
    "src/util/util_win32_compat.h",
    """inline BOOL ReleaseSemaphore(
        HANDLE hSemaphore,
        LONG   lReleaseCount,
        LONG*  lpPreviousCount) {
/*
  dxvk::Logger::warn("ReleaseSemaphore not implemented.");
*/
  return FALSE;
}

inline BOOL SetEvent(HANDLE hEvent) {
/*
  dxvk::Logger::warn("SetEvent not implemented.");
*/
  return FALSE;
}""",
    """inline BOOL ReleaseSemaphore(
        HANDLE hSemaphore,
        LONG   lReleaseCount,
        LONG*  lpPreviousCount) {
  if (lpPreviousCount) *lpPreviousCount = 0;
  if (!hSemaphore) return FALSE;
  for (LONG i = 0; i < lReleaseCount; i++)
    hp_dxvk_sem_release(hSemaphore);
  return TRUE;
}

inline BOOL SetEvent(HANDLE hEvent) {
  if (!hEvent) return FALSE;
  hp_dxvk_event_set(hEvent);
  return TRUE;
}""",
)
replace(
    "src/util/util_win32_compat.h",
    """inline BOOL CloseHandle(HANDLE hObject) {
/*
  dxvk::Logger::warn("CloseHandle not implemented.");
*/
  return FALSE;
}""",
    """inline BOOL CloseHandle(HANDLE hObject) {
  if (hObject) hp_dxvk_handle_close(hObject);
  return TRUE;
}""",
)

# 6. Register HpAndroidWSI in wsi_platform.h & wsi_platform.cpp (default on Android)
replace(
    "src/wsi/wsi_platform.h",
    "#if defined(DXVK_WSI_WIN32)\n  extern WsiBootstrap Win32WSI;\n#endif",
    "#if defined(DXVK_WSI_HP)\n  extern WsiBootstrap HpAndroidWSI;\n#endif\n"
    "#if defined(DXVK_WSI_WIN32)\n  extern WsiBootstrap Win32WSI;\n#endif",
)
replace(
    "src/wsi/wsi_platform.cpp",
    "#if defined(DXVK_WSI_WIN32)\n    &Win32WSI,\n#endif",
    "#if defined(DXVK_WSI_HP)\n    &HpAndroidWSI,\n#endif\n"
    "#if defined(DXVK_WSI_WIN32)\n    &Win32WSI,\n#endif",
)
replace(
    "src/wsi/wsi_platform.cpp",
    '#if defined(DXVK_WSI_WIN32)\n        hint = "Win32";\n#else\n        throw DxvkError("DXVK_WSI_DRIVER environment variable unset");\n#endif',
    '#if defined(DXVK_WSI_HP)\n        hint = "HP";\n#elif defined(DXVK_WSI_WIN32)\n        hint = "Win32";\n#else\n        throw DxvkError("DXVK_WSI_DRIVER environment variable unset");\n#endif',
)

# 7. Stub wsi_edid.cpp on Android (no libdisplay-info dependency needed)
(dst / "src" / "wsi" / "wsi_edid.cpp").write_text(
    '#include "wsi_edid.h"\n'
    'namespace dxvk::wsi {\n'
    '  std::optional<WsiDisplayMetadata> parseColorimetryInfo(const WsiEdidData&) {\n'
    '    return std::nullopt;\n'
    '  }\n'
    '}\n'
)

# 8. Android ANativeWindow surface-generation tracking in dxvk_presenter.h/.cpp
replace(
    "src/dxvk/dxvk_presenter.h",
    "    VkSurfaceKHR                m_surface     = VK_NULL_HANDLE;",
    "    VkSurfaceKHR                m_surface     = VK_NULL_HANDLE;\n"
    "    uint64_t                    m_surfaceGen  = 0;",
)
replace(
    "src/dxvk/dxvk_presenter.cpp",
    '#include "dxvk_presenter.h"',
    '#include "dxvk_presenter.h"\n\n'
    'extern "C" uint64_t hp_wsi_surface_gen(void);',
)
replace(
    "src/dxvk/dxvk_presenter.cpp",
    "    if (m_surface) {\n      vr = createSwapChain();",
    "    if (m_surface && m_surfaceGen != hp_wsi_surface_gen()) {\n"
    "      destroySurface();\n"
    "    }\n"
    "    if (m_surface) {\n      vr = createSwapChain();",
)
replace(
    "src/dxvk/dxvk_presenter.cpp",
    "    if (!m_surface) {\n      vr = createSurface();",
    "    if (!m_surface) {\n      m_surfaceGen = hp_wsi_surface_gen();\n      vr = createSurface();",
)
replace(
    "src/dxvk/dxvk_presenter.cpp",
    "  void Presenter::updateSwapChain() {\n    if (m_dirtySurface || m_dirtySwapchain) {",
    "  void Presenter::updateSwapChain() {\n"
    "    if (m_surface && m_surfaceGen != hp_wsi_surface_gen())\n"
    "      m_dirtySurface = true;\n"
    "    if (m_dirtySurface || m_dirtySwapchain) {",
    optional=True,
)

# 9. Android: ignore VK_SUBOPTIMAL_KHR (landscape preTransform mismatch) and cap swapchain image bloat
replace(
    "src/dxvk/dxvk_presenter.cpp",
    """    if (m_acquireStatus != VK_SUCCESS && m_swapchain)
      Logger::info(str::format("Presenter: Got ", m_acquireStatus, ", recreating swapchain"));

    // If the swap chain is out of date, recreate it and retry. It
    // is possible that we do not get a new swap chain here, e.g.
    // because the window is minimized.
    if (m_acquireStatus != VK_SUCCESS || !m_swapchain) {""",
    """    if (m_acquireStatus != VK_SUCCESS && m_acquireStatus != VK_SUBOPTIMAL_KHR && m_swapchain)
      Logger::info(str::format("Presenter: Got ", m_acquireStatus, ", recreating swapchain"));

    // On Android landscape surfaces, VK_SUBOPTIMAL_KHR is returned every frame due to
    // IDENTITY preTransform vs compositor rotation. Only recreate on actual errors.
    if ((m_acquireStatus != VK_SUCCESS && m_acquireStatus != VK_SUBOPTIMAL_KHR) || !m_swapchain) {""",
)
replace(
    "src/dxvk/dxvk_presenter.cpp",
    """    if (status == VK_SUCCESS) {
      PresenterSync& nextSync = m_semaphores.at(m_frameIndex);""",
    """    if (status == VK_SUCCESS || status == VK_SUBOPTIMAL_KHR) {
      PresenterSync& nextSync = m_semaphores.at(m_frameIndex);""",
)
replace(
    "src/dxvk/dxvk_presenter.cpp",
    """    if (status != VK_SUCCESS) {
      Logger::info(str::format("Presenter: Got ", status, ", recreating swapchain"));

      m_dirtySwapchain = true;
    }""",
    """    if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR) {
      Logger::info(str::format("Presenter: Got ", status, ", recreating swapchain"));

      m_dirtySwapchain = true;
    }""",
)
replace(
    "src/dxvk/dxvk_presenter.cpp",
    "    uint32_t count = options.minSwapchainLatency ? minImageCount : (minImageCount + 1);",
    "    uint32_t count = (options.minSwapchainLatency || minImageCount >= 3u) ? minImageCount : (minImageCount + 1);",
)

# 9b. Mesa PanVK: retry swapchain with plainer parameters on failure
replace(
    "src/dxvk/dxvk_presenter.cpp",
    """    if ((status = m_vkd->vkCreateSwapchainKHR(m_vkd->device(), &swapInfo, nullptr, &m_swapchain))) {
      Logger::err(str::format("Presenter: Failed to create Vulkan swapchain: ", status));
      return status;
    }""",
    """    {
      const auto& sc = caps.surfaceCapabilities;
      Logger::info(str::format("Presenter: caps minImg=", sc.minImageCount, " maxImg=", sc.maxImageCount,
        " curExtent=", sc.currentExtent.width, "x", sc.currentExtent.height,
        " minExtent=", sc.minImageExtent.width, "x", sc.minImageExtent.height,
        " maxExtent=", sc.maxImageExtent.width, "x", sc.maxImageExtent.height,
        " transforms=", uint32_t(sc.supportedTransforms), " curTransform=", uint32_t(sc.currentTransform),
        " alpha=", uint32_t(sc.supportedCompositeAlpha), " usage=", uint32_t(sc.supportedUsageFlags)));
      status = m_vkd->vkCreateSwapchainKHR(m_vkd->device(), &swapInfo, nullptr, &m_swapchain);
      for (int attempt = 1; status && attempt <= 4; attempt++) {
        Logger::warn(str::format("Presenter: swapchain attempt ", attempt - 1, " failed: ", status, ", retrying plainer"));
        if (attempt == 1) {
          Logger::info(str::format("Presenter: swapInfo extent=", swapInfo.imageExtent.width, "x", swapInfo.imageExtent.height,
            " format=", uint32_t(swapInfo.imageFormat), " usage=", uint32_t(swapInfo.imageUsage),
            " alpha=", uint32_t(swapInfo.compositeAlpha), " transform=", uint32_t(swapInfo.preTransform),
            " minImg=", swapInfo.minImageCount, " presentMode=", uint32_t(swapInfo.presentMode)));
          if (sc.currentExtent.width != ~0u && sc.currentExtent.height != ~0u)
            swapInfo.imageExtent = sc.currentExtent;
          if (!(sc.supportedCompositeAlpha & swapInfo.compositeAlpha))
            swapInfo.compositeAlpha = VkCompositeAlphaFlagBitsKHR(sc.supportedCompositeAlpha & -int32_t(sc.supportedCompositeAlpha));
          if (!(sc.supportedTransforms & swapInfo.preTransform))
            swapInfo.preTransform = sc.currentTransform;
        } else if (attempt == 2) {
          swapInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR;
          m_presentMode = VK_PRESENT_MODE_FIFO_KHR;
          swapInfo.minImageCount = sc.minImageCount;
        } else if (attempt == 3) {
          swapInfo.imageUsage &= sc.supportedUsageFlags;
          if (!swapInfo.imageUsage)
            swapInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        } else {
          swapInfo.pNext = nullptr;
          swapInfo.flags = 0;
        }
        status = m_vkd->vkCreateSwapchainKHR(m_vkd->device(), &swapInfo, nullptr, &m_swapchain);
      }
      if (status) {
        Logger::err(str::format("Presenter: Failed to create Vulkan swapchain: ", status));
        return status;
      }
    }""",
)

# 10. Android/ARM64: portable prefetch shim, 32 MiB chunk cap, AND thread-safety lock in import*Resource()
replace(
    "src/dxvk/dxvk_memory.cpp",
    "#include <xmmintrin.h>",
    "#if defined(__x86_64__) || defined(__i386__)\n#include <xmmintrin.h>\n#else\n#define _MM_HINT_T0 3\nstatic inline void _mm_prefetch(const char* p, int) { __builtin_prefetch(p, 0, 3); }\n#endif",
)
replace(
    "src/dxvk/dxvk_memory.cpp",
    "VkDeviceSize chunkSize = MaxChunkSize;",
    "VkDeviceSize chunkSize = 32u << 20;",
    optional=True,
)
replace(
    "src/dxvk/dxvk_memory.cpp",
    """  Rc<DxvkResourceAllocation> DxvkMemoryAllocator::importBufferResource(
    const VkBufferCreateInfo&         createInfo,
    const DxvkAllocationInfo&         allocationInfo,
    const DxvkBufferImportInfo&       importInfo) {
    Rc<DxvkResourceAllocation> allocation = m_allocationPool.create(this, nullptr);""",
    """  Rc<DxvkResourceAllocation> DxvkMemoryAllocator::importBufferResource(
    const VkBufferCreateInfo&         createInfo,
    const DxvkAllocationInfo&         allocationInfo,
    const DxvkBufferImportInfo&       importInfo) {
    std::unique_lock lock(m_mutex);
    Rc<DxvkResourceAllocation> allocation = m_allocationPool.create(this, nullptr);""",
)
replace(
    "src/dxvk/dxvk_memory.cpp",
    """  Rc<DxvkResourceAllocation> DxvkMemoryAllocator::importImageResource(
    const VkImageCreateInfo&          createInfo,
    const DxvkAllocationInfo&         allocationInfo,
          VkImage                     imageHandle) {
    Rc<DxvkResourceAllocation> allocation = m_allocationPool.create(this, nullptr);""",
    """  Rc<DxvkResourceAllocation> DxvkMemoryAllocator::importImageResource(
    const VkImageCreateInfo&          createInfo,
    const DxvkAllocationInfo&         allocationInfo,
          VkImage                     imageHandle) {
    std::unique_lock lock(m_mutex);
    Rc<DxvkResourceAllocation> allocation = m_allocationPool.create(this, nullptr);""",
)

# 11. Single shared library: avoid duplicate Logger::s_instance between d3d11_main and dxgi_main
replace(
    "src/dxgi/dxgi_main.cpp",
    '  Logger Logger::s_instance("dxgi.log");\n',
    '  // logger instance: see d3d11_main.cpp (single library)\n',
)

# 12. Quiet harmless stubbed EDID metadata warning
replace(
    "src/dxgi/dxgi_output.cpp",
    'Logger::err("DXGI: Failed to parse display metadata + colorimetry info, using blank.");',
    'Logger::info("DXGI: Using default display metadata on Android WSI.");',
)

# 13. Persistent on-disk VkPipelineCache for DXVK 2.6.9 (saves compiled GPU binaries across restarts)
replace(
    "src/dxvk/dxvk_device.h",
    """    void waitForIdle();
    
  private:""",
    """    void waitForIdle();

    VkPipelineCache hpPipelineCache() const { return m_hpPipeCache; }
    void saveHpPipelineCache();
    
  private:""",
)
replace(
    "src/dxvk/dxvk_device.h",
    """    Rc<vk::DeviceFn>            m_vkd;
    D3DKMT_HANDLE               m_kmtLocal = 0;""",
    """    Rc<vk::DeviceFn>            m_vkd;
    VkPipelineCache             m_hpPipeCache = VK_NULL_HANDLE;
    D3DKMT_HANDLE               m_kmtLocal = 0;
    static VkPipelineCache initHpPipelineCache(const Rc<vk::DeviceFn>& vkd);""",
)
replace(
    "src/dxvk/dxvk_device.cpp",
    '#include "framepacer/dxvk_framepacer.h"\n',
    """#include "framepacer/dxvk_framepacer.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" const char* hp_userdir(void);
static dxvk::DxvkDevice* g_hpPipeCacheDev = nullptr;
static dxvk::mutex g_hpPipeCacheMu;
extern "C" void hp_dxvk_save_pipeline_cache(void) {
  std::lock_guard<dxvk::mutex> lk(g_hpPipeCacheMu);
  if (g_hpPipeCacheDev) g_hpPipeCacheDev->saveHpPipelineCache();
}
""",
)
replace(
    "src/dxvk/dxvk_device.cpp",
    """    m_vkd               (vkd),
    m_debugFlags        (instance->debugFlags()),""",
    """    m_vkd               (vkd),
    m_hpPipeCache       (initHpPipelineCache(vkd)),
    m_debugFlags        (instance->debugFlags()),""",
)
replace(
    "src/dxvk/dxvk_device.cpp",
    """      else
        m_kmtLocal = create.hDevice;
    }

  }""",
    """      else
        m_kmtLocal = create.hDevice;
    }
    {
      std::lock_guard<dxvk::mutex> lk(g_hpPipeCacheMu);
      g_hpPipeCacheDev = this;
    }
  }

  static std::string hpPipeCachePath() {
    const char* dir = std::getenv("DXVK_STATE_CACHE_PATH");
    if (dir && *dir) return std::string(dir) + "/vk_pipeline.cache";
    const char* u = hp_userdir();
    if (u && *u) return std::string(u) + "/dxvk269_cache/vk_pipeline.cache";
    return std::string();
  }

  VkPipelineCache DxvkDevice::initHpPipelineCache(const Rc<vk::DeviceFn>& vkd) {
    std::vector<char> blob;
    std::string p = hpPipeCachePath();
    if (!p.empty()) {
      FILE* f = std::fopen(p.c_str(), "rb");
      if (f) {
        if (std::fseek(f, 0, SEEK_END) == 0) {
          long sz = std::ftell(f);
          if (sz > 0 && sz < (128l << 20)) {
            std::rewind(f);
            blob.resize(size_t(sz));
            if (std::fread(blob.data(), 1, blob.size(), f) != blob.size()) blob.clear();
          }
        }
        std::fclose(f);
      }
    }
    VkPipelineCacheCreateInfo ci = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    ci.initialDataSize = blob.size();
    ci.pInitialData = blob.empty() ? nullptr : blob.data();
    VkPipelineCache cache = VK_NULL_HANDLE;
    if (vkd->vkCreatePipelineCache(vkd->device(), &ci, nullptr, &cache) == VK_SUCCESS) {
      Logger::info(str::format("DXVK-269: VkPipelineCache loaded (", blob.size() / 1024, " KiB)"));
      return cache;
    }
    return VK_NULL_HANDLE;
  }

  void DxvkDevice::saveHpPipelineCache() {
    if (!m_hpPipeCache) return;
    std::string p = hpPipeCachePath();
    if (p.empty()) return;
    size_t sz = 0;
    if (m_vkd->vkGetPipelineCacheData(m_vkd->device(), m_hpPipeCache, &sz, nullptr) != VK_SUCCESS || sz == 0)
      return;
    std::vector<char> blob(sz);
    if (m_vkd->vkGetPipelineCacheData(m_vkd->device(), m_hpPipeCache, &sz, blob.data()) != VK_SUCCESS || sz == 0)
      return;
    std::string tmp = p + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    bool ok = (std::fwrite(blob.data(), 1, sz, f) == sz);
    std::fclose(f);
    if (ok) std::rename(tmp.c_str(), p.c_str());
    else std::remove(tmp.c_str());
  }""",
)
replace(
    "src/dxvk/dxvk_device.cpp",
    """    // Stop workers explicitly in order to prevent
    // access to structures that are being destroyed.
    m_objects.pipelineManager().stopWorkerThreads();
  }""",
    """    // Stop workers explicitly in order to prevent
    // access to structures that are being destroyed.
    m_objects.pipelineManager().stopWorkerThreads();

    {
      std::lock_guard<dxvk::mutex> lk(g_hpPipeCacheMu);
      if (g_hpPipeCacheDev == this) g_hpPipeCacheDev = nullptr;
    }
    saveHpPipelineCache();
    if (m_hpPipeCache) {
      m_vkd->vkDestroyPipelineCache(m_vkd->device(), m_hpPipeCache, nullptr);
      m_hpPipeCache = VK_NULL_HANDLE;
    }
  }""",
)
replace(
    "src/dxvk/dxvk_graphics.cpp",
    "vk->vkCreateGraphicsPipelines(vk->device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);",
    "vk->vkCreateGraphicsPipelines(vk->device(), m_device->hpPipelineCache(), 1, &info, nullptr, &pipeline);",
)
replace(
    "src/dxvk/dxvk_shader.cpp",
    "vk->vkCreateGraphicsPipelines(vk->device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);",
    "vk->vkCreateGraphicsPipelines(vk->device(), m_device->hpPipelineCache(), 1, &info, nullptr, &pipeline);",
)
replace(
    "src/dxvk/dxvk_shader.cpp",
    "vk->vkCreateComputePipelines(vk->device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);",
    "vk->vkCreateComputePipelines(vk->device(), m_device->hpPipelineCache(), 1, &info, nullptr, &pipeline);",
)
replace(
    "src/dxvk/dxvk_compute.cpp",
    """    VkResult vr = vk->vkCreateComputePipelines(vk->device(),
          VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);""",
    """    VkResult vr = vk->vkCreateComputePipelines(vk->device(),
          m_device->hpPipelineCache(), 1, &info, nullptr, &pipeline);""",
)


# 14. Mali: make forced FL11 features optional (same set as gfx/dxvk/prepare.py native)
for _feat in ("independentBlend", "shaderImageGatherExtended", "multiDrawIndirect",
              "geometryShader", "depthClamp", "depthBiasClamp", "sampleRateShading",
              "occlusionQueryPrecise", "fullDrawIndexUint32", "robustBufferAccess",
                          "dualSrcBlend", "fillModeNonSolid", "multiViewport",
                          "shaderClipDistance", "shaderCullDistance", "textureCompressionBC"):
    replace("src/dxvk/dxvk_device_info.cpp",
            f"ENABLE_FEATURE(core.features, {_feat}, true)",
            f"ENABLE_FEATURE(core.features, {_feat}, false)")
for _feat in ("robustBufferAccess2", "nullDescriptor"):
    replace("src/dxvk/dxvk_device_info.cpp",
            f"ENABLE_EXT_FEATURE(extRobustness2, {_feat}, true)",
            f"ENABLE_EXT_FEATURE(extRobustness2, {_feat}, false)")
replace("src/dxvk/dxvk_device_info.cpp",
        "ENABLE_FEATURE(vk11, shaderDrawParameters, true)",
        "ENABLE_FEATURE(vk11, shaderDrawParameters, false)")

# 15. No VK_EXT_robustness2 nullDescriptor (stock Mali): DXVK 2.x writes VK_NULL_HANDLE
# for every unbound D3D11 slot, which the driver dereferences (SIGSEGV in libGLES_mali).
# Step 14 only stopped requiring the feature; bind zero-filled dummies instead.
replace("src/dxvk/dxvk_unbound.h",
        "    VkSampler samplerHandle();\n",
        """    VkSampler samplerHandle();

    /**
     * \\brief Replaces a null descriptor with a zero-filled dummy
     * Only for devices without the nullDescriptor feature.
     */
    void patchNullDescriptor(
            VkDescriptorType      type,
            VkImageViewType       viewType,
            bool                  multisampled,
            DxvkLegacyDescriptor& info);

    /** \\brief Dummy vertex buffer slice */
    DxvkResourceBufferInfo dummySlice();

    /** \\brief Dummy sampled image view in GENERAL layout */
    VkImageView dummyView(VkImageViewType viewType, bool multisampled);
""")
replace("src/dxvk/dxvk_unbound.h",
        "    Rc<DxvkBuffer> createBuffer();\n",
        """    Rc<DxvkBuffer> createBuffer();

    void createDummyViews();

    std::once_flag                  m_viewsOnce;
    std::array<VkImage, 4>          m_images  = { };
    std::array<VkDeviceMemory, 4>   m_memory  = { };
    std::array<VkImageView, 7>      m_views   = { };
    std::array<VkImageView, 2>      m_msViews = { };
    VkBufferView                    m_texelView = VK_NULL_HANDLE;
""")
replace("src/dxvk/dxvk_unbound.h", "#include <mutex>\n",
        "#include <array>\n#include <mutex>\n\n#include \"dxvk_descriptor.h\"\n")
replace("src/dxvk/dxvk_unbound.cpp",
        """  DxvkUnboundResources::~DxvkUnboundResources() {
    
  }
""",
        """  DxvkUnboundResources::~DxvkUnboundResources() {
    auto vk = m_device->vkd();

    for (auto v : m_views)   vk->vkDestroyImageView(vk->device(), v, nullptr);
    for (auto v : m_msViews) vk->vkDestroyImageView(vk->device(), v, nullptr);
    vk->vkDestroyBufferView(vk->device(), m_texelView, nullptr);
    for (auto i : m_images)  vk->vkDestroyImage(vk->device(), i, nullptr);
    for (auto m : m_memory)  vk->vkFreeMemory(vk->device(), m, nullptr);
  }


  DxvkResourceBufferInfo DxvkUnboundResources::dummySlice() {
    bufferHandle();
    auto slice = m_buffer->getSliceHandle();
    return { slice.handle, slice.offset, slice.length };
  }


  VkImageView DxvkUnboundResources::dummyView(VkImageViewType viewType, bool multisampled) {
    std::call_once(m_viewsOnce, [this] { createDummyViews(); });

    if (multisampled)
      return m_msViews[viewType == VK_IMAGE_VIEW_TYPE_2D_ARRAY ? 1 : 0];

    return m_views[uint32_t(viewType) < m_views.size() ? uint32_t(viewType) : uint32_t(VK_IMAGE_VIEW_TYPE_2D)];
  }


  void DxvkUnboundResources::patchNullDescriptor(
          VkDescriptorType      type,
          VkImageViewType       viewType,
          bool                  multisampled,
          DxvkLegacyDescriptor& info) {
    switch (type) {
      case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
      case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
      case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
        if (!info.image.imageView) {
          info.image.imageView = dummyView(viewType, multisampled);
          info.image.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        }
        break;

      case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
      case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
        if (!info.bufferView) {
          std::call_once(m_viewsOnce, [this] { createDummyViews(); });
          info.bufferView = m_texelView;
        }
        break;

      case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
      case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
      case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
        if (!info.buffer.buffer) {
          auto slice = dummySlice();
          info.buffer = { slice.buffer, slice.offset, slice.size };
        }
        break;

      default:
        break;
    }
  }


  void DxvkUnboundResources::createDummyViews() {
    auto vk = m_device->vkd();
    auto memProps = m_device->adapter()->memoryProperties();

    auto check = [] (VkResult vr) {
      if (vr != VK_SUCCESS)
        throw DxvkError(str::format("DxvkUnboundResources: dummy resource failed: ", vr));
    };

    // 0: 1D, 1: 2D/cube (6 layers), 2: 3D, 3: 2D multisampled
    for (uint32_t i = 0; i < m_images.size(); i++) {
      VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
      info.flags       = i == 1 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
      info.imageType   = i == 0 ? VK_IMAGE_TYPE_1D : i == 2 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
      info.format      = VK_FORMAT_R8G8B8A8_UNORM;
      info.extent      = { 1, 1, 1 };
      info.mipLevels   = 1;
      info.arrayLayers = i == 1 ? 6 : 1;
      info.samples     = i == 3 ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;
      info.tiling      = VK_IMAGE_TILING_OPTIMAL;
      info.usage       = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                       | (i == 3 ? 0 : VK_IMAGE_USAGE_STORAGE_BIT);
      check(vk->vkCreateImage(vk->device(), &info, nullptr, &m_images[i]));

      VkMemoryRequirements req = { };
      vk->vkGetImageMemoryRequirements(vk->device(), m_images[i], &req);

      VkMemoryAllocateInfo alloc = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
      alloc.allocationSize = req.size;

      for (uint32_t t = 0; t < memProps.memoryTypeCount; t++) {
        if ((req.memoryTypeBits & (1u << t))
         && (memProps.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
          alloc.memoryTypeIndex = t;
          break;
        }
      }

      check(vk->vkAllocateMemory(vk->device(), &alloc, nullptr, &m_memory[i]));
      check(vk->vkBindImageMemory(vk->device(), m_images[i], m_memory[i], 0));
    }

    auto makeView = [&] (uint32_t image, VkImageViewType type, uint32_t layers) {
      VkImageViewCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
      info.image    = m_images[image];
      info.viewType = type;
      info.format   = VK_FORMAT_R8G8B8A8_UNORM;
      info.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers };

      VkImageView view = VK_NULL_HANDLE;
      check(vk->vkCreateImageView(vk->device(), &info, nullptr, &view));
      return view;
    };

    m_views[VK_IMAGE_VIEW_TYPE_1D]         = makeView(0, VK_IMAGE_VIEW_TYPE_1D, 1);
    m_views[VK_IMAGE_VIEW_TYPE_1D_ARRAY]   = makeView(0, VK_IMAGE_VIEW_TYPE_1D_ARRAY, 1);
    m_views[VK_IMAGE_VIEW_TYPE_2D]         = makeView(1, VK_IMAGE_VIEW_TYPE_2D, 1);
    m_views[VK_IMAGE_VIEW_TYPE_2D_ARRAY]   = makeView(1, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 1);
    m_views[VK_IMAGE_VIEW_TYPE_CUBE]       = makeView(1, VK_IMAGE_VIEW_TYPE_CUBE, 6);
    m_views[VK_IMAGE_VIEW_TYPE_CUBE_ARRAY] = makeView(1, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, 6);
    m_views[VK_IMAGE_VIEW_TYPE_3D]         = makeView(2, VK_IMAGE_VIEW_TYPE_3D, 1);
    m_msViews[0]                           = makeView(3, VK_IMAGE_VIEW_TYPE_2D, 1);
    m_msViews[1]                           = makeView(3, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 1);

    bufferHandle();

    VkBufferViewCreateInfo texel = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
    texel.buffer = m_buffer->getSliceHandle().handle;
    texel.offset = m_buffer->getSliceHandle().offset;
    texel.range  = m_buffer->getSliceHandle().length;
    texel.format = VK_FORMAT_R32_UINT;
    check(vk->vkCreateBufferView(vk->device(), &texel, nullptr, &m_texelView));

    // Transition to GENERAL and zero-fill, once
    VkCommandPoolCreateInfo poolInfo = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    poolInfo.queueFamilyIndex = m_device->queues().graphics.queueFamily;

    VkCommandPool pool = VK_NULL_HANDLE;
    check(vk->vkCreateCommandPool(vk->device(), &poolInfo, nullptr, &pool));

    VkCommandBufferAllocateInfo cmdInfo = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cmdInfo.commandPool        = pool;
    cmdInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    check(vk->vkAllocateCommandBuffers(vk->device(), &cmdInfo, &cmd));

    VkCommandBufferBeginInfo begin = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    check(vk->vkBeginCommandBuffer(cmd, &begin));

    std::array<VkImageMemoryBarrier2, 4> barriers = { };

    for (uint32_t i = 0; i < m_images.size(); i++) {
      barriers[i] = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
      barriers[i].dstStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
      barriers[i].dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
      barriers[i].oldLayout     = VK_IMAGE_LAYOUT_UNDEFINED;
      barriers[i].newLayout     = VK_IMAGE_LAYOUT_GENERAL;
      barriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      barriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      barriers[i].image = m_images[i];
      barriers[i].subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, i == 1 ? 6u : 1u };
    }

    VkDependencyInfo dep = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.imageMemoryBarrierCount = barriers.size();
    dep.pImageMemoryBarriers    = barriers.data();
    vk->vkCmdPipelineBarrier2(cmd, &dep);

    VkClearColorValue zero = { };

    for (uint32_t i = 0; i < m_images.size(); i++) {
      vk->vkCmdClearColorImage(cmd, m_images[i], VK_IMAGE_LAYOUT_GENERAL,
        &zero, 1, &barriers[i].subresourceRange);
    }

    check(vk->vkEndCommandBuffer(cmd));

    VkFenceCreateInfo fenceInfo = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence = VK_NULL_HANDLE;
    check(vk->vkCreateFence(vk->device(), &fenceInfo, nullptr, &fence));

    VkCommandBufferSubmitInfo cmdSubmit = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
    cmdSubmit.commandBuffer = cmd;

    VkSubmitInfo2 submit = { VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos    = &cmdSubmit;

    m_device->lockSubmission();
    VkResult vr = vk->vkQueueSubmit2(m_device->queues().graphics.queueHandle, 1, &submit, fence);
    m_device->unlockSubmission();
    check(vr);
    check(vk->vkWaitForFences(vk->device(), 1, &fence, VK_TRUE, ~0ull));

    vk->vkDestroyFence(vk->device(), fence, nullptr);
    vk->vkDestroyCommandPool(vk->device(), pool, nullptr);
  }
""")

# unbound slots in the regular binding path
replace("src/dxvk/dxvk_context.cpp",
        """            default:
              /* nothing to do */;
          }
        }
""",
        """            default:
              /* nothing to do */;
          }
        }

        if (unlikely(!m_device->features().extRobustness2.nullDescriptor)) {
          m_common->dummyResources().patchNullDescriptor(binding.getDescriptorType(),
            binding.getViewType(), binding.isMultisampled(), descriptorInfo);
        }
""")
replace("src/dxvk/dxvk_context.cpp",
        """        buffers[i] = VK_NULL_HANDLE;
        offsets[i] = 0;
        lengths[i] = 0;
        strides[i] = 0;
      }""",
        """        buffers[i] = VK_NULL_HANDLE;
        offsets[i] = 0;
        lengths[i] = 0;
        strides[i] = 0;

        if (unlikely(!m_device->features().extRobustness2.nullDescriptor)) {
          auto slice = m_common->dummyResources().dummySlice();
          buffers[i] = slice.buffer;
          offsets[i] = slice.offset;
          lengths[i] = slice.size;
        }
      }""")
# meta copy / resolve leave the stencil slot null for depth-less sources
_ctx = dst / "src/dxvk/dxvk_context.cpp"
_t = _ctx.read_text()
_old = """    if (views.srcStencilView) {
      descriptorImages[1].imageView = views.srcStencilView->handle();
      descriptorImages[1].imageLayout = srcLayout;
    }
"""
_new = _old + """
    if (!descriptorImages[1].imageView && !m_device->features().extRobustness2.nullDescriptor) {
      descriptorImages[1].imageView = m_common->dummyResources().dummyView(VK_IMAGE_VIEW_TYPE_2D_ARRAY,
        views.srcImageView->image()->info().sampleCount != VK_SAMPLE_COUNT_1_BIT);
      descriptorImages[1].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
"""
if _t.count(_old) != 2:
    sys.exit("prepare_269.py: expected 2 stencil descriptor sites")
_ctx.write_text(_t.replace(_old, _new))

# 16. Per-feature opt-out of swapchain_maintenance1 (set by vk_driver.cpp behind MaliBridge).
replace("src/dxvk/dxvk_device_info.cpp",
        '''          f.extensionSupported->specVersion = std::max(1u, iter->specVersion);
      }
    }
''',
        '''          f.extensionSupported->specVersion = std::max(1u, iter->specVersion);
      }
    }

    const char* noSm1 = std::getenv("HP_NO_SWAPCHAIN_MAINT1");
    if (noSm1 && std::strcmp(noSm1, "0")) {
      m_extensionsSupported.extSwapchainMaintenance1.specVersion = 0u;
      m_extensionsSupported.khrSwapchainMaintenance1.specVersion = 0u;
      Logger::info("hp: swapchain_maintenance1 disabled");
    }
''')
replace("src/dxvk/dxvk_device_info.cpp", "#include", "#include <cstdlib>\n#include <cstring>\n#include")

# 17. Stock Mali: keep shader modules alive. Without GPL, DXVK creates a module for every
# pipeline compile and destroys it right after; Mali r44p1 aborts inside vkDestroyShaderModule.
# Modules are reused by SPIR-V content, so memory grows only with unique shaders.
_sh = "src/dxvk/dxvk_shader.cpp"
replace(_sh, "#include <unordered_set>\n", """#include <unordered_set>
#include <mutex>
#include <string>
""")
replace(_sh, "  void DxvkShaderStageInfo::addStage(\n", """  static bool hpKeepShaderModules(const DxvkDevice* device) {
    return device->properties().core.properties.vendorID == 0x13B5u;
  }

  static VkResult hpCachedShaderModule(
    const Rc<vk::DeviceFn>&          vk,
    const VkShaderModuleCreateInfo&  info,
          VkShaderModule*            module) {
    static std::mutex mutex;
    static std::unordered_map<std::string, VkShaderModule> modules;

    VkDevice device = vk->device();
    std::string key(reinterpret_cast<const char*>(&device), sizeof(device));
    key.append(reinterpret_cast<const char*>(info.pCode), info.codeSize);

    std::lock_guard<std::mutex> lock(mutex);
    auto entry = modules.find(key);

    if (entry != modules.end()) {
      *module = entry->second;
      return VK_SUCCESS;
    }

    VkResult vr = vk->vkCreateShaderModule(device, &info, nullptr, module);

    if (!vr)
      modules.emplace(std::move(key), *module);

    return vr;
  }


  void DxvkShaderStageInfo::addStage(
""")
replace(_sh, "      if (vk->vkCreateShaderModule(vk->device(), &moduleInfo, nullptr, &shaderModule))\n",
        """      VkResult vr = hpKeepShaderModules(m_device)
        ? hpCachedShaderModule(vk, moduleInfo, &shaderModule)
        : vk->vkCreateShaderModule(vk->device(), &moduleInfo, nullptr, &shaderModule);

      if (vr)
""")
replace(_sh, """  DxvkShaderStageInfo::~DxvkShaderStageInfo() {
    auto vk = m_device->vkd();
""", """  DxvkShaderStageInfo::~DxvkShaderStageInfo() {
    if (hpKeepShaderModules(m_device))
      return;

    auto vk = m_device->vkd();
""")

# Record SHA256 of prepare_269.py for incremental builds
sha = hashlib.sha256(pathlib.Path(__file__).read_bytes()+b''.join(x.read_bytes() for x in sorted(pathlib.Path(__file__).resolve().parents[2].glob('patches/dxvk-gplall/*.patch')))).hexdigest()
(dst / "PREPARE_269_SHA256").write_text(sha + "\n")
print(f"[dxvk-269] prepared {dst} cleanly (sha={sha[:12]})")
