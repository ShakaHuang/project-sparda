// Custom Vulkan driver loader via libadrenotools (BSD-2-Clause) for Project Sparda (RE Engine 2019).
// Supports:
//   - DMC5_VK_DRIVER=auto   : Auto-select bundled Mesa Turnip ONLY on Adreno 6xx; System Vulkan on
//                            Adreno 7xx/8xx and Mali/Immortalis/Xclipse.
//   - DMC5_VK_DRIVER=turnip : Force bundled Mesa Turnip (libvulkan_turnip.so).
//   - DMC5_VK_DRIVER=system : Force stock System Vulkan driver.
//   - DMC5_VK_DRIVER_DIR + DMC5_VK_DRIVER_LIB : Load user-imported custom Vulkan driver (.zip/.so)
//                            via libadrenotools with safe automatic fallback to System Vulkan.
//
// Two-stage SELinux-safe GPU detection: /sys/class/kgsl/kgsl-3d0/gpu_model with fallback through
// system libvulkan.so -> vkGetPhysicalDeviceProperties (vendorID == 0x5143).
#include <android/log.h>
#include <dlfcn.h>
#include <unistd.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#ifdef DMC5_ADRENOTOOLS
#include <adrenotools/driver.h>
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include "dmc5_spv_flicker.h"
#endif

static void* g_vk_gipa = nullptr;
static char g_vk_summary[256] = "Vulkan driver: System (default)";
static char g_vk_gpu[128] = "unknown";

extern "C" __attribute__((visibility("default"))) void* dmc5GetVulkanInstanceProcAddr(void) { return g_vk_gipa; }
extern "C" const char* dmc5GetVulkanDriverSummary(void) { return g_vk_summary; }
extern "C" const char* dmc5GetDetectedGpu(void) { return g_vk_gpu; }

static void setSummary(const char* fmt, const char* a, const char* b = "", const char* c = "") {
    std::snprintf(g_vk_summary, sizeof(g_vk_summary), fmt, a ? a : "", b ? b : "", c ? c : "");
    __android_log_print(ANDROID_LOG_INFO, "DMC5Recomp", "%s", g_vk_summary);
}

#ifdef DMC5_ADRENOTOOLS
static bool probeVulkanDriverHasAdapter(void* gipaRaw, std::string* outName = nullptr) {
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipaRaw);
    if (!gipa) return false;
    auto createInst = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    if (!createInst) return false;
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    if (createInst(&ici, nullptr, &inst) != VK_SUCCESS || !inst) return false;
    auto enumDevs = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
    auto getProps = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
    auto destroyInst = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance"));
    uint32_t count = 0;
    bool ok = enumDevs && enumDevs(inst, &count, nullptr) == VK_SUCCESS && count > 0;
    if (ok && outName && getProps) {
        VkPhysicalDevice dev = VK_NULL_HANDLE;
        uint32_t one = 1;
        if (enumDevs(inst, &one, &dev) == VK_SUCCESS && dev != VK_NULL_HANDLE) {
            VkPhysicalDeviceProperties props{};
            getProps(dev, &props);
            *outName = props.deviceName;
        }
    }
    if (destroyInst) destroyInst(inst, nullptr);
    return ok;
}

static std::string readKgslModel() {
    FILE* fp = std::fopen("/sys/class/kgsl/kgsl-3d0/gpu_model", "r");
    if (!fp) return {};
    char buf[128]{};
    size_t n = std::fread(buf, 1, sizeof(buf) - 1, fp);
    std::fclose(fp);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) --n;
    return std::string(buf, n);
}

static std::string querySystemVulkanGpu(uint32_t* outVendorId, uint32_t* outApiVersion) {
    if (outVendorId) *outVendorId = 0;
    if (outApiVersion) *outApiVersion = 0;
    void* sysVk = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!sysVk) return {};
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(sysVk, "vkGetInstanceProcAddr"));
    std::string name;
    if (gipa) {
        auto createInst = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
        if (createInst) {
            VkApplicationInfo app{};
            app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
            app.apiVersion = VK_API_VERSION_1_1;
            VkInstanceCreateInfo ici{};
            ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
            ici.pApplicationInfo = &app;
            VkInstance inst = VK_NULL_HANDLE;
            if (createInst(&ici, nullptr, &inst) == VK_SUCCESS && inst) {
                auto enumDevs = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
                auto getProps = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
                auto destroyInst = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance"));
                uint32_t count = 1;
                VkPhysicalDevice dev = VK_NULL_HANDLE;
                if (enumDevs && getProps && enumDevs(inst, &count, &dev) == VK_SUCCESS && count > 0 && dev) {
                    VkPhysicalDeviceProperties props{};
                    getProps(dev, &props);
                    if (outVendorId) *outVendorId = props.vendorID;
                    if (outApiVersion) *outApiVersion = props.apiVersion;
                    name = props.deviceName;
                }
                if (destroyInst) destroyInst(inst, nullptr);
            }
        }
    }
    dlclose(sysVk);
    return name;
}

extern "C" const char* dmc5QuerySystemGpuName(void) {
    static std::string cached;
    if (cached.empty()) cached = querySystemVulkanGpu(nullptr, nullptr);
    return cached.c_str();
}

static bool isTurnipAutoGpu(const std::string& raw, uint32_t vendorId, uint32_t sysApiVersion) {
    if (vendorId != 0 && vendorId != 0x5143) return false; // 0x5143 = Qualcomm
    std::string lower;
    lower.reserve(raw.size());
    for (char c : raw) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    size_t pos = lower.find("adreno");
    if (pos == std::string::npos) return false;
    pos += 6;
    while (pos < lower.size() && !std::isdigit(static_cast<unsigned char>(lower[pos]))) ++pos;
    if (pos >= lower.size()) return false;
    if (lower[pos] == '6') return true; // Adreno 6xx: always Auto-Turnip
    /* Adreno 7xx shipping legacy Vulkan < 1.3 (e.g. Samsung Tab S8 / S22 Adreno 730 on Qualcomm
     * 512.615.98 Vulkan 1.1.128) suffers severe RE Engine post-process corruption on stock driver;
     * bundled Mesa Turnip provides Vulkan 1.4+ and clean rendering. Adreno 7xx >= 1.3 and 8xx
     * (e.g. Odin 3 Adreno 830) stay on System Vulkan. */
    if (lower[pos] == '7' && sysApiVersion > 0 && sysApiVersion < VK_MAKE_API_VERSION(0, 1, 3, 0))
        return true;
    return false;
}
#endif

#ifdef DMC5_ADRENOTOOLS
/* System driver without BC textures (e.g. Mali-G615 r44): enable the bundled bcn_layer. */
static PFN_vkGetInstanceProcAddr g_sys_gipa = nullptr;

static PFN_vkGetInstanceProcAddr g_layer_gipa = nullptr;
static PFN_vkGetDeviceProcAddr g_layer_gdpa = nullptr;
static PFN_vkGetDeviceProcAddr g_sys_gdpa = nullptr;
static bool g_layer_is_malibridge = false;

static VkInstance g_bcn_instance = VK_NULL_HANDLE;
static VkResult VKAPI_CALL sysCreateDeviceNext(VkPhysicalDevice pd, const VkDeviceCreateInfo* ci,
                                               const VkAllocationCallbacks* a, VkDevice* out) {
    auto real = reinterpret_cast<PFN_vkCreateDevice>(g_sys_gipa(g_bcn_instance, "vkCreateDevice"));
    VkResult r = real ? real(pd, ci, a, out) : VK_ERROR_INITIALIZATION_FAILED;
    if (r != VK_SUCCESS) fprintf(stderr, "[bcn] next vkCreateDevice -> %d\n", r);
    return r;
}
static VkResult VKAPI_CALL sysCreateInstanceNext(const VkInstanceCreateInfo* ci,
                                                 const VkAllocationCallbacks* a, VkInstance* out) {
    auto real = reinterpret_cast<PFN_vkCreateInstance>(g_sys_gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    VkResult r = real(ci, a, out);
    if (r == VK_SUCCESS && out) g_bcn_instance = *out;
    fprintf(stderr, "[bcn] next vkCreateInstance -> %d inst=%p\n", r, (void*)g_bcn_instance);
    return r;
}
/* PanVK parity with the stock Arm driver.
 *
 * DXVK builds its SPIR-V from what the driver reports. PanVK reports more than Arm's driver, so the
 * game's compaction shaders come out in another form and MaliBridge's lockstep fix turns all of its
 * barriers into memory-only ones (same 3 and 14 barrier points as on stock, none that synchronize),
 * so the flicker stays. This filter sits under the layer, next to the driver: on PanVK it reports
 * what the stock driver of this phone reports for the things that shape DXVK's shaders and paths.
 * Nothing here is used on the stock driver or on non-PanVK drivers. DMC5_PANVK_PARITY=0 turns it off. */
static constexpr uint32_t kDriverArm = 9, kDriverPanvk = 20; /* VkDriverId */

static struct {
    bool on = false;
    std::vector<VkExtensionProperties> exts;
    VkPhysicalDeviceFloatControlsProperties fc{};
    VkPhysicalDeviceLimits limits{};
    uint32_t apiVersion = 0;
} g_parity;

/* Extensions DXVK turns into different shaders, pipelines or image layouts. Hidden only when the
 * stock driver does not have them. */
static const char* const kParityHide[] = {
    "VK_KHR_shader_float_controls2",
    "VK_KHR_shader_subgroup_uniform_control_flow",
    "VK_KHR_shader_untyped_pointers",
    "VK_EXT_graphics_pipeline_library",
    "VK_KHR_unified_image_layouts",
};

static uint32_t driverIdOf(PFN_vkGetPhysicalDeviceProperties2 gp2, VkPhysicalDevice pd) {
    VkPhysicalDeviceDriverProperties drv{};
    drv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    VkPhysicalDeviceProperties2 p2{};
    p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    p2.pNext = &drv;
    gp2(pd, &p2);
    return static_cast<uint32_t>(drv.driverID);
}

/* Call while g_sys_gipa still points at the system libvulkan.so. */
static void queryStockParity() {
    const char* env = std::getenv("DMC5_PANVK_PARITY");
    if (env && std::strcmp(env, "0") == 0) return;
    auto create = reinterpret_cast<PFN_vkCreateInstance>(g_sys_gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    if (!create || create(&ci, nullptr, &inst) != VK_SUCCESS) return;
    auto devs = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(g_sys_gipa(inst, "vkEnumeratePhysicalDevices"));
    auto gp2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(g_sys_gipa(inst, "vkGetPhysicalDeviceProperties2"));
    auto enumExt = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        g_sys_gipa(inst, "vkEnumerateDeviceExtensionProperties"));
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(g_sys_gipa(inst, "vkDestroyInstance"));
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    uint32_t n = 1;
    if (devs && gp2 && enumExt && devs(inst, &n, &pd) >= 0 && n > 0 && driverIdOf(gp2, pd) == kDriverArm) {
        g_parity.fc.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
        VkPhysicalDeviceProperties2 p2{};
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &g_parity.fc;
        gp2(pd, &p2);
        g_parity.fc.pNext = nullptr;
        g_parity.limits = p2.properties.limits;
        g_parity.apiVersion = p2.properties.apiVersion;
        uint32_t count = 0;
        if (enumExt(pd, nullptr, &count, nullptr) == VK_SUCCESS && count) {
            g_parity.exts.resize(count);
            if (enumExt(pd, nullptr, &count, g_parity.exts.data()) == VK_SUCCESS) g_parity.on = true;
        }
    }
    if (destroy) destroy(inst, nullptr);
}

static bool parityApplies(VkPhysicalDevice pd) {
    if (!g_parity.on) return false;
    auto gp2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        g_sys_gipa(g_bcn_instance, "vkGetPhysicalDeviceProperties2"));
    return gp2 && driverIdOf(gp2, pd) == kDriverPanvk;
}

static void parityProps(VkPhysicalDeviceProperties& p) {
    if (g_parity.apiVersion && p.apiVersion > g_parity.apiVersion) p.apiVersion = g_parity.apiVersion;
    auto& l = p.limits;
    const auto& s = g_parity.limits;
    if (l.maxUniformBufferRange > s.maxUniformBufferRange) l.maxUniformBufferRange = s.maxUniformBufferRange;
    if (l.maxPerStageDescriptorUniformBuffers > s.maxPerStageDescriptorUniformBuffers)
        l.maxPerStageDescriptorUniformBuffers = s.maxPerStageDescriptorUniformBuffers;
    if (l.minStorageBufferOffsetAlignment < s.minStorageBufferOffsetAlignment)
        l.minStorageBufferOffsetAlignment = s.minStorageBufferOffsetAlignment;
}

#define PARITY_COPY_FLOAT(dst) do { \
    const auto& s = g_parity.fc; \
    (dst).denormBehaviorIndependence = s.denormBehaviorIndependence; \
    (dst).roundingModeIndependence = s.roundingModeIndependence; \
    (dst).shaderSignedZeroInfNanPreserveFloat16 = s.shaderSignedZeroInfNanPreserveFloat16; \
    (dst).shaderSignedZeroInfNanPreserveFloat32 = s.shaderSignedZeroInfNanPreserveFloat32; \
    (dst).shaderSignedZeroInfNanPreserveFloat64 = s.shaderSignedZeroInfNanPreserveFloat64; \
    (dst).shaderDenormPreserveFloat16 = s.shaderDenormPreserveFloat16; \
    (dst).shaderDenormPreserveFloat32 = s.shaderDenormPreserveFloat32; \
    (dst).shaderDenormPreserveFloat64 = s.shaderDenormPreserveFloat64; \
    (dst).shaderDenormFlushToZeroFloat16 = s.shaderDenormFlushToZeroFloat16; \
    (dst).shaderDenormFlushToZeroFloat32 = s.shaderDenormFlushToZeroFloat32; \
    (dst).shaderDenormFlushToZeroFloat64 = s.shaderDenormFlushToZeroFloat64; \
    (dst).shaderRoundingModeRTEFloat16 = s.shaderRoundingModeRTEFloat16; \
    (dst).shaderRoundingModeRTEFloat32 = s.shaderRoundingModeRTEFloat32; \
    (dst).shaderRoundingModeRTEFloat64 = s.shaderRoundingModeRTEFloat64; \
    (dst).shaderRoundingModeRTZFloat16 = s.shaderRoundingModeRTZFloat16; \
    (dst).shaderRoundingModeRTZFloat32 = s.shaderRoundingModeRTZFloat32; \
    (dst).shaderRoundingModeRTZFloat64 = s.shaderRoundingModeRTZFloat64; \
} while (0)

static void VKAPI_CALL parityGetProps(VkPhysicalDevice pd, VkPhysicalDeviceProperties* out) {
    auto real = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
        g_sys_gipa(g_bcn_instance, "vkGetPhysicalDeviceProperties"));
    real(pd, out);
    if (parityApplies(pd)) parityProps(*out);
}

static void VKAPI_CALL parityGetProps2(VkPhysicalDevice pd, VkPhysicalDeviceProperties2* out) {
    auto real = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        g_sys_gipa(g_bcn_instance, "vkGetPhysicalDeviceProperties2"));
    real(pd, out);
    if (!parityApplies(pd)) return;
    parityProps(out->properties);
    for (auto* n = static_cast<VkBaseOutStructure*>(out->pNext); n; n = n->pNext) {
        if (n->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES)
            PARITY_COPY_FLOAT(*reinterpret_cast<VkPhysicalDeviceFloatControlsProperties*>(n));
        else if (n->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES)
            PARITY_COPY_FLOAT(*reinterpret_cast<VkPhysicalDeviceVulkan12Properties*>(n));
    }
}

static VkResult VKAPI_CALL parityEnumExt(VkPhysicalDevice pd, const char* layer, uint32_t* count,
                                         VkExtensionProperties* out) {
    auto real = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        g_sys_gipa(g_bcn_instance, "vkEnumerateDeviceExtensionProperties"));
    if (layer || !parityApplies(pd)) return real(pd, layer, count, out);
    uint32_t n = 0;
    VkResult r = real(pd, nullptr, &n, nullptr);
    if (r != VK_SUCCESS) return r;
    std::vector<VkExtensionProperties> all(n);
    r = real(pd, nullptr, &n, all.data());
    if (r != VK_SUCCESS) return r;
    all.resize(n);
    std::vector<VkExtensionProperties> kept;
    for (const auto& e : all) {
        bool hide = false;
        for (const char* h : kParityHide) hide = hide || std::strcmp(e.extensionName, h) == 0;
        for (const auto& s : g_parity.exts)
            if (hide && std::strcmp(e.extensionName, s.extensionName) == 0) hide = false;
        if (!hide) kept.push_back(e);
    }
    static bool logged = false;
    if (!logged) {
        logged = true;
        fprintf(stderr, "[vk] PanVK parity: on, %zu extension(s) hidden to match the stock driver\n",
                all.size() - kept.size());
    }
    if (!out) { *count = static_cast<uint32_t>(kept.size()); return VK_SUCCESS; }
    uint32_t cap = *count, total = static_cast<uint32_t>(kept.size());
    *count = cap < total ? cap : total;
    for (uint32_t i = 0; i < *count; i++) out[i] = kept[i];
    return cap < total ? VK_INCOMPLETE : VK_SUCCESS;
}

static PFN_vkVoidFunction parityHook(const char* name) {
    if (!g_parity.on) return nullptr;
    if (std::strcmp(name, "vkEnumerateDeviceExtensionProperties") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(parityEnumExt);
    if (std::strcmp(name, "vkGetPhysicalDeviceProperties") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(parityGetProps);
    if (std::strcmp(name, "vkGetPhysicalDeviceProperties2") == 0 ||
        std::strcmp(name, "vkGetPhysicalDeviceProperties2KHR") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(parityGetProps2);
    return nullptr;
}

static PFN_vkVoidFunction VKAPI_CALL sysGipaNext(VkInstance inst, const char* name) {
    if (std::strcmp(name, "vkCreateInstance") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(sysCreateInstanceNext);
    if (std::strcmp(name, "vkCreateDevice") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(sysCreateDeviceNext);
    if (auto f = parityHook(name)) return f;
    if (inst == VK_NULL_HANDLE) inst = g_bcn_instance;
    auto f = g_sys_gipa(inst, name);
    return f;
}

/* DMC5 flicker with DXVK 1.9.2 (and other builds of its DXBC compiler): MaliBridge's lockstep
 * rewrite only recognises DXVK 3.x SPIR-V, so patch the two draw-list shaders here. This sits
 * under the layer, so it sees the code the driver would get. DMC5_FLICKER_FIX=0 disables it. */
static PFN_vkCreateShaderModule g_sys_create_shader_module = nullptr;

static VkResult VKAPI_CALL flickerCreateShaderModule(VkDevice dev, const VkShaderModuleCreateInfo* ci,
                                                     const VkAllocationCallbacks* a, VkShaderModule* out) {
    std::vector<uint32_t> code;
    unsigned loops = dmc5flicker::rewrite(ci->pCode, ci->codeSize, code);
    if (!loops) return g_sys_create_shader_module(dev, ci, a, out);
    VkShaderModuleCreateInfo copy = *ci;
    copy.pCode = code.data();
    copy.codeSize = code.size() * sizeof(uint32_t);
    VkResult r = g_sys_create_shader_module(dev, &copy, a, out);
    __android_log_print(ANDROID_LOG_INFO, "DMC5Recomp", "[vk] DMC5 flicker fix: compute shader rewritten (%u loop) -> %d", loops, r);
    fprintf(stderr, "[vk] DMC5 flicker fix: compute shader rewritten (%u loop) -> %d\n", loops, r);
    return r;
}

static PFN_vkVoidFunction VKAPI_CALL sysGdpa(VkDevice dev, const char* name) {
    if (!g_sys_gdpa && g_sys_gipa)
        g_sys_gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(g_sys_gipa(g_bcn_instance, "vkGetDeviceProcAddr"));
    auto f = g_sys_gdpa ? g_sys_gdpa(dev, name) : nullptr;
    const char* fix = std::getenv("DMC5_FLICKER_FIX");
    if (f && std::strcmp(name, "vkCreateShaderModule") == 0 && !(fix && std::strcmp(fix, "0") == 0)) {
        g_sys_create_shader_module = reinterpret_cast<PFN_vkCreateShaderModule>(f);
        return reinterpret_cast<PFN_vkVoidFunction>(flickerCreateShaderModule);
    }
    return f;
}

static PFN_vkVoidFunction VKAPI_CALL sysGpdpa(VkInstance inst, const char* name) {
    if (auto f = parityHook(name)) return f;
    auto gpdpa = reinterpret_cast<PFN_GetPhysicalDeviceProcAddr>(
        g_sys_gipa(inst ? inst : g_bcn_instance, "vkGetPhysicalDeviceProcAddr"));
    if (gpdpa) return gpdpa(inst, name);
    return g_sys_gipa(inst, name);
}

static VkResult VKAPI_CALL bcnCreateInstance(const VkInstanceCreateInfo* ci, const VkAllocationCallbacks* a, VkInstance* out) {
    auto real = reinterpret_cast<PFN_vkCreateInstance>(g_sys_gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    /* MaliBridge's layer covers BC plus the other features stock Mali lacks and its shader
     * compiler bugs. bcn_layer stays as the fallback (also: DMC5_MALI_LAYER=bcn). */
    const char* pick = std::getenv("DMC5_MALI_LAYER");
    void* lib = (pick && std::strcmp(pick, "bcn") == 0) ? nullptr
        : dlopen("libVkLayer_malibridge_compat.so", RTLD_NOW | RTLD_LOCAL);
    g_layer_is_malibridge = lib != nullptr;
    /* MaliBridge (pinned rev) cannot copy the swapchain_maintenance1 feature struct and cuts
     * the device pNext chain there. Keep DXVK 2.x from adding it. HP_NO_SWAPCHAIN_MAINT1=0 opts out. */
    if (g_layer_is_malibridge) setenv("HP_NO_SWAPCHAIN_MAINT1", "1", 0);
    if (!lib) lib = dlopen("libVkLayer_bcn.so", RTLD_NOW | RTLD_LOCAL);
    __android_log_print(ANDROID_LOG_INFO, "DMC5Recomp", "[vk] Mali layer: %s", g_layer_is_malibridge ? "MaliBridge" : "BCn");
    fprintf(stderr, "[vk] Mali layer: %s\n", g_layer_is_malibridge ? "MaliBridge" : "BCn");
    if (!lib) { __android_log_print(ANDROID_LOG_ERROR, "DMC5Recomp", "[bcn] dlopen libVkLayer_bcn.so failed: %s", dlerror()); return real(ci, a, out); }
    g_layer_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    g_layer_gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(dlsym(lib, "vkGetDeviceProcAddr"));
    auto layerCreate = g_layer_gipa && g_layer_gdpa ? reinterpret_cast<PFN_vkCreateInstance>(g_layer_gipa(VK_NULL_HANDLE, "vkCreateInstance")) : nullptr;
    if (!layerCreate) { __android_log_print(ANDROID_LOG_ERROR, "DMC5Recomp", "[bcn] layer has no vkCreateInstance"); return real(ci, a, out); }
    VkLayerInstanceLink link{nullptr, sysGipaNext, sysGpdpa};
    VkLayerInstanceCreateInfo chain{};
    chain.sType = VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO;
    chain.pNext = const_cast<void*>(ci->pNext);
    chain.function = VK_LAYER_LINK_INFO;
    chain.u.pLayerInfo = &link;
    VkInstanceCreateInfo copy = *ci;
    copy.pNext = &chain;
    VkResult r = layerCreate(&copy, a, out);
    if (r == VK_SUCCESS && out) g_bcn_instance = *out;
    __android_log_print(ANDROID_LOG_INFO, "DMC5Recomp", "[bcn] manual chain vkCreateInstance -> %d", r);
    return r;
}

static PFN_vkCreateDevice g_layer_create_device = nullptr;
static VkResult VKAPI_CALL bcnCreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo* ci,
                                           const VkAllocationCallbacks* a, VkDevice* out) {
    /* Layer spoofs textureCompressionBC=1; the real Mali driver rejects device
     * creation if DXVK enables it. Strip it (and Features2 chain) on the way down. */
    VkBool32 saved = VK_FALSE;
    auto* feats = const_cast<VkPhysicalDeviceFeatures*>(ci->pEnabledFeatures);
    if (feats && !g_layer_is_malibridge) { saved = feats->textureCompressionBC; feats->textureCompressionBC = VK_FALSE; }
    struct Saved2 { VkPhysicalDeviceFeatures2* f; VkBool32 v; } saved2[4]; int n2 = 0;
    for (auto* n = const_cast<VkBaseOutStructure*>(reinterpret_cast<const VkBaseOutStructure*>(ci->pNext));
         n && n2 < 4 && !g_layer_is_malibridge; n = n->pNext) {
        if (n->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) {
            auto* f2 = reinterpret_cast<VkPhysicalDeviceFeatures2*>(n);
            saved2[n2++] = {f2, f2->features.textureCompressionBC};
            f2->features.textureCompressionBC = VK_FALSE;
        }
    }
    if (!g_sys_gdpa)
        g_sys_gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(g_sys_gipa(g_bcn_instance, "vkGetDeviceProcAddr"));
    VkLayerDeviceLink dlink{nullptr, sysGipaNext, sysGdpa};
    VkLayerDeviceCreateInfo dchain{};
    dchain.sType = VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO;
    dchain.pNext = const_cast<void*>(ci->pNext);
    dchain.function = VK_LAYER_LINK_INFO;
    dchain.u.pLayerInfo = &dlink;
    VkDeviceCreateInfo copy = *ci;
    copy.pNext = &dchain;
    VkResult r = g_layer_create_device(pd, &copy, a, out);
    if (feats && !g_layer_is_malibridge) feats->textureCompressionBC = saved;
    for (int i = 0; i < n2; i++) saved2[i].f->features.textureCompressionBC = saved2[i].v;
    __android_log_print(ANDROID_LOG_INFO, "DMC5Recomp", "[bcn] vkCreateDevice (BC stripped=%d) -> %d", (int)saved, (int)r);
    return r;
}

/* MaliBridge's layer fakes BC in the format-feature queries but hands the image-format
 * queries to the driver, which rejects BC on Mali. DXVK asks those before every texture,
 * so D3D11 CreateTexture2D failed with E_INVALIDARG. Ask with the format the layer can
 * decode into instead; the limits are what the app needs. */
static PFN_vkGetPhysicalDeviceImageFormatProperties g_layer_ifp = nullptr;
static PFN_vkGetPhysicalDeviceImageFormatProperties2 g_layer_ifp2 = nullptr;

static VkFormat bcStandIn(VkFormat f) {
    switch (f) {
    case VK_FORMAT_BC1_RGB_UNORM_BLOCK: case VK_FORMAT_BC1_RGBA_UNORM_BLOCK:
    case VK_FORMAT_BC2_UNORM_BLOCK: case VK_FORMAT_BC3_UNORM_BLOCK:
    case VK_FORMAT_BC7_UNORM_BLOCK: return VK_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_BC1_RGB_SRGB_BLOCK: case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
    case VK_FORMAT_BC2_SRGB_BLOCK: case VK_FORMAT_BC3_SRGB_BLOCK:
    case VK_FORMAT_BC7_SRGB_BLOCK: return VK_FORMAT_R8G8B8A8_SRGB;
    case VK_FORMAT_BC4_UNORM_BLOCK: return VK_FORMAT_R8_UNORM;
    case VK_FORMAT_BC4_SNORM_BLOCK: return VK_FORMAT_R8_SNORM;
    case VK_FORMAT_BC5_UNORM_BLOCK: return VK_FORMAT_R8G8_UNORM;
    case VK_FORMAT_BC5_SNORM_BLOCK: return VK_FORMAT_R8G8_SNORM;
    case VK_FORMAT_BC6H_UFLOAT_BLOCK: case VK_FORMAT_BC6H_SFLOAT_BLOCK:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

static VkResult VKAPI_CALL bcImageFormatProps(VkPhysicalDevice pd, VkFormat format, VkImageType type,
        VkImageTiling tiling, VkImageUsageFlags usage, VkImageCreateFlags flags, VkImageFormatProperties* out) {
    VkResult r = g_layer_ifp(pd, format, type, tiling, usage, flags, out);
    VkFormat sub = bcStandIn(format);
    if (r != VK_ERROR_FORMAT_NOT_SUPPORTED || sub == VK_FORMAT_UNDEFINED || tiling != VK_IMAGE_TILING_OPTIMAL)
        return r;
    return g_layer_ifp(pd, sub, type, tiling, usage,
                       flags & ~VkImageCreateFlags(VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT), out);
}

static VkResult VKAPI_CALL bcImageFormatProps2(VkPhysicalDevice pd, const VkPhysicalDeviceImageFormatInfo2* in,
        VkImageFormatProperties2* out) {
    VkResult r = g_layer_ifp2(pd, in, out);
    VkFormat sub = bcStandIn(in->format);
    if (r != VK_ERROR_FORMAT_NOT_SUPPORTED || sub == VK_FORMAT_UNDEFINED || in->tiling != VK_IMAGE_TILING_OPTIMAL)
        return r;
    VkPhysicalDeviceImageFormatInfo2 alt = *in;
    alt.pNext = nullptr; /* a view-format list would still name the BC formats */
    alt.format = sub;
    alt.flags &= ~VkImageCreateFlags(VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT);
    return g_layer_ifp2(pd, &alt, out);
}

static PFN_vkVoidFunction VKAPI_CALL bcnGipa(VkInstance inst, const char* name) {
    if (inst == VK_NULL_HANDLE && std::strcmp(name, "vkCreateInstance") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(bcnCreateInstance);
    if (inst != VK_NULL_HANDLE && g_layer_gipa) {
        /* The layer's GIPA does not intercept vkGetDeviceProcAddr (the Android loader
         * normally does that). Without this DXVK loads device functions straight from
         * the Mali driver, so BCn images skip the layer and crash libGLES_mali. */
        if (g_layer_gdpa && std::strcmp(name, "vkGetDeviceProcAddr") == 0)
            return reinterpret_cast<PFN_vkVoidFunction>(g_layer_gdpa);
        if (auto f = g_layer_gipa(inst, name)) {
            if (g_layer_is_malibridge && std::strcmp(name, "vkGetPhysicalDeviceImageFormatProperties") == 0) {
                g_layer_ifp = reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties>(f);
                return reinterpret_cast<PFN_vkVoidFunction>(bcImageFormatProps);
            }
            if (g_layer_is_malibridge && std::strncmp(name, "vkGetPhysicalDeviceImageFormatProperties2", 41) == 0) {
                g_layer_ifp2 = reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties2>(f);
                return reinterpret_cast<PFN_vkVoidFunction>(bcImageFormatProps2);
            }
            if (std::strcmp(name, "vkCreateDevice") == 0) {
                g_layer_create_device = reinterpret_cast<PFN_vkCreateDevice>(f);
                return reinterpret_cast<PFN_vkVoidFunction>(bcnCreateDevice);
            }
            return f;
        }
    }
    return g_sys_gipa(inst, name);
}

static bool systemLacksBc() {
    void* lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
    g_sys_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    if (!g_sys_gipa) return false;
    auto create = reinterpret_cast<PFN_vkCreateInstance>(g_sys_gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    if (!create || create(&ci, nullptr, &inst) != VK_SUCCESS) return false;
    auto devs = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(g_sys_gipa(inst, "vkEnumeratePhysicalDevices"));
    auto feats = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures>(g_sys_gipa(inst, "vkGetPhysicalDeviceFeatures"));
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(g_sys_gipa(inst, "vkDestroyInstance"));
    bool lacks = false;
    uint32_t n = 1;
    VkPhysicalDevice dev = VK_NULL_HANDLE;
    if (devs && feats && devs(inst, &n, &dev) >= 0 && n > 0) {
        VkPhysicalDeviceFeatures f{};
        feats(dev, &f);
        lacks = !f.textureCompressionBC;
    }
    if (destroy) destroy(inst, nullptr);
    return lacks;
}
#endif

static void selectVulkanDriver(const char* tempDir) {
    g_vk_gipa = nullptr;
    std::snprintf(g_vk_summary, sizeof(g_vk_summary), "Vulkan driver: System (default)");
#ifdef DMC5_ADRENOTOOLS
    const char* turboEnv = std::getenv("DMC5_ADRENO_TURBO");
    if (turboEnv && std::atoi(turboEnv) != 0) {
        adrenotools_set_turbo(true);
        __android_log_print(ANDROID_LOG_INFO, "DMC5Recomp", "Adreno turbo clocks enabled (adrenotools_set_turbo)");
    }
    uint32_t vendorId = 0, sysApiVersion = 0;
    std::string detectedGpu = readKgslModel();
    std::string vkGpu = querySystemVulkanGpu(&vendorId, &sysApiVersion);
    if (detectedGpu.empty()) detectedGpu = vkGpu;
    if (!detectedGpu.empty()) std::snprintf(g_vk_gpu, sizeof(g_vk_gpu), "%s", detectedGpu.c_str());

    Dl_info dli{};
    if (!dladdr(reinterpret_cast<const void*>(&selectVulkanDriver), &dli) || !dli.dli_fname) return;
    std::string hooks(dli.dli_fname);
    auto slash = hooks.rfind('/');
    if (slash == std::string::npos) return;
    hooks.resize(slash + 1);

    std::string drvDir, drvLib;
    const char* extDir = std::getenv("DMC5_VK_DRIVER_DIR");
    const char* extLib = std::getenv("DMC5_VK_DRIVER_LIB");
    const char* extName = std::getenv("DMC5_VK_DRIVER_NAME");
    bool isCustom = (extDir && *extDir && extLib && *extLib);

    if (isCustom) {
        drvDir = extDir;
        drvLib = extLib;
    } else {
        const char* mode = std::getenv("DMC5_VK_DRIVER");
        if (!mode || !*mode) mode = "system";
        if (std::strcmp(mode, "system") == 0) {
            setSummary("Vulkan driver: System (manual, gpu='%s')", detectedGpu.c_str());
            return;
        }
        std::string bundled = hooks + "libvulkan_turnip.so";
        if (access(bundled.c_str(), R_OK) != 0) {
            setSummary("Vulkan driver: System (no bundled Turnip, gpu='%s')", detectedGpu.c_str());
            return;
        }
        if (std::strcmp(mode, "turnip") == 0) {
            drvDir = hooks;
            drvLib = "libvulkan_turnip.so";
        } else {
            if (!isTurnipAutoGpu(detectedGpu, vendorId, sysApiVersion)) {
                setSummary("Vulkan driver: System (auto, gpu='%s')", detectedGpu.c_str());
                return;
            }
            drvDir = hooks;
            drvLib = "libvulkan_turnip.so";
        }
    }

    if (!drvDir.empty() && drvDir.back() != '/') drvDir += '/';
    void* h = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM,
        tempDir && *tempDir ? tempDir : nullptr, hooks.c_str(), drvDir.c_str(), drvLib.c_str(), nullptr, nullptr);
    if (!h && isCustom) {
        std::string fullPath = drvDir + drvLib;
        h = dlopen(fullPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    }
    if (h) {
        void* fn = dlsym(h, "vkGetInstanceProcAddr");
        std::string devName;
        if (fn && probeVulkanDriverHasAdapter(fn, &devName)) {
            std::string devLower;
            for (char c : devName) devLower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            if (!isCustom && devLower.find("turnip") == std::string::npos) {
                dlclose(h);
                setSummary("Vulkan driver: System fallback (Turnip hook fell back to '%s', gpu='%s')",
                    devName.empty() ? drvLib.c_str() : devName.c_str(), detectedGpu.c_str());
                return;
            }
            g_vk_gipa = fn;
            if (isCustom) {
                std::string full = drvDir + drvLib;
                setSummary("Vulkan driver: Custom '%s' (%s, gpu='%s')",
                    (extName && *extName) ? extName : drvLib.c_str(),
                    full.c_str(), detectedGpu.c_str());
            } else {
                setSummary("Vulkan driver: Mesa Turnip ('%s', gpu='%s')",
                    devName.empty() ? drvLib.c_str() : devName.c_str(), detectedGpu.c_str());
            }
        } else {
            dlclose(h);
            setSummary("Vulkan driver: System fallback (0 adapters for %s, gpu='%s')", drvLib.c_str(), detectedGpu.c_str());
        }
    } else {
        setSummary("Vulkan driver: System fallback (adrenotools failed for %s, gpu='%s')", drvLib.c_str(), detectedGpu.c_str());
    }
#else
    (void)tempDir;
    setSummary("Vulkan driver: System (libadrenotools disabled)", "");
#endif
}

extern "C" void dmc5LoadCustomVulkanDriver(const char* tempDir) {
    selectVulkanDriver(tempDir);
#ifdef DMC5_ADRENOTOOLS
    /* Gate on the system driver lacking BC, not on the absence of a custom
     * driver: PanVK on Mali needs the layer too (same subgroup flicker),
     * while Adreno/Turnip reports BC and stays untouched. */
    void* customGipa = g_vk_gipa;
    if (systemLacksBc()) {
        /* systemLacksBc() leaves g_sys_gipa pointing at libvulkan.so; the
         * layer's next-chain must land on the custom driver when there is one. */
        if (customGipa) {
            queryStockParity(); /* before g_sys_gipa leaves the system driver */
            g_sys_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(customGipa);
        }
        /* DMC5 flicker on Mali: the game compacts its draw lists assuming 32-wide subgroups, Mali
         * runs 16. MaliBridge's DMC5 preset is keyed to its Steam app id, which it never learns
         * here (and its tested row is G925 only), so set the same switches directly. */
        setenv("VKBRIDGE_SHARED_BARRIER", "2", 0);
        setenv("VKBRIDGE_SHARED_BARRIER_ONLY", "lockstep", 0);
        setenv("VKBRIDGE_SHARED_BARRIER_LOCKSTEP", "all", 0);
        /* PanVK reports MESA_PANVK, so MaliBridge leaves Arm's SPIR-V fixes off;
         * flicker is gone on the stock driver where they are on, so force the
         * same set here. */
        setenv("VKBRIDGE_SPIRV_FIX", "1", 0);
        setenv("VKBRIDGE_SHL_BARRIER", "1", 0);
        setenv("VKBRIDGE_WG_INIT", "1", 0);
        setenv("VKBRIDGE_WG_ZERO", "1", 0);
        setenv("VKBRIDGE_YCBCR_SWAP", "1", 0);
        /* Experiment: faster BC transcoding for texture-heavy scenes. Set to 0
         * through debug.dmc5recomp.env to compare. */
        setenv("VKBRIDGE_BC_FAST", "1", 0);
        setenv("BCN_TRANSCODE_TO_ASTC", "0", 1);
        /* Decode through a staging buffer: direct image-view writes need STORAGE
         * on sRGB images, which Vulkan does not allow without extra flags. */
        setenv("BCN_COMPUTE_IMAGE_VIEW", "0", 1);
        setenv("BCN_LAYER_LOG_LEVEL", "info,error", 1);
        /* Black-screen check, only with the DXVK overlay on: the layer stamps a watermark on
         * every texture it decodes, so "decode ran" can be told from "present failed". */
        const char* hud = std::getenv("DXVK_HUD");
        if (hud && *hud) setenv("BCN_ADD_WATERMARK", "1", 1);
        /* Arm errata are workarounds for Arm's shader compiler and kernel driver; forced onto
         * PanVK they only cost time. */
        if (g_parity.on) unsetenv("VKBRIDGE_ERRATA");
        g_vk_gipa = reinterpret_cast<void*>(bcnGipa);
        std::strncat(g_vk_summary, " + Mali layer", sizeof(g_vk_summary) - std::strlen(g_vk_summary) - 1);
    }
#endif
}
