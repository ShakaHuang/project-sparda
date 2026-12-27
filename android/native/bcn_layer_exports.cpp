// Android loader entry points for leegao/bcn_layer (MIT), so it can be enabled from the APK's lib dir.
#include <cstring>
#include <vulkan/vulkan.h>

extern "C" PFN_vkVoidFunction VKAPI_CALL BCnLayer_GetInstanceProcAddr(VkInstance, const char*);
extern "C" PFN_vkVoidFunction VKAPI_CALL BCnLayer_GetDeviceProcAddr(VkDevice, const char*);

#define EXPORT extern "C" __attribute__((visibility("default")))
static const char* kName = "VK_LAYER_BCN_BCnLayer";

static VkResult layerProps(uint32_t* count, VkLayerProperties* props) {
    if (!props) { *count = 1; return VK_SUCCESS; }
    if (*count < 1) return VK_INCOMPLETE;
    std::memset(props, 0, sizeof(*props));
    std::strcpy(props->layerName, kName);
    props->specVersion = VK_API_VERSION_1_3;
    props->implementationVersion = 1;
    std::strcpy(props->description, "BCn decompression");
    *count = 1;
    return VK_SUCCESS;
}
static VkResult noExtensions(const char* layer, uint32_t* count) {
    if (!layer || std::strcmp(layer, kName)) return VK_ERROR_LAYER_NOT_PRESENT;
    *count = 0;
    return VK_SUCCESS;
}
EXPORT VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t* c, VkLayerProperties* p) { return layerProps(c, p); }
EXPORT VkResult VKAPI_CALL vkEnumerateDeviceLayerProperties(VkPhysicalDevice, uint32_t* c, VkLayerProperties* p) { return layerProps(c, p); }
EXPORT VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char* l, uint32_t* c, VkExtensionProperties*) { return noExtensions(l, c); }
EXPORT VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(VkPhysicalDevice, const char* l, uint32_t* c, VkExtensionProperties*) { return noExtensions(l, c); }
EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i, const char* n) { return BCnLayer_GetInstanceProcAddr(i, n); }
EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice d, const char* n) { return BCnLayer_GetDeviceProcAddr(d, n); }
