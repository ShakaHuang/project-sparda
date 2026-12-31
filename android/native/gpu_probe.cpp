#include <jni.h>
#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" void dmc5LoadCustomVulkanDriver(const char* tempDir);
extern "C" void* dmc5GetVulkanInstanceProcAddr(void);
extern "C" const char* dmc5GetVulkanDriverSummary(void);
static void setEnv(JNIEnv* e, const char* k, jstring v) {
    if (!v) { unsetenv(k); return; }
    const char* s = e->GetStringUTFChars(v, nullptr);
    if (s && *s) setenv(k, s, 1); else unsetenv(k);
    if (s) e->ReleaseStringUTFChars(v, s);
}
extern "C" JNIEXPORT jstring JNICALL
Java_com_shakahuang_dmc5recomp_Launcher_nativeGpuProbe(JNIEnv* env, jclass, jstring mode, jstring dir, jstring lib, jstring name, jstring tmp) {
    setEnv(env, "DMC5_VK_DRIVER", mode);
    setEnv(env, "DMC5_VK_DRIVER_DIR", dir);
    setEnv(env, "DMC5_VK_DRIVER_LIB", lib);
    setEnv(env, "DMC5_VK_DRIVER_NAME", name);
    const char* tmpS = tmp ? env->GetStringUTFChars(tmp, nullptr) : nullptr;
    dmc5LoadCustomVulkanDriver(tmpS ? tmpS : "");
    if (tmpS) env->ReleaseStringUTFChars(tmp, tmpS);
    auto gipa = (PFN_vkGetInstanceProcAddr)dmc5GetVulkanInstanceProcAddr();
    if (!gipa) gipa = vkGetInstanceProcAddr;
    char out[1200]; int n = snprintf(out, sizeof(out), "%s\n", dmc5GetVulkanDriverSummary());
    auto create = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO,0,"probe",0,0,0,VK_API_VERSION_1_1};
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,0,0,&app,0,0,0,0};
    VkInstance inst = VK_NULL_HANDLE;
    if (!create || create(&ci,0,&inst) != VK_SUCCESS)
        { snprintf(out+n,sizeof(out)-n,"[X] vkCreateInstance failed"); return env->NewStringUTF(out); }
    auto enumDevs = (PFN_vkEnumeratePhysicalDevices)gipa(inst,"vkEnumeratePhysicalDevices");
    auto getProps = (PFN_vkGetPhysicalDeviceProperties)gipa(inst,"vkGetPhysicalDeviceProperties");
    auto getFeats = (PFN_vkGetPhysicalDeviceFeatures)gipa(inst,"vkGetPhysicalDeviceFeatures");
    auto getFmt   = (PFN_vkGetPhysicalDeviceFormatProperties)gipa(inst,"vkGetPhysicalDeviceFormatProperties");
    auto getQ     = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(inst,"vkGetPhysicalDeviceQueueFamilyProperties");
    auto destroy  = (PFN_vkDestroyInstance)gipa(inst,"vkDestroyInstance");
    uint32_t cnt = 1; VkPhysicalDevice dev = VK_NULL_HANDLE;
    if (!enumDevs || enumDevs(inst,&cnt,&dev) < 0 || !cnt || !dev)
        { snprintf(out+n,sizeof(out)-n,"[X] no Vulkan device"); if(destroy)destroy(inst,0); return env->NewStringUTF(out); }
    VkPhysicalDeviceProperties pr{}; getProps(dev,&pr);
    VkPhysicalDeviceFeatures ft{}; getFeats(dev,&ft);
    VkFormatProperties fp{}; getFmt(dev,VK_FORMAT_BC7_UNORM_BLOCK,&fp);
    int bc = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)!=0;
    uint32_t qn=0; getQ(dev,&qn,0); VkQueueFamilyProperties q[8]; if(qn>8)qn=8; getQ(dev,&qn,q);
    int gfx=0; for(uint32_t i=0;i<qn;i++) if(q[i].queueFlags&VK_QUEUE_GRAPHICS_BIT) gfx=1;
    snprintf(out+n,sizeof(out)-n,
        "%s\nVulkan %u.%u.%u  driver %u\n[%s] BC7 sampled\n[%s] textureCompressionBC\n[%s] geometryShader  [%s] tessellation\n[%s] graphics queue\nmaxImage %u  maxAniso %.0f",
        pr.deviceName, VK_VERSION_MAJOR(pr.apiVersion),VK_VERSION_MINOR(pr.apiVersion),VK_VERSION_PATCH(pr.apiVersion), pr.driverVersion,
        bc?"OK":"X", ft.textureCompressionBC?"OK":"X", ft.geometryShader?"OK":"X",
        ft.tessellationShader?"OK":"X", gfx?"OK":"X",
        pr.limits.maxImageDimension2D, pr.limits.maxSamplerAnisotropy);
    if (destroy) destroy(inst,0);
    return env->NewStringUTF(out);
}

extern "C" const char* dmc5QuerySystemGpuName(void);
extern "C" JNIEXPORT jstring JNICALL
Java_com_shakahuang_dmc5recomp_Launcher_nativeGpuName(JNIEnv* env, jclass) {
    const char* n = dmc5QuerySystemGpuName();
    return env->NewStringUTF(n ? n : "");
}
