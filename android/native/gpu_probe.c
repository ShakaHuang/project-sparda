#include <jni.h>
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <string.h>
JNIEXPORT jstring JNICALL Java_com_shakahuang_dmc5recomp_Launcher_nativeGpuProbe(JNIEnv* env, jclass cls) {
    char out[1024]; int n = 0;
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO,0,"probe",0,0,0,VK_API_VERSION_1_1};
    VkInstanceCreateInfo ci = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,0,0,&app,0,0,0,0};
    VkInstance inst = VK_NULL_HANDLE;
    if (vkCreateInstance(&ci,0,&inst) != VK_SUCCESS) return (*env)->NewStringUTF(env,"[X] vkCreateInstance failed");
    uint32_t cnt = 0; vkEnumeratePhysicalDevices(inst,&cnt,0);
    if (!cnt) { vkDestroyInstance(inst,0); return (*env)->NewStringUTF(env,"[X] no Vulkan device"); }
    VkPhysicalDevice devs[4]; if (cnt>4) cnt=4;
    vkEnumeratePhysicalDevices(inst,&cnt,devs);
    VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(devs[0],&pr);
    VkPhysicalDeviceFeatures ft; vkGetPhysicalDeviceFeatures(devs[0],&ft);
    VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(devs[0],VK_FORMAT_BC7_UNORM_BLOCK,&fp);
    int bc = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)!=0;
    uint32_t qn=0; vkGetPhysicalDeviceQueueFamilyProperties(devs[0],&qn,0);
    VkQueueFamilyProperties q[8]; if(qn>8)qn=8; vkGetPhysicalDeviceQueueFamilyProperties(devs[0],&qn,q);
    int gfx=0; for(uint32_t i=0;i<qn;i++) if(q[i].queueFlags&VK_QUEUE_GRAPHICS_BIT) gfx=1;
    n += snprintf(out+n,sizeof(out)-n,"%s\nVulkan %u.%u.%u  driver %u\n[%s] BC7 sampled (BCn layer %s)\n[%s] textureCompressionBC\n[%s] geometryShader  [%s] tessellation\n[%s] graphics queue\nmaxImage %u  maxAniso %.0f",
        pr.deviceName, VK_VERSION_MAJOR(pr.apiVersion),VK_VERSION_MINOR(pr.apiVersion),VK_VERSION_PATCH(pr.apiVersion), pr.driverVersion,
        bc?"OK":"--", bc?"not needed":"REQUIRED", ft.textureCompressionBC?"OK":"X",
        ft.geometryShader?"OK":"X", ft.tessellationShader?"OK":"X", gfx?"OK":"X",
        pr.limits.maxImageDimension2D, pr.limits.maxSamplerAnisotropy);
    vkDestroyInstance(inst,0);
    return (*env)->NewStringUTF(env,out);
}
