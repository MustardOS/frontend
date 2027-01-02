#define VK_NO_PROTOTYPES
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <time.h>

#include <common/base/function_pointer.h>
#include <common/platform/display.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include "colour.h"
#include "filters/filters.h"
#include "hw_render.h"
#include "vulkan.h"
#include "../core/libretro_vulkan.h"
#include "../core/muxretro.h"
#include "../settings/settings.h"

#undef LOG_INFO
#undef LOG_WARN
#undef LOG_ERROR
#define LOG_INFO(m, ...)                                                                                               \
    do {                                                                                                               \
        fprintf(stderr, __VA_ARGS__);                                                                                  \
        fputc('\n', stderr);                                                                                           \
    } while (0)
#define LOG_WARN(m, ...)                                                                                               \
    do {                                                                                                               \
        fprintf(stderr, "WARN: " __VA_ARGS__);                                                                         \
        fputc('\n', stderr);                                                                                           \
    } while (0)
#define LOG_ERROR(m, ...)                                                                                              \
    do {                                                                                                               \
        fprintf(stderr, "ERR: " __VA_ARGS__);                                                                          \
        fputc('\n', stderr);                                                                                           \
    } while (0)

#define MU_DRM_IOCTL_SET_MASTER  _IO('d', 0x1e)
#define MU_DRM_IOCTL_DROP_MASTER _IO('d', 0x1f)

#define VK_SYNC_COUNT       2u
#define VK_ACQUIRE_LIMIT_NS 200000000ULL

typedef struct {
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquire_sem;
    VkSemaphore present_sem;
    VkBuffer buf;
    VkDeviceMemory mem;
    void *mapped;
    size_t capacity;
    int coherent;
    int has_frame;
    unsigned w;
    unsigned h;
    unsigned bpp;
    size_t row_bytes;
    Uint32 sdl_fmt;
} vk_slot_t;

static struct {
    void *lib;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkGetDeviceProcAddr gdpa;
    PFN_vkEnumerateInstanceVersion enum_inst_ver;
    PFN_vkEnumerateInstanceExtensionProperties enum_inst_ext;
    PFN_vkCreateInstance create_instance;

    PFN_vkDestroyInstance destroy_instance;
    PFN_vkEnumeratePhysicalDevices enum_pd;
    PFN_vkGetPhysicalDeviceProperties get_pd_props;
    PFN_vkGetPhysicalDeviceMemoryProperties get_pd_mem;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties get_pd_qf;
    PFN_vkGetPhysicalDeviceFormatProperties get_pd_fmt;
    PFN_vkCreateDevice create_device;

    /* Surface / VK_KHR_display (optional, direct mode) */
    PFN_vkDestroySurfaceKHR destroy_surface;
    PFN_vkGetPhysicalDeviceDisplayPropertiesKHR get_disp_props;
    PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR get_plane_props;
    PFN_vkGetDisplayPlaneSupportedDisplaysKHR get_plane_displays;
    PFN_vkGetDisplayModePropertiesKHR get_mode_props;
    PFN_vkCreateDisplayPlaneSurfaceKHR create_disp_surface;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR get_surf_support;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR get_surf_caps;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR get_surf_formats;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR get_surf_modes;

    /* Device */
    PFN_vkDestroyDevice destroy_device;
    PFN_vkGetDeviceQueue get_device_queue;
    PFN_vkDeviceWaitIdle device_wait_idle;
    PFN_vkCreateCommandPool create_cmd_pool;
    PFN_vkDestroyCommandPool destroy_cmd_pool;
    PFN_vkAllocateCommandBuffers alloc_cmd_bufs;
    PFN_vkResetCommandBuffer reset_cmd_buf;
    PFN_vkBeginCommandBuffer begin_cmd_buf;
    PFN_vkEndCommandBuffer end_cmd_buf;
    PFN_vkQueueSubmit queue_submit;
    PFN_vkCreateFence create_fence;
    PFN_vkDestroyFence destroy_fence;
    PFN_vkWaitForFences wait_fences;
    PFN_vkResetFences reset_fences;
    PFN_vkGetFenceStatus get_fence_status;
    PFN_vkCreateSemaphore create_sem;
    PFN_vkDestroySemaphore destroy_sem;
    PFN_vkCreateBuffer create_buffer;
    PFN_vkDestroyBuffer destroy_buffer;
    PFN_vkGetBufferMemoryRequirements get_buf_mem_req;
    PFN_vkAllocateMemory alloc_mem;
    PFN_vkFreeMemory free_mem;
    PFN_vkBindBufferMemory bind_buf_mem;
    PFN_vkMapMemory map_mem;
    PFN_vkUnmapMemory unmap_mem;
    PFN_vkInvalidateMappedMemoryRanges invalidate_mem;
    PFN_vkCreateImage create_image;
    PFN_vkDestroyImage destroy_image;
    PFN_vkGetImageMemoryRequirements get_img_mem_req;
    PFN_vkBindImageMemory bind_img_mem;
    PFN_vkCmdCopyBufferToImage cmd_copy_buf_to_img;
    PFN_vkCmdCopyImageToBuffer cmd_copy_img_to_buf;
    PFN_vkCmdBlitImage cmd_blit_img;
    PFN_vkCmdClearColorImage cmd_clear_color;
    PFN_vkCmdPipelineBarrier cmd_barrier;

    /* Swapchain (optional, direct mode) */
    PFN_vkCreateSwapchainKHR create_swapchain;
    PFN_vkDestroySwapchainKHR destroy_swapchain;
    PFN_vkGetSwapchainImagesKHR get_swapchain_imgs;
    PFN_vkAcquireNextImageKHR acquire_next_img;
    PFN_vkQueuePresentKHR queue_present;
} vk;

static int vk_active = 0;
static int vk_ready = 0;
static int vk_direct = 0;
static int vk_mixed = 0;
static int straight_waiting = 0;
static int copy_stale = 0;
static unsigned last_w = 0;
static unsigned last_h = 0;
static int drm_master_dropped = 0;
static int saved_sdl_rot_valid = 0;
static char saved_sdl_rot[16] = "";

static int core_owns_instance = 0;
static int core_owns_device = 0;
static int neg_destroy_called = 0;

static retro_hw_context_reset_t core_context_reset = NULL;
static retro_hw_context_reset_t core_context_destroy = NULL;
static const struct retro_hw_render_context_negotiation_interface_vulkan *neg_iface = NULL;

static VkInstance vk_inst = VK_NULL_HANDLE;
static VkPhysicalDevice vk_gpu = VK_NULL_HANDLE;
static VkDevice vk_dev = VK_NULL_HANDLE;
static VkQueue vk_queue = VK_NULL_HANDLE;
static uint32_t vk_queue_family = 0;
static VkPhysicalDeviceProperties vk_gpu_props;
static VkPhysicalDeviceMemoryProperties vk_mem_props;
static VkCommandPool vk_cmd_pool = VK_NULL_HANDLE;

static VkSurfaceKHR vk_surface = VK_NULL_HANDLE;
static VkSwapchainKHR vk_swapchain = VK_NULL_HANDLE;
static VkImage *swap_images = NULL;
static uint32_t swap_image_count = 0;
static VkFormat swap_format = VK_FORMAT_UNDEFINED;
static VkExtent2D swap_extent = {0, 0};
static int swap_can_transfer_dst = 0;
static VkBuffer ui_buf = VK_NULL_HANDLE;
static VkDeviceMemory ui_buf_mem = VK_NULL_HANDLE;
static void *ui_buf_mapped = NULL;
static size_t ui_buf_cap = 0;
static VkImage ui_img = VK_NULL_HANDLE;
static VkDeviceMemory ui_img_mem = VK_NULL_HANDLE;
static unsigned ui_img_w = 0;
static unsigned ui_img_h = 0;

static pthread_mutex_t queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct retro_hw_render_interface_vulkan vk_iface;
static char backend_desc[128] = "";

static vk_slot_t slots[VK_SYNC_COUNT];
static uint32_t sync_idx = 0;
static uint32_t display_slot = 0;
static int driver_state = -1;
static int mixed_present = 0;

static int pending_has_image = 0;
static VkImage pending_image = VK_NULL_HANDLE;
static VkFormat pending_format = VK_FORMAT_UNDEFINED;
static VkImageLayout pending_layout = VK_IMAGE_LAYOUT_UNDEFINED;
static VkImageAspectFlags pending_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
static uint32_t pending_mip = 0;
static uint32_t pending_layer = 0;
static uint32_t pending_src_qf = VK_QUEUE_FAMILY_IGNORED;
static int pending_sems_fresh = 0;

static VkSemaphore *pending_sems = NULL;
static uint32_t pending_sem_count = 0;
static uint32_t pending_sem_cap = 0;
static VkPipelineStageFlags *wait_stages = NULL;
static uint32_t wait_stage_cap = 0;

static VkCommandBuffer *pending_cmds = NULL;
static uint32_t pending_cmd_count = 0;
static uint32_t pending_cmd_cap = 0;
static VkCommandBuffer *submit_cmds = NULL;
static uint32_t submit_cmd_cap = 0;

static VkSemaphore pending_signal_sem = VK_NULL_HANDLE;

static SDL_Texture *fb_tex = NULL;
static SDL_Renderer *fb_renderer = NULL;
static unsigned fb_w = 0;
static unsigned fb_h = 0;
static Uint32 fb_fmt = 0;

static int logged_first_frame = 0;
static int logged_no_image = 0;
static int logged_bad_format = 0;

static unsigned timing_interval = 0;
static uint64_t timing_frames = 0;
static double timing_submit_ms = 0.0;
static double timing_acq_ms = 0.0;
static double timing_pres_ms = 0.0;
static double timing_wait_ms = 0.0;
static double timing_inv_ms = 0.0;
static double timing_upd_ms = 0.0;
static double timing_drw_ms = 0.0;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double) ts.tv_sec * 1000.0 + (double) ts.tv_nsec / 1000000.0;
}

static int get_sdl_drm_fd(void) {
    SDL_Window *win = display_get_window();
    if (!win) return -1;
#if MU_SDL_MAJOR == 3
    const SDL_PropertiesID props = SDL_GetWindowProperties(win);
    if (!props) return -1;
    return (int) SDL_GetNumberProperty(props, SDL_PROP_WINDOW_KMSDRM_DRM_FD_NUMBER, -1);
#else
    return -1;
#endif
}

static int is_kmsdrm(void) {
    const char *drv = SDL_GetCurrentVideoDriver();
    return drv && strcasecmp(drv, "kmsdrm") == 0;
}

static int drm_drop_master(void) {
    if (drm_master_dropped || !is_kmsdrm()) return 1;
    const int fd = get_sdl_drm_fd();
    if (fd < 0) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] KMSDRM active but no DRM fd from SDL");
        return 0;
    }
    if (ioctl(fd, MU_DRM_IOCTL_DROP_MASTER, 0) != 0) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] DRM_IOCTL_DROP_MASTER(fd=%d) failed: %s", fd, strerror(errno));
        return 0;
    }
    drm_master_dropped = 1;
    LOG_INFO(mux_module, "[Pickles-Vulkan] SDL gave up DRM master (fd=%d)", fd);
    return 1;
}

static void drm_set_master(void) {
    if (!drm_master_dropped) return;
    const int fd = get_sdl_drm_fd();
    if (fd < 0) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] cannot restore DRM master: no DRM fd");
        drm_master_dropped = 0;
        return;
    }
    if (ioctl(fd, MU_DRM_IOCTL_SET_MASTER, 0) != 0) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] DRM_IOCTL_SET_MASTER(fd=%d) failed: %s", fd, strerror(errno));
    } else {
        LOG_INFO(mux_module, "[Pickles-Vulkan] SDL got DRM master back (fd=%d)", fd);
    }
    drm_master_dropped = 0;
}

static void apply_muos_rotate_env(void) {
    if (saved_sdl_rot_valid) return;
    const char *cur = getenv("SDL_ROTATION");
    snprintf(saved_sdl_rot, sizeof(saved_sdl_rot), "%s", cur ? cur : "");
    saved_sdl_rot_valid = 1;

    const char *ov = getenv("MUXRETRO_VULKAN_ROTATE");
    if (ov && *ov) {
        setenv("SDL_ROTATION", ov, 1);
        LOG_INFO(mux_module, "[Pickles-Vulkan] SDL_ROTATION=%s (from MUXRETRO_VULKAN_ROTATE)", ov);
    }
}

static void restore_muos_rotate_env(void) {
    if (!saved_sdl_rot_valid) return;
    if (saved_sdl_rot[0]) {
        setenv("SDL_ROTATION", saved_sdl_rot, 1);
    } else {
        unsetenv("SDL_ROTATION");
    }
    saved_sdl_rot_valid = 0;
}

static int load_loader(void) {
    if (vk.lib && vk.gipa) return 1;

    vk.lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!vk.lib) vk.lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!vk.lib) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] no Vulkan loader: %s", dlerror());
        return 0;
    }

    void *sym = dlsym(vk.lib, "vkGetInstanceProcAddr");
    if (!sym) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] libvulkan missing vkGetInstanceProcAddr");
        dlclose(vk.lib);
        vk.lib = NULL;
        return 0;
    }

    MUOS_FUNCTION_ASSIGN(vk.gipa, sym);
    vk.enum_inst_ver = (PFN_vkEnumerateInstanceVersion) vk.gipa(VK_NULL_HANDLE, "vkEnumerateInstanceVersion");
    vk.enum_inst_ext =
        (PFN_vkEnumerateInstanceExtensionProperties) vk.gipa(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
    vk.create_instance = (PFN_vkCreateInstance) vk.gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!vk.create_instance) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] missing vkCreateInstance");
        dlclose(vk.lib);
        vk.lib = NULL;
        vk.gipa = NULL;
        return 0;
    }
    return 1;
}

static int has_inst_ext(const char *name) {
    if (!vk.enum_inst_ext) return 0;
    uint32_t count = 0;
    if (vk.enum_inst_ext(NULL, &count, NULL) != VK_SUCCESS || count == 0) return 0;
    VkExtensionProperties *exts = calloc(count, sizeof(*exts));
    if (!exts) return 0;
    int found = 0;
    if (vk.enum_inst_ext(NULL, &count, exts) == VK_SUCCESS) {
        for (uint32_t i = 0; i < count; i++) {
            if (strcmp(exts[i].extensionName, name) == 0) {
                found = 1;
                break;
            }
        }
    }
    free(exts);
    return found;
}

static int load_instance_procs(VkInstance inst) {
    vk.destroy_instance = (PFN_vkDestroyInstance) vk.gipa(inst, "vkDestroyInstance");
    vk.enum_pd = (PFN_vkEnumeratePhysicalDevices) vk.gipa(inst, "vkEnumeratePhysicalDevices");
    vk.get_pd_props = (PFN_vkGetPhysicalDeviceProperties) vk.gipa(inst, "vkGetPhysicalDeviceProperties");
    vk.get_pd_mem = (PFN_vkGetPhysicalDeviceMemoryProperties) vk.gipa(inst, "vkGetPhysicalDeviceMemoryProperties");
    vk.get_pd_qf =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties) vk.gipa(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    vk.get_pd_fmt = (PFN_vkGetPhysicalDeviceFormatProperties) vk.gipa(inst, "vkGetPhysicalDeviceFormatProperties");
    vk.create_device = (PFN_vkCreateDevice) vk.gipa(inst, "vkCreateDevice");
    vk.gdpa = (PFN_vkGetDeviceProcAddr) vk.gipa(inst, "vkGetDeviceProcAddr");

    vk.destroy_surface = (PFN_vkDestroySurfaceKHR) vk.gipa(inst, "vkDestroySurfaceKHR");
    vk.get_disp_props =
        (PFN_vkGetPhysicalDeviceDisplayPropertiesKHR) vk.gipa(inst, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    vk.get_plane_props = (PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR) vk.gipa(
        inst, "vkGetPhysicalDeviceDisplayPlanePropertiesKHR"
    );
    vk.get_plane_displays =
        (PFN_vkGetDisplayPlaneSupportedDisplaysKHR) vk.gipa(inst, "vkGetDisplayPlaneSupportedDisplaysKHR");
    vk.get_mode_props = (PFN_vkGetDisplayModePropertiesKHR) vk.gipa(inst, "vkGetDisplayModePropertiesKHR");
    vk.create_disp_surface = (PFN_vkCreateDisplayPlaneSurfaceKHR) vk.gipa(inst, "vkCreateDisplayPlaneSurfaceKHR");
    vk.get_surf_support =
        (PFN_vkGetPhysicalDeviceSurfaceSupportKHR) vk.gipa(inst, "vkGetPhysicalDeviceSurfaceSupportKHR");
    vk.get_surf_caps =
        (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR) vk.gipa(inst, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    vk.get_surf_formats =
        (PFN_vkGetPhysicalDeviceSurfaceFormatsKHR) vk.gipa(inst, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    vk.get_surf_modes =
        (PFN_vkGetPhysicalDeviceSurfacePresentModesKHR) vk.gipa(inst, "vkGetPhysicalDeviceSurfacePresentModesKHR");

    return vk.destroy_instance && vk.enum_pd && vk.get_pd_props && vk.get_pd_mem && vk.get_pd_qf && vk.create_device
           && vk.gdpa;
}

static int load_device_procs(VkDevice dev, int want_swapchain) {
#define LOAD_DEV(field, name)                                                                                          \
    do {                                                                                                               \
        vk.field = (PFN_##name) vk.gdpa(dev, #name);                                                                   \
        if (!vk.field) {                                                                                               \
            LOG_ERROR(mux_module, "[Pickles-Vulkan] missing %s", #name);                                               \
            return 0;                                                                                                  \
        }                                                                                                              \
    } while (0)

    LOAD_DEV(destroy_device, vkDestroyDevice);
    LOAD_DEV(get_device_queue, vkGetDeviceQueue);
    LOAD_DEV(device_wait_idle, vkDeviceWaitIdle);
    LOAD_DEV(create_cmd_pool, vkCreateCommandPool);
    LOAD_DEV(destroy_cmd_pool, vkDestroyCommandPool);
    LOAD_DEV(alloc_cmd_bufs, vkAllocateCommandBuffers);
    LOAD_DEV(reset_cmd_buf, vkResetCommandBuffer);
    LOAD_DEV(begin_cmd_buf, vkBeginCommandBuffer);
    LOAD_DEV(end_cmd_buf, vkEndCommandBuffer);
    LOAD_DEV(queue_submit, vkQueueSubmit);
    LOAD_DEV(create_fence, vkCreateFence);
    LOAD_DEV(destroy_fence, vkDestroyFence);
    LOAD_DEV(wait_fences, vkWaitForFences);
    LOAD_DEV(reset_fences, vkResetFences);
    LOAD_DEV(get_fence_status, vkGetFenceStatus);
    LOAD_DEV(create_sem, vkCreateSemaphore);
    LOAD_DEV(destroy_sem, vkDestroySemaphore);
    LOAD_DEV(create_buffer, vkCreateBuffer);
    LOAD_DEV(destroy_buffer, vkDestroyBuffer);
    LOAD_DEV(get_buf_mem_req, vkGetBufferMemoryRequirements);
    LOAD_DEV(alloc_mem, vkAllocateMemory);
    LOAD_DEV(free_mem, vkFreeMemory);
    LOAD_DEV(bind_buf_mem, vkBindBufferMemory);
    LOAD_DEV(map_mem, vkMapMemory);
    LOAD_DEV(unmap_mem, vkUnmapMemory);
    LOAD_DEV(invalidate_mem, vkInvalidateMappedMemoryRanges);
    LOAD_DEV(create_image, vkCreateImage);
    LOAD_DEV(destroy_image, vkDestroyImage);
    LOAD_DEV(get_img_mem_req, vkGetImageMemoryRequirements);
    LOAD_DEV(bind_img_mem, vkBindImageMemory);
    LOAD_DEV(cmd_copy_buf_to_img, vkCmdCopyBufferToImage);
    LOAD_DEV(cmd_copy_img_to_buf, vkCmdCopyImageToBuffer);
    LOAD_DEV(cmd_blit_img, vkCmdBlitImage);
    LOAD_DEV(cmd_clear_color, vkCmdClearColorImage);
    LOAD_DEV(cmd_barrier, vkCmdPipelineBarrier);

    if (want_swapchain) {
        vk.create_swapchain = (PFN_vkCreateSwapchainKHR) vk.gdpa(dev, "vkCreateSwapchainKHR");
        vk.destroy_swapchain = (PFN_vkDestroySwapchainKHR) vk.gdpa(dev, "vkDestroySwapchainKHR");
        vk.get_swapchain_imgs = (PFN_vkGetSwapchainImagesKHR) vk.gdpa(dev, "vkGetSwapchainImagesKHR");
        vk.acquire_next_img = (PFN_vkAcquireNextImageKHR) vk.gdpa(dev, "vkAcquireNextImageKHR");
        vk.queue_present = (PFN_vkQueuePresentKHR) vk.gdpa(dev, "vkQueuePresentKHR");
    }

#undef LOAD_DEV
    return 1;
}

static int device_score(VkPhysicalDeviceType type) {
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
            return 4;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
            return 3;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
            return 2;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:
            return 1;
        default:
            return 0;
    }
}

static int pick_physical_device(VkInstance inst, VkPhysicalDevice *out_gpu, uint32_t *out_qf) {
    uint32_t count = 0;
    if (vk.enum_pd(inst, &count, NULL) != VK_SUCCESS || count == 0) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] vkEnumeratePhysicalDevices found no GPU");
        return 0;
    }

    VkPhysicalDevice *pds = calloc(count, sizeof(*pds));
    if (!pds) return 0;
    if (vk.enum_pd(inst, &count, pds) != VK_SUCCESS) {
        free(pds);
        return 0;
    }

    int best_score = -1;
    int found = 0;
    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties props;
        vk.get_pd_props(pds[i], &props);

        uint32_t qf_count = 0;
        vk.get_pd_qf(pds[i], &qf_count, NULL);
        if (qf_count == 0) continue;

        VkQueueFamilyProperties *qfs = calloc(qf_count, sizeof(*qfs));
        if (!qfs) continue;
        vk.get_pd_qf(pds[i], &qf_count, qfs);

        int picked_qf = -1;
        for (uint32_t q = 0; q < qf_count; q++) {
            if ((qfs[q].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT))
                == (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
                picked_qf = (int) q;
                break;
            }
        }
        if (picked_qf < 0) {
            for (uint32_t q = 0; q < qf_count; q++) {
                if (qfs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                    picked_qf = (int) q;
                    break;
                }
            }
        }
        free(qfs);

        LOG_INFO(
            mux_module, "[Pickles-Vulkan] GPU %u: %s (Vulkan %u.%u.%u, driver 0x%x, qf=%d)", i, props.deviceName,
            VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
            VK_API_VERSION_PATCH(props.apiVersion), props.driverVersion, picked_qf
        );

        if (picked_qf < 0) continue;
        const int score = device_score(props.deviceType);
        if (score > best_score) {
            best_score = score;
            *out_gpu = pds[i];
            *out_qf = (uint32_t) picked_qf;
            found = 1;
        }
    }

    free(pds);
    return found;
}

static uint32_t pick_memory_type(uint32_t type_bits) {
    const VkMemoryPropertyFlags combos[] = {
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
    };
    for (size_t c = 0; c < sizeof(combos) / sizeof(combos[0]); c++) {
        for (uint32_t i = 0; i < vk_mem_props.memoryTypeCount; i++) {
            if ((type_bits & (1u << i)) && (vk_mem_props.memoryTypes[i].propertyFlags & combos[c]) == combos[c]) {
                return i;
            }
        }
    }
    return UINT32_MAX;
}

static int format_to_sdl(VkFormat fmt, unsigned *bpp, Uint32 *sdl_fmt) {
    switch (fmt) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
            *bpp = 4;
            *sdl_fmt = SDL_PIXELFORMAT_ABGR8888;
            return 1;
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB:
            *bpp = 4;
            *sdl_fmt = SDL_PIXELFORMAT_ARGB8888;
            return 1;
        case VK_FORMAT_R5G6B5_UNORM_PACK16:
            *bpp = 2;
            *sdl_fmt = SDL_PIXELFORMAT_RGB565;
            return 1;
        case VK_FORMAT_A1R5G5B5_UNORM_PACK16:
            *bpp = 2;
            *sdl_fmt = SDL_PIXELFORMAT_ARGB1555;
            return 1;
        default:
            return 0;
    }
}

static void free_slot_buffer(vk_slot_t *s) {
    if (s->mapped && s->mem != VK_NULL_HANDLE) {
        vk.unmap_mem(vk_dev, s->mem);
        s->mapped = NULL;
    }
    if (s->buf != VK_NULL_HANDLE) {
        vk.destroy_buffer(vk_dev, s->buf, NULL);
        s->buf = VK_NULL_HANDLE;
    }
    if (s->mem != VK_NULL_HANDLE) {
        vk.free_mem(vk_dev, s->mem, NULL);
        s->mem = VK_NULL_HANDLE;
    }
    s->capacity = 0;
    s->coherent = 0;
}

static int ensure_slot_buffer(vk_slot_t *s, size_t needed) {
    if (s->buf != VK_NULL_HANDLE && s->capacity >= needed) return 1;
    free_slot_buffer(s);

    const VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = needed,
        .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkResult r = vk.create_buffer(vk_dev, &bci, NULL, &s->buf);
    if (r != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] staging buffer (%zu bytes) failed: %d", needed, (int) r);
        return 0;
    }

    VkMemoryRequirements req;
    vk.get_buf_mem_req(vk_dev, s->buf, &req);

    const uint32_t mem_idx = pick_memory_type(req.memoryTypeBits);
    if (mem_idx == UINT32_MAX) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] no host-visible memory type for staging buffer");
        free_slot_buffer(s);
        return 0;
    }

    const VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = mem_idx,
    };
    r = vk.alloc_mem(vk_dev, &mai, NULL, &s->mem);
    if (r != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] staging alloc failed: %d", (int) r);
        free_slot_buffer(s);
        return 0;
    }

    r = vk.bind_buf_mem(vk_dev, s->buf, s->mem, 0);
    if (r != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] vkBindBufferMemory failed: %d", (int) r);
        free_slot_buffer(s);
        return 0;
    }

    r = vk.map_mem(vk_dev, s->mem, 0, VK_WHOLE_SIZE, 0, &s->mapped);
    if (r != VK_SUCCESS || !s->mapped) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] vkMapMemory failed: %d", (int) r);
        free_slot_buffer(s);
        return 0;
    }

    s->coherent = (vk_mem_props.memoryTypes[mem_idx].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    s->capacity = needed;
    LOG_INFO(
        mux_module, "[Pickles-Vulkan] staging %zu bytes mem_idx=%u flags=0x%x coherent=%d", needed, mem_idx,
        (unsigned) vk_mem_props.memoryTypes[mem_idx].propertyFlags, s->coherent
    );
    return 1;
}

static int create_display_surface(void) {
    if (!vk.get_disp_props || !vk.get_plane_props || !vk.get_plane_displays || !vk.get_mode_props
        || !vk.create_disp_surface) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] VK_KHR_display entry points missing");
        return 0;
    }

    uint32_t disp_count = 0;
    if (vk.get_disp_props(vk_gpu, &disp_count, NULL) != VK_SUCCESS || disp_count == 0) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] VK_KHR_display found no displays");
        return 0;
    }
    VkDisplayPropertiesKHR *disps = calloc(disp_count, sizeof(*disps));
    if (!disps) return 0;
    if (vk.get_disp_props(vk_gpu, &disp_count, disps) != VK_SUCCESS) {
        free(disps);
        return 0;
    }

    VkDisplayKHR disp = disps[0].display;
    const char *disp_name = disps[0].displayName ? disps[0].displayName : "(unnamed)";

    uint32_t mode_count = 0;
    if (vk.get_mode_props(vk_gpu, disp, &mode_count, NULL) != VK_SUCCESS || mode_count == 0) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] display %s has no modes", disp_name);
        free(disps);
        return 0;
    }
    VkDisplayModePropertiesKHR *modes = calloc(mode_count, sizeof(*modes));
    if (!modes) {
        free(disps);
        return 0;
    }
    vk.get_mode_props(vk_gpu, disp, &mode_count, modes);

    /* Prefer highest refresh mode with the largest pixel area. */
    uint32_t best = 0;
    for (uint32_t i = 1; i < mode_count; i++) {
        const uint64_t area_i =
            (uint64_t) modes[i].parameters.visibleRegion.width * modes[i].parameters.visibleRegion.height;
        const uint64_t area_b =
            (uint64_t) modes[best].parameters.visibleRegion.width * modes[best].parameters.visibleRegion.height;
        if (area_i > area_b
            || (area_i == area_b && modes[i].parameters.refreshRate > modes[best].parameters.refreshRate)) {
            best = i;
        }
    }
    const VkDisplayModePropertiesKHR chosen_mode = modes[best];
    free(modes);
    free(disps);

    uint32_t plane_count = 0;
    if (vk.get_plane_props(vk_gpu, &plane_count, NULL) != VK_SUCCESS || plane_count == 0) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] no display planes found");
        return 0;
    }
    VkDisplayPlanePropertiesKHR *planes = calloc(plane_count, sizeof(*planes));
    if (!planes) return 0;
    vk.get_plane_props(vk_gpu, &plane_count, planes);

    int chosen_plane = -1;
    uint32_t chosen_stack = 0;
    for (uint32_t p = 0; p < plane_count; p++) {
        uint32_t sd_count = 0;
        if (vk.get_plane_displays(vk_gpu, p, &sd_count, NULL) != VK_SUCCESS || sd_count == 0) continue;
        VkDisplayKHR *sd = calloc(sd_count, sizeof(*sd));
        if (!sd) continue;
        if (vk.get_plane_displays(vk_gpu, p, &sd_count, sd) == VK_SUCCESS) {
            for (uint32_t k = 0; k < sd_count; k++) {
                if (sd[k] == disp) {
                    if (chosen_plane < 0 || planes[p].currentDisplay == disp) {
                        chosen_plane = (int) p;
                        chosen_stack = planes[p].currentStackIndex;
                    }
                    break;
                }
            }
        }
        free(sd);
    }
    free(planes);

    if (chosen_plane < 0) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] no display plane supports %s", disp_name);
        return 0;
    }

    const VkDisplaySurfaceCreateInfoKHR dsci = {
        .sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR,
        .displayMode = chosen_mode.displayMode,
        .planeIndex = (uint32_t) chosen_plane,
        .planeStackIndex = chosen_stack,
        .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .globalAlpha = 1.0f,
        .alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
        .imageExtent = chosen_mode.parameters.visibleRegion,
    };
    const VkResult r = vk.create_disp_surface(vk_inst, &dsci, NULL, &vk_surface);
    if (r != VK_SUCCESS) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] vkCreateDisplayPlaneSurfaceKHR failed: %d", (int) r);
        return 0;
    }

    swap_extent = chosen_mode.parameters.visibleRegion;
    LOG_INFO(
        mux_module, "[Pickles-Vulkan] VK_KHR_display: %s %ux%u @ %.2f Hz plane=%d", disp_name, swap_extent.width,
        swap_extent.height, (double) chosen_mode.parameters.refreshRate / 1000.0, chosen_plane
    );
    return 1;
}

static int create_swapchain_direct(void) {
    if (!vk.create_swapchain || !vk.destroy_swapchain || !vk.get_swapchain_imgs || !vk.acquire_next_img
        || !vk.queue_present || !vk.get_surf_support || !vk.get_surf_caps || !vk.get_surf_formats
        || !vk.get_surf_modes) {
        LOG_WARN(
            mux_module,
            "[Pickles-Vulkan] missing procs: sc=%d dsc=%d gsi=%d acq=%d pres=%d sup=%d caps=%d fmt=%d pm=%d",
            vk.create_swapchain != NULL, vk.destroy_swapchain != NULL, vk.get_swapchain_imgs != NULL,
            vk.acquire_next_img != NULL, vk.queue_present != NULL, vk.get_surf_support != NULL,
            vk.get_surf_caps != NULL, vk.get_surf_formats != NULL, vk.get_surf_modes != NULL
        );
        return 0;
    }

    VkBool32 supported = VK_FALSE;
    if (vk.get_surf_support(vk_gpu, vk_queue_family, vk_surface, &supported) != VK_SUCCESS || !supported) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] queue family %u cannot present to surface", vk_queue_family);
        return 0;
    }

    VkSurfaceCapabilitiesKHR caps;
    if (vk.get_surf_caps(vk_gpu, vk_surface, &caps) != VK_SUCCESS) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed");
        return 0;
    }

    LOG_INFO(
        mux_module, "[Pickles-Vulkan] surface caps: current=%ux%u images=%u..%u usage=0x%x transform=0x%x",
        caps.currentExtent.width, caps.currentExtent.height, caps.minImageCount, caps.maxImageCount,
        (unsigned) caps.supportedUsageFlags, (unsigned) caps.currentTransform
    );

    swap_can_transfer_dst = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0;
    if (!swap_can_transfer_dst) {
        LOG_WARN(
            mux_module, "[Pickles-Vulkan] swapchain lacks TRANSFER_DST_BIT (usage=0x%x), falling back to copy",
            (unsigned) caps.supportedUsageFlags
        );
        return 0;
    }

    if (caps.currentExtent.width != UINT32_MAX && caps.currentExtent.width > 0) {
        swap_extent = caps.currentExtent;
    }

    uint32_t fmt_count = 0;
    vk.get_surf_formats(vk_gpu, vk_surface, &fmt_count, NULL);
    if (fmt_count == 0) return 0;
    VkSurfaceFormatKHR *fmts = calloc(fmt_count, sizeof(*fmts));
    if (!fmts) return 0;
    vk.get_surf_formats(vk_gpu, vk_surface, &fmt_count, fmts);

    VkSurfaceFormatKHR chosen = fmts[0];
    for (uint32_t i = 0; i < fmt_count; i++) {
        if ((fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM || fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM)
            && fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = fmts[i];
            break;
        }
    }
    free(fmts);

    uint32_t mode_count = 0;
    vk.get_surf_modes(vk_gpu, vk_surface, &mode_count, NULL);
    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
    const char *vs_env = getenv("MUXRETRO_VULKAN_VSYNC");
    const int want_imm = vs_env && strcmp(vs_env, "0") == 0;
    if (want_imm && mode_count > 0) {
        VkPresentModeKHR *pms = calloc(mode_count, sizeof(*pms));
        if (pms) {
            vk.get_surf_modes(vk_gpu, vk_surface, &mode_count, pms);
            for (uint32_t i = 0; i < mode_count; i++) {
                if (pms[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) {
                    present_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
                    break;
                }
            }
            free(pms);
        }
    }

    uint32_t img_count = caps.minImageCount < 2u ? 2u : caps.minImageCount;
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) img_count = caps.maxImageCount;

    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & alpha)) {
        for (uint32_t b = 1; b != 0; b <<= 1) {
            if (caps.supportedCompositeAlpha & b) {
                alpha = (VkCompositeAlphaFlagBitsKHR) b;
                break;
            }
        }
    }

    const VkSwapchainCreateInfoKHR sci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = vk_surface,
        .minImageCount = img_count,
        .imageFormat = chosen.format,
        .imageColorSpace = chosen.colorSpace,
        .imageExtent = swap_extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = (caps.supportedTransforms & caps.currentTransform) ? caps.currentTransform
                                                                           : VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .compositeAlpha = alpha,
        .presentMode = present_mode,
        .clipped = VK_TRUE,
    };
    const VkResult r = vk.create_swapchain(vk_dev, &sci, NULL, &vk_swapchain);
    if (r != VK_SUCCESS) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] vkCreateSwapchainKHR failed: %d", (int) r);
        return 0;
    }

    swap_format = chosen.format;
    vk.get_swapchain_imgs(vk_dev, vk_swapchain, &swap_image_count, NULL);
    swap_images = calloc(swap_image_count, sizeof(*swap_images));
    if (!swap_images || vk.get_swapchain_imgs(vk_dev, vk_swapchain, &swap_image_count, swap_images) != VK_SUCCESS) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] vkGetSwapchainImagesKHR failed");
        return 0;
    }

    LOG_INFO(
        mux_module, "[Pickles-Vulkan] swapchain ready: %ux%u fmt=%d images=%u mode=%s", swap_extent.width,
        swap_extent.height, (int) swap_format, swap_image_count,
        present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE" : "FIFO"
    );
    return 1;
}

static VkInstance create_instance_wrapper(void *opaque, const VkInstanceCreateInfo *create_info) {
    (void) opaque;
    VkInstanceCreateInfo info = *create_info;
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    if (info.pApplicationInfo) app = *info.pApplicationInfo;

    uint32_t loader_version = VK_API_VERSION_1_0;
    if (vk.enum_inst_ver) vk.enum_inst_ver(&loader_version);
    if (app.apiVersion < VK_API_VERSION_1_1 && loader_version >= VK_API_VERSION_1_1)
        app.apiVersion = VK_API_VERSION_1_1;
    info.pApplicationInfo = &app;

    VkInstance inst = VK_NULL_HANDLE;
    const VkResult r = vk.create_instance(&info, NULL, &inst);
    if (r != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] vkCreateInstance failed: %d", (int) r);
        return VK_NULL_HANDLE;
    }
    return inst;
}

static VkDevice create_device_wrapper(VkPhysicalDevice gpu, void *opaque, const VkDeviceCreateInfo *create_info) {
    (void) opaque;
    VkDevice dev = VK_NULL_HANDLE;
    const VkResult r = vk.create_device(gpu, create_info, NULL, &dev);
    if (r != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] vkCreateDevice failed: %d", (int) r);
        return VK_NULL_HANDLE;
    }
    return dev;
}

static void cb_set_image(
    void *handle, const struct retro_vulkan_image *image, uint32_t num_semaphores, const VkSemaphore *semaphores,
    uint32_t src_queue_family
) {
    (void) handle;
    if (!image || image->create_info.image == VK_NULL_HANDLE) {
        pending_has_image = 0;
        pending_image = VK_NULL_HANDLE;
        pending_sem_count = 0;
        pending_sems_fresh = 0;
        return;
    }

    pending_has_image = 1;
    pending_image = image->create_info.image;
    pending_format = image->create_info.format;
    pending_layout = image->image_layout;
    pending_aspect = image->create_info.subresourceRange.aspectMask ? image->create_info.subresourceRange.aspectMask
                                                                    : VK_IMAGE_ASPECT_COLOR_BIT;
    pending_mip = image->create_info.subresourceRange.baseMipLevel;
    pending_layer = image->create_info.subresourceRange.baseArrayLayer;
    pending_src_qf = src_queue_family;

    if (num_semaphores > 0 && semaphores) {
        if (num_semaphores > pending_sem_cap) {
            VkSemaphore *tmp = realloc(pending_sems, num_semaphores * sizeof(*tmp));
            if (!tmp) return;
            pending_sems = tmp;
            pending_sem_cap = num_semaphores;
        }
        if (num_semaphores > wait_stage_cap) {
            VkPipelineStageFlags *tmp = realloc(wait_stages, num_semaphores * sizeof(*tmp));
            if (!tmp) return;
            wait_stages = tmp;
            wait_stage_cap = num_semaphores;
        }
        for (uint32_t i = 0; i < num_semaphores; i++) {
            pending_sems[i] = semaphores[i];
            wait_stages[i] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        }
        pending_sem_count = num_semaphores;
        pending_sems_fresh = 1;
    } else {
        pending_sem_count = 0;
        pending_sems_fresh = 0;
    }
}

static uint32_t cb_get_sync_index(void *handle) {
    (void) handle;
    return sync_idx;
}

static uint32_t cb_get_sync_index_mask(void *handle) {
    (void) handle;
    return (1u << VK_SYNC_COUNT) - 1u;
}

static void cb_set_command_buffers(void *handle, uint32_t num_cmd, const VkCommandBuffer *cmd) {
    (void) handle;
    if (num_cmd == 0 || !cmd) return;
    if (pending_cmd_count + num_cmd > pending_cmd_cap) {
        const uint32_t new_cap = pending_cmd_count + num_cmd;
        VkCommandBuffer *tmp = realloc(pending_cmds, new_cap * sizeof(*tmp));
        if (!tmp) return;
        pending_cmds = tmp;
        pending_cmd_cap = new_cap;
    }
    memcpy(&pending_cmds[pending_cmd_count], cmd, num_cmd * sizeof(*cmd));
    pending_cmd_count += num_cmd;
}

static void cb_wait_sync_index(void *handle) {
    (void) handle;
    if (!vk_ready) return;
    pthread_mutex_lock(&queue_mutex);
    const VkResult r = vk.wait_fences(vk_dev, 1, &slots[sync_idx].fence, VK_TRUE, UINT64_MAX);
    pthread_mutex_unlock(&queue_mutex);
    if (r != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] wait_sync_index(%u) failed: %d", sync_idx, (int) r);
    }
}

static void cb_lock_queue(void *handle) {
    (void) handle;
    pthread_mutex_lock(&queue_mutex);
}

static void cb_unlock_queue(void *handle) {
    (void) handle;
    pthread_mutex_unlock(&queue_mutex);
}

static void cb_set_signal_semaphore(void *handle, VkSemaphore semaphore) {
    (void) handle;
    pending_signal_sem = semaphore;
}

static void compute_aspect_rect(unsigned src_w, unsigned src_h, uint32_t dst_w, uint32_t dst_h, VkOffset3D out[2]) {
    const float src_aspect = (src_w > 0 && src_h > 0) ? (float) src_w / (float) src_h : (4.0f / 3.0f);
    const float dst_aspect = (float) dst_w / (float) dst_h;
    int32_t w = (int32_t) dst_w;
    int32_t h = (int32_t) dst_h;
    if (src_aspect > dst_aspect) {
        h = (int32_t) ((float) dst_w / src_aspect);
    } else {
        w = (int32_t) ((float) dst_h * src_aspect);
    }
    const int32_t x = ((int32_t) dst_w - w) / 2;
    const int32_t y = ((int32_t) dst_h - h) / 2;
    out[0] = (VkOffset3D) {x, y, 0};
    out[1] = (VkOffset3D) {x + w, y + h, 1};
}

static int
submit_frame_direct(unsigned width, unsigned height, int is_dropped, const SDL_Rect *source, const SDL_Rect *output) {
    const double t0 = timing_interval ? now_ms() : 0.0;
    const uint32_t cur = sync_idx;
    vk_slot_t *slot = &slots[cur];

    pthread_mutex_lock(&queue_mutex);
    vk.wait_fences(vk_dev, 1, &slot->fence, VK_TRUE, UINT64_MAX);
    vk.reset_fences(vk_dev, 1, &slot->fence);
    vk.reset_cmd_buf(slot->cmd, 0);

    const VkCommandBufferBeginInfo cbbi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vk.begin_cmd_buf(slot->cmd, &cbbi);

    const int use_cmds = pending_cmd_count > 0;
    const int do_wait_sems = !is_dropped && !use_cmds && pending_sems_fresh && pending_sem_count > 0;
    const int can_present = !is_dropped && pending_has_image && pending_image != VK_NULL_HANDLE && width > 0
                            && height > 0 && swap_image_count > 0;

    uint32_t img_idx = 0;
    int acquired = 0;
    int shown = 0;
    const uint64_t acquire_limit = vk_mixed ? VK_ACQUIRE_LIMIT_NS : UINT64_MAX;
    const double ta0 = timing_interval ? now_ms() : 0.0;
    if (can_present) {
        const VkResult ar =
            vk.acquire_next_img(vk_dev, vk_swapchain, acquire_limit, slot->acquire_sem, VK_NULL_HANDLE, &img_idx);
        if (ar == VK_SUCCESS || ar == VK_SUBOPTIMAL_KHR) {
            acquired = 1;
        } else {
            LOG_ERROR(mux_module, "[Pickles-Vulkan] vkAcquireNextImageKHR failed: %d", (int) ar);
        }
    }
    const double ta1 = timing_interval ? now_ms() : 0.0;

    if (acquired) {
        const VkImage dst_img = swap_images[img_idx];
        const int xfer_qf =
            do_wait_sems && pending_src_qf != VK_QUEUE_FAMILY_IGNORED && pending_src_qf != vk_queue_family;
        const int need_transition =
            pending_layout != VK_IMAGE_LAYOUT_GENERAL && pending_layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        const VkImageLayout src_layout =
            pending_layout == VK_IMAGE_LAYOUT_GENERAL ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

        if (!logged_first_frame) {
            logged_first_frame = 1;
            LOG_INFO(
                mux_module, "[Pickles-Vulkan] first direct frame %ux%u (fmt=%d layout=%d) -> swapchain %ux%u (fmt=%d)",
                width, height, (int) pending_format, (int) pending_layout, swap_extent.width, swap_extent.height,
                (int) swap_format
            );
        }

        const VkImageMemoryBarrier dst_to_xfer = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = dst_img,
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
        };
        const VkImageMemoryBarrier src_to_xfer = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout = pending_layout,
            .newLayout = need_transition ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : pending_layout,
            .srcQueueFamilyIndex = xfer_qf ? pending_src_qf : VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = xfer_qf ? vk_queue_family : VK_QUEUE_FAMILY_IGNORED,
            .image = pending_image,
            .subresourceRange = {pending_aspect, pending_mip, 1, pending_layer, 1},
        };
        const VkImageMemoryBarrier pre[2] = {dst_to_xfer, src_to_xfer};
        vk.cmd_barrier(
            slot->cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, pre
        );

        const VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
        const VkImageSubresourceRange clear_range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vk.cmd_clear_color(slot->cmd, dst_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &clear_range);

        const VkImageMemoryBarrier clear_bar = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = dst_img,
            .subresourceRange = clear_range,
        };
        vk.cmd_barrier(
            slot->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
            &clear_bar
        );

        VkOffset3D src_offsets[2] = {{0, 0, 0}, {(int32_t) width, (int32_t) height, 1}};
        VkOffset3D dst_offsets[2];
        if (source && output) {
            src_offsets[0] = (VkOffset3D) {source->x, source->y, 0};
            src_offsets[1] = (VkOffset3D) {source->x + source->w, source->y + source->h, 1};
            dst_offsets[0] = (VkOffset3D) {output->x, output->y, 0};
            dst_offsets[1] = (VkOffset3D) {output->x + output->w, output->y + output->h, 1};
        } else {
            compute_aspect_rect(width, height, swap_extent.width, swap_extent.height, dst_offsets);
        }
        const VkImageBlit region = {
            .srcSubresource = {pending_aspect, pending_mip, pending_layer, 1},
            .srcOffsets = {src_offsets[0], src_offsets[1]},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {dst_offsets[0], dst_offsets[1]},
        };
        const VkFilter filter =
            texture_filter_wants_linear_sample(session_settings.texture_filter) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        vk.cmd_blit_img(
            slot->cmd, pending_image, src_layout, dst_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, filter
        );

        const VkImageMemoryBarrier dst_to_present = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = 0,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = dst_img,
            .subresourceRange = clear_range,
        };
        if (need_transition || xfer_qf) {
            const VkImageMemoryBarrier src_back = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                .oldLayout = src_layout,
                .newLayout = pending_layout,
                .srcQueueFamilyIndex = xfer_qf ? vk_queue_family : VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = xfer_qf ? pending_src_qf : VK_QUEUE_FAMILY_IGNORED,
                .image = pending_image,
                .subresourceRange = {pending_aspect, pending_mip, 1, pending_layer, 1},
            };
            const VkImageMemoryBarrier post[2] = {dst_to_present, src_back};
            vk.cmd_barrier(
                slot->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 2,
                post
            );
        } else {
            vk.cmd_barrier(
                slot->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1,
                &dst_to_present
            );
        }
    }

    vk.end_cmd_buf(slot->cmd);

    const uint32_t total_cmds = pending_cmd_count + 1u;
    if (total_cmds > submit_cmd_cap) {
        VkCommandBuffer *tmp = realloc(submit_cmds, total_cmds * sizeof(*tmp));
        if (!tmp) {
            pthread_mutex_unlock(&queue_mutex);
            return 0;
        }
        submit_cmds = tmp;
        submit_cmd_cap = total_cmds;
    }
    if (pending_cmd_count > 0) memcpy(submit_cmds, pending_cmds, pending_cmd_count * sizeof(*pending_cmds));
    submit_cmds[pending_cmd_count] = slot->cmd;

    const uint32_t extra_wait = acquired ? 1u : 0u;
    const uint32_t wait_count = (do_wait_sems ? pending_sem_count : 0u) + extra_wait;
    VkSemaphore stack_wait[8];
    VkPipelineStageFlags stack_stage[8];
    VkSemaphore *w_sems = stack_wait;
    VkPipelineStageFlags *w_stages = stack_stage;
    if (wait_count > 8) {
        w_sems = malloc(wait_count * sizeof(*w_sems));
        w_stages = malloc(wait_count * sizeof(*w_stages));
    }
    uint32_t wi = 0;
    if (do_wait_sems) {
        for (uint32_t i = 0; i < pending_sem_count; i++) {
            w_sems[wi] = pending_sems[i];
            w_stages[wi] = wait_stages[i];
            wi++;
        }
    }
    if (acquired) {
        w_sems[wi] = slot->acquire_sem;
        w_stages[wi] = VK_PIPELINE_STAGE_TRANSFER_BIT;
        wi++;
    }

    VkSemaphore sigs[2];
    uint32_t sig_count = 0;
    if (pending_signal_sem != VK_NULL_HANDLE) sigs[sig_count++] = pending_signal_sem;
    if (acquired) sigs[sig_count++] = slot->present_sem;

    const VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = wi,
        .pWaitSemaphores = wi ? w_sems : NULL,
        .pWaitDstStageMask = wi ? w_stages : NULL,
        .commandBufferCount = total_cmds,
        .pCommandBuffers = submit_cmds,
        .signalSemaphoreCount = sig_count,
        .pSignalSemaphores = sig_count ? sigs : NULL,
    };
    const VkResult sr = vk.queue_submit(vk_queue, 1, &si, slot->fence);
    if (sr != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] vkQueueSubmit (direct) failed: %d", (int) sr);
    }
    if (w_sems != stack_wait) free(w_sems);
    if (w_stages != stack_stage) free(w_stages);

    pending_cmd_count = 0;
    pending_sems_fresh = 0;
    pending_signal_sem = VK_NULL_HANDLE;

    const double tp0 = timing_interval ? now_ms() : 0.0;
    if (acquired && sr == VK_SUCCESS) {
        const VkPresentInfoKHR pi = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &slot->present_sem,
            .swapchainCount = 1,
            .pSwapchains = &vk_swapchain,
            .pImageIndices = &img_idx,
        };
        const VkResult pr = vk.queue_present(vk_queue, &pi);
        shown = pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR;
        if (!shown) LOG_ERROR(mux_module, "[Pickles-Vulkan] vkQueuePresentKHR failed: %d", (int) pr);
    }
    pthread_mutex_unlock(&queue_mutex);

    sync_idx = (cur + 1u) % VK_SYNC_COUNT;

    if (timing_interval && acquired) {
        const double tp1 = now_ms();
        timing_acq_ms += ta1 - ta0;
        timing_pres_ms += tp1 - tp0;
        timing_submit_ms += tp1 - t0;
        timing_frames++;
        if (timing_frames >= timing_interval) {
            const double n = (double) timing_frames;
            LOG_INFO(
                mux_module, "[Pickles-Vulkan] direct avg(%llu): total=%.2f acq=%.2f present=%.2f ms",
                (unsigned long long) timing_frames, timing_submit_ms / n, timing_acq_ms / n, timing_pres_ms / n
            );
            timing_frames = 0;
            timing_submit_ms = 0.0;
            timing_acq_ms = 0.0;
            timing_pres_ms = 0.0;
        }
    }

    return shown;
}

static void submit_frame_copy(unsigned width, unsigned height, int is_dropped) {
    const double t0 = timing_interval ? now_ms() : 0.0;
    const uint32_t cur = sync_idx;
    vk_slot_t *slot = &slots[cur];

    pthread_mutex_lock(&queue_mutex);
    vk.wait_fences(vk_dev, 1, &slot->fence, VK_TRUE, UINT64_MAX);
    vk.reset_fences(vk_dev, 1, &slot->fence);
    vk.reset_cmd_buf(slot->cmd, 0);

    const VkCommandBufferBeginInfo cbbi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vk.begin_cmd_buf(slot->cmd, &cbbi);

    const int use_cmds = pending_cmd_count > 0;
    const int do_wait_sems = !is_dropped && !use_cmds && pending_sems_fresh && pending_sem_count > 0;
    int copied = 0;

    if (!is_dropped) {
        if (!pending_has_image || pending_image == VK_NULL_HANDLE) {
            if (!logged_no_image) {
                logged_no_image = 1;
                LOG_WARN(mux_module, "[Pickles-Vulkan] core presented a frame without set_image");
            }
        } else if (width > 0 && height > 0) {
            unsigned bpp = 0;
            Uint32 sdl_fmt = 0;
            if (!format_to_sdl(pending_format, &bpp, &sdl_fmt)) {
                if (!logged_bad_format) {
                    logged_bad_format = 1;
                    LOG_ERROR(mux_module, "[Pickles-Vulkan] unsupported VkFormat %d", (int) pending_format);
                }
            } else {
                const size_t needed = (size_t) width * (size_t) height * (size_t) bpp;
                if (ensure_slot_buffer(slot, needed)) {
                    const int xfer_qf =
                        do_wait_sems && pending_src_qf != VK_QUEUE_FAMILY_IGNORED && pending_src_qf != vk_queue_family;
                    const int need_transition = pending_layout != VK_IMAGE_LAYOUT_GENERAL
                                                && pending_layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                    const VkImageLayout copy_layout = pending_layout == VK_IMAGE_LAYOUT_GENERAL
                                                          ? VK_IMAGE_LAYOUT_GENERAL
                                                          : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

                    if (!logged_first_frame) {
                        logged_first_frame = 1;
                        LOG_INFO(
                            mux_module, "[Pickles-Vulkan] first copy frame %ux%u fmt=%d layout=%d", width, height,
                            (int) pending_format, (int) pending_layout
                        );
                    }

                    const VkImageMemoryBarrier pre = {
                        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                        .oldLayout = pending_layout,
                        .newLayout = need_transition ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : pending_layout,
                        .srcQueueFamilyIndex = xfer_qf ? pending_src_qf : VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = xfer_qf ? vk_queue_family : VK_QUEUE_FAMILY_IGNORED,
                        .image = pending_image,
                        .subresourceRange = {pending_aspect, pending_mip, 1, pending_layer, 1},
                    };
                    vk.cmd_barrier(
                        slot->cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                        NULL, 1, &pre
                    );

                    const VkBufferImageCopy region = {
                        .bufferOffset = 0,
                        .bufferRowLength = 0,
                        .bufferImageHeight = 0,
                        .imageSubresource = {pending_aspect, pending_mip, pending_layer, 1},
                        .imageOffset = {0, 0, 0},
                        .imageExtent = {width, height, 1},
                    };
                    vk.cmd_copy_img_to_buf(slot->cmd, pending_image, copy_layout, slot->buf, 1, &region);

                    if (need_transition || xfer_qf) {
                        VkImageMemoryBarrier post = pre;
                        post.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                        post.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
                        post.oldLayout = copy_layout;
                        post.newLayout = pending_layout;
                        post.srcQueueFamilyIndex = xfer_qf ? vk_queue_family : VK_QUEUE_FAMILY_IGNORED;
                        post.dstQueueFamilyIndex = xfer_qf ? pending_src_qf : VK_QUEUE_FAMILY_IGNORED;
                        vk.cmd_barrier(
                            slot->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL,
                            0, NULL, 1, &post
                        );
                    }

                    const VkBufferMemoryBarrier buf_bar = {
                        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .buffer = slot->buf,
                        .offset = 0,
                        .size = needed,
                    };
                    vk.cmd_barrier(
                        slot->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &buf_bar,
                        0, NULL
                    );

                    slot->has_frame = 1;
                    slot->w = width;
                    slot->h = height;
                    slot->bpp = bpp;
                    slot->row_bytes = (size_t) width * (size_t) bpp;
                    slot->sdl_fmt = sdl_fmt;
                    copied = 1;
                }
            }
        }
    }

    vk.end_cmd_buf(slot->cmd);

    const uint32_t total_cmds = pending_cmd_count + 1u;
    if (total_cmds > submit_cmd_cap) {
        VkCommandBuffer *tmp = realloc(submit_cmds, total_cmds * sizeof(*tmp));
        if (!tmp) {
            pthread_mutex_unlock(&queue_mutex);
            return;
        }
        submit_cmds = tmp;
        submit_cmd_cap = total_cmds;
    }
    if (pending_cmd_count > 0) memcpy(submit_cmds, pending_cmds, pending_cmd_count * sizeof(*pending_cmds));
    submit_cmds[pending_cmd_count] = slot->cmd;

    const VkSemaphore sig_sem = pending_signal_sem;
    const VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = do_wait_sems ? pending_sem_count : 0,
        .pWaitSemaphores = do_wait_sems ? pending_sems : NULL,
        .pWaitDstStageMask = do_wait_sems ? wait_stages : NULL,
        .commandBufferCount = total_cmds,
        .pCommandBuffers = submit_cmds,
        .signalSemaphoreCount = sig_sem != VK_NULL_HANDLE ? 1u : 0u,
        .pSignalSemaphores = sig_sem != VK_NULL_HANDLE ? &sig_sem : NULL,
    };
    const VkResult r = vk.queue_submit(vk_queue, 1, &si, slot->fence);
    if (r != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] vkQueueSubmit (copy) failed: %d", (int) r);
    }

    pending_cmd_count = 0;
    pending_sems_fresh = 0;
    pending_signal_sem = VK_NULL_HANDLE;
    pthread_mutex_unlock(&queue_mutex);

    if (copied) display_slot = cur;

    sync_idx = (cur + 1u) % VK_SYNC_COUNT;
    if (timing_interval && copied) timing_submit_ms += now_ms() - t0;
}

static void destroy_ui_resources(void) {
    if (vk_dev == VK_NULL_HANDLE) return;
    if (ui_img != VK_NULL_HANDLE && vk.destroy_image) vk.destroy_image(vk_dev, ui_img, NULL);
    if (ui_img_mem != VK_NULL_HANDLE && vk.free_mem) vk.free_mem(vk_dev, ui_img_mem, NULL);
    if (ui_buf_mapped && ui_buf_mem != VK_NULL_HANDLE && vk.unmap_mem) vk.unmap_mem(vk_dev, ui_buf_mem);
    if (ui_buf != VK_NULL_HANDLE && vk.destroy_buffer) vk.destroy_buffer(vk_dev, ui_buf, NULL);
    if (ui_buf_mem != VK_NULL_HANDLE && vk.free_mem) vk.free_mem(vk_dev, ui_buf_mem, NULL);
    ui_img = VK_NULL_HANDLE;
    ui_img_mem = VK_NULL_HANDLE;
    ui_buf = VK_NULL_HANDLE;
    ui_buf_mem = VK_NULL_HANDLE;
    ui_buf_mapped = NULL;
    ui_buf_cap = 0;
    ui_img_w = 0;
    ui_img_h = 0;
}

static int ensure_ui_resources(unsigned w, unsigned h) {
    const size_t needed = (size_t) w * (size_t) h * 4u;
    if (ui_img != VK_NULL_HANDLE && ui_img_w == w && ui_img_h == h && ui_buf_cap >= needed && ui_buf_mapped) {
        return 1;
    }
    destroy_ui_resources();

    const VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = needed,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (vk.create_buffer(vk_dev, &bci, NULL, &ui_buf) != VK_SUCCESS) return 0;

    VkMemoryRequirements breq;
    vk.get_buf_mem_req(vk_dev, ui_buf, &breq);
    uint32_t bmem = UINT32_MAX;
    const VkMemoryPropertyFlags req_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < vk_mem_props.memoryTypeCount; i++) {
        if ((breq.memoryTypeBits & (1u << i)) && (vk_mem_props.memoryTypes[i].propertyFlags & req_flags) == req_flags) {
            bmem = i;
            break;
        }
    }
    if (bmem == UINT32_MAX) bmem = pick_memory_type(breq.memoryTypeBits);
    if (bmem == UINT32_MAX) goto fail;

    const VkMemoryAllocateInfo bmai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = breq.size,
        .memoryTypeIndex = bmem,
    };
    if (vk.alloc_mem(vk_dev, &bmai, NULL, &ui_buf_mem) != VK_SUCCESS) goto fail;
    if (vk.bind_buf_mem(vk_dev, ui_buf, ui_buf_mem, 0) != VK_SUCCESS) goto fail;
    if (vk.map_mem(vk_dev, ui_buf_mem, 0, VK_WHOLE_SIZE, 0, &ui_buf_mapped) != VK_SUCCESS || !ui_buf_mapped) goto fail;
    ui_buf_cap = needed;

    const VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = {w, h, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vk.create_image(vk_dev, &ici, NULL, &ui_img) != VK_SUCCESS) goto fail;

    VkMemoryRequirements ireq;
    vk.get_img_mem_req(vk_dev, ui_img, &ireq);
    uint32_t imem = UINT32_MAX;
    for (uint32_t i = 0; i < vk_mem_props.memoryTypeCount; i++) {
        if ((ireq.memoryTypeBits & (1u << i))
            && (vk_mem_props.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            imem = i;
            break;
        }
    }
    if (imem == UINT32_MAX) {
        for (uint32_t i = 0; i < vk_mem_props.memoryTypeCount; i++) {
            if (ireq.memoryTypeBits & (1u << i)) {
                imem = i;
                break;
            }
        }
    }
    if (imem == UINT32_MAX) goto fail;

    const VkMemoryAllocateInfo imai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = ireq.size,
        .memoryTypeIndex = imem,
    };
    if (vk.alloc_mem(vk_dev, &imai, NULL, &ui_img_mem) != VK_SUCCESS) goto fail;
    if (vk.bind_img_mem(vk_dev, ui_img, ui_img_mem, 0) != VK_SUCCESS) goto fail;

    ui_img_w = w;
    ui_img_h = h;
    return 1;

fail:
    destroy_ui_resources();
    return 0;
}

static void vk_present_ui_frame(SDL_Renderer *renderer, SDL_Texture *tex, int w, int h) {
    (void) tex;
    if (!vk_ready || !vk_direct || vk_mixed || !renderer || w <= 0 || h <= 0 || swap_image_count == 0) return;

    const uint32_t cur = sync_idx;
    vk_slot_t *slot = &slots[cur];

    pthread_mutex_lock(&queue_mutex);
    vk.wait_fences(vk_dev, 1, &slot->fence, VK_TRUE, UINT64_MAX);
    if (!ensure_ui_resources((unsigned) w, (unsigned) h)) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] UI resources (%dx%d) failed", w, h);
        pthread_mutex_unlock(&queue_mutex);
        return;
    }

    if (!mu_render_read_pixels(renderer, NULL, SDL_PIXELFORMAT_ABGR8888, ui_buf_mapped, w * 4)) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] UI read_pixels (%dx%d) failed: %s", w, h, SDL_GetError());
        pthread_mutex_unlock(&queue_mutex);
        return;
    }

    uint32_t img_idx = 0;
    static int logged_first_ui = 0;
    if (!logged_first_ui) {
        logged_first_ui = 1;
        LOG_INFO(
            mux_module, "[Pickles-Vulkan] first UI frame %dx%d -> swapchain %ux%u", w, h, swap_extent.width,
            swap_extent.height
        );
    }
    const VkResult ar =
        vk.acquire_next_img(vk_dev, vk_swapchain, UINT64_MAX, slot->acquire_sem, VK_NULL_HANDLE, &img_idx);
    if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] UI vkAcquireNextImageKHR failed: %d", (int) ar);
        pthread_mutex_unlock(&queue_mutex);
        return;
    }

    vk.reset_fences(vk_dev, 1, &slot->fence);
    vk.reset_cmd_buf(slot->cmd, 0);
    const VkCommandBufferBeginInfo cbbi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    vk.begin_cmd_buf(slot->cmd, &cbbi);

    const VkImage dst_img = swap_images[img_idx];
    const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkImageMemoryBarrier pre[2] = {
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = ui_img,
            .subresourceRange = range,
        },
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = dst_img,
            .subresourceRange = range,
        },
    };
    vk.cmd_barrier(
        slot->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, pre
    );

    const VkBufferImageCopy cpy = {
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageOffset = {0, 0, 0},
        .imageExtent = {(uint32_t) w, (uint32_t) h, 1},
    };
    vk.cmd_copy_buf_to_img(slot->cmd, ui_buf, ui_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cpy);

    const VkImageMemoryBarrier ui_to_src = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = ui_img,
        .subresourceRange = range,
    };
    vk.cmd_barrier(
        slot->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ui_to_src
    );

    const VkImageBlit blit = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .srcOffsets = {{0, 0, 0}, {w, h, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstOffsets = {{0, 0, 0}, {(int32_t) swap_extent.width, (int32_t) swap_extent.height, 1}},
    };
    vk.cmd_blit_img(
        slot->cmd, ui_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
        &blit, VK_FILTER_LINEAR
    );

    const VkImageMemoryBarrier dst_to_present = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = 0,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = dst_img,
        .subresourceRange = range,
    };
    vk.cmd_barrier(
        slot->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1,
        &dst_to_present
    );
    vk.end_cmd_buf(slot->cmd);

    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    const VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &slot->acquire_sem,
        .pWaitDstStageMask = &wait_stage,
        .commandBufferCount = 1,
        .pCommandBuffers = &slot->cmd,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &slot->present_sem,
    };
    const VkResult sr = vk.queue_submit(vk_queue, 1, &si, slot->fence);
    if (sr == VK_SUCCESS) {
        const VkPresentInfoKHR pi = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &slot->present_sem,
            .swapchainCount = 1,
            .pSwapchains = &vk_swapchain,
            .pImageIndices = &img_idx,
        };
        const VkResult pr = vk.queue_present(vk_queue, &pi);
        if (pr != VK_SUCCESS && pr != VK_SUBOPTIMAL_KHR) {
            LOG_ERROR(mux_module, "[Pickles-Vulkan] UI vkQueuePresentKHR failed: %d", (int) pr);
        }
    } else if (sr != VK_SUCCESS) {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] UI vkQueueSubmit failed: %d", (int) sr);
    }
    pthread_mutex_unlock(&queue_mutex);

    sync_idx = (cur + 1u) % VK_SYNC_COUNT;
}

static void destroy_vulkan_objects(void) {
    if (vk_dev != VK_NULL_HANDLE && vk.device_wait_idle) vk.device_wait_idle(vk_dev);

    vk_bridge_prepare_core_unload();

    if (neg_iface && neg_iface->destroy_device && !neg_destroy_called && (core_owns_device || core_owns_instance)) {
        neg_iface->destroy_device();
        neg_destroy_called = 1;
    }

    display_set_external_present(NULL);

    if (vk_dev != VK_NULL_HANDLE) {
        destroy_ui_resources();
        if (vk_swapchain != VK_NULL_HANDLE && vk.destroy_swapchain) {
            vk.destroy_swapchain(vk_dev, vk_swapchain, NULL);
            vk_swapchain = VK_NULL_HANDLE;
        }
        free(swap_images);
        swap_images = NULL;
        swap_image_count = 0;

        for (uint32_t i = 0; i < VK_SYNC_COUNT; i++) {
            free_slot_buffer(&slots[i]);
            if (slots[i].acquire_sem != VK_NULL_HANDLE && vk.destroy_sem) {
                vk.destroy_sem(vk_dev, slots[i].acquire_sem, NULL);
            }
            if (slots[i].present_sem != VK_NULL_HANDLE && vk.destroy_sem) {
                vk.destroy_sem(vk_dev, slots[i].present_sem, NULL);
            }
            if (slots[i].fence != VK_NULL_HANDLE && vk.destroy_fence) {
                vk.destroy_fence(vk_dev, slots[i].fence, NULL);
            }
            memset(&slots[i], 0, sizeof(slots[i]));
        }
        if (vk_cmd_pool != VK_NULL_HANDLE && vk.destroy_cmd_pool) {
            vk.destroy_cmd_pool(vk_dev, vk_cmd_pool, NULL);
            vk_cmd_pool = VK_NULL_HANDLE;
        }
        if (vk.destroy_device) vk.destroy_device(vk_dev, NULL);
        vk_dev = VK_NULL_HANDLE;
    }

    if (vk_inst != VK_NULL_HANDLE) {
        if (vk_surface != VK_NULL_HANDLE && vk.destroy_surface) {
            vk.destroy_surface(vk_inst, vk_surface, NULL);
            vk_surface = VK_NULL_HANDLE;
        }
        if (vk.destroy_instance) vk.destroy_instance(vk_inst, NULL);
        vk_inst = VK_NULL_HANDLE;
    }

    restore_muos_rotate_env();
    drm_set_master();
    display_set_composite_suppressed(0);

    vk_gpu = VK_NULL_HANDLE;
    vk_queue = VK_NULL_HANDLE;
    vk_queue_family = 0;
    vk_ready = 0;
    vk_direct = 0;
    core_owns_instance = 0;
    core_owns_device = 0;
}

static int setup_context(int try_direct) {
    const VkApplicationInfo default_app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "muxretro",
        .apiVersion = VK_API_VERSION_1_1,
    };
    const VkApplicationInfo *app = &default_app;
    if (neg_iface && neg_iface->get_application_info) {
        const VkApplicationInfo *core_app = neg_iface->get_application_info();
        if (core_app) app = core_app;
    }

    const char *inst_exts[2];
    uint32_t inst_ext_count = 0;
    if (try_direct) {
        if (!has_inst_ext(VK_KHR_SURFACE_EXTENSION_NAME) || !has_inst_ext(VK_KHR_DISPLAY_EXTENSION_NAME)) {
            LOG_WARN(mux_module, "[Pickles-Vulkan] missing VK_KHR_surface or VK_KHR_display");
            return 0;
        }
        inst_exts[inst_ext_count++] = VK_KHR_SURFACE_EXTENSION_NAME;
        inst_exts[inst_ext_count++] = VK_KHR_DISPLAY_EXTENSION_NAME;
        apply_muos_rotate_env();
        if (is_kmsdrm() && !drm_drop_master()) {
            restore_muos_rotate_env();
            return 0;
        }
    }

    core_owns_instance = 0;
    if (neg_iface && neg_iface->interface_version >= 2 && neg_iface->create_instance) {
        vk_inst = neg_iface->create_instance(vk.gipa, app, create_instance_wrapper, NULL);
        if (vk_inst != VK_NULL_HANDLE) core_owns_instance = 1;
    }
    if (vk_inst == VK_NULL_HANDLE) {
        const VkInstanceCreateInfo ici = {
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo = app,
            .enabledExtensionCount = inst_ext_count,
            .ppEnabledExtensionNames = inst_ext_count ? inst_exts : NULL,
        };
        vk_inst = create_instance_wrapper(NULL, &ici);
    }
    if (vk_inst == VK_NULL_HANDLE || !load_instance_procs(vk_inst)) goto fail;
    if (!pick_physical_device(vk_inst, &vk_gpu, &vk_queue_family)) goto fail;

    if (try_direct && !create_display_surface()) goto fail;

    const char *req_dev_exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    const uint32_t req_dev_ext_count = try_direct ? 1u : 0u;

    static const VkPhysicalDeviceFeatures no_features = {0};
    struct retro_vulkan_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    core_owns_device = 0;
    int got_ctx = 0;

    if (neg_iface && neg_iface->interface_version >= 2 && neg_iface->create_device2) {
        got_ctx = neg_iface->create_device2(
            &ctx, vk_inst, vk_gpu, (try_direct ? vk_surface : VK_NULL_HANDLE), vk.gipa, create_device_wrapper, NULL
        );
        if (got_ctx) core_owns_device = 1;
    } else if (neg_iface && neg_iface->create_device) {
        got_ctx = neg_iface->create_device(
            &ctx, vk_inst, vk_gpu, (try_direct ? vk_surface : VK_NULL_HANDLE), vk.gipa,
            req_dev_ext_count ? req_dev_exts : NULL, req_dev_ext_count, NULL, 0, &no_features
        );
        if (got_ctx) core_owns_device = 1;
    }

    if (got_ctx) {
        vk_gpu = ctx.gpu;
        vk_dev = ctx.device;
        vk_queue = ctx.queue;
        vk_queue_family = ctx.queue_family_index;
    } else {
        const float prio = 1.0f;
        const VkDeviceQueueCreateInfo qci = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = vk_queue_family,
            .queueCount = 1,
            .pQueuePriorities = &prio,
        };
        const VkDeviceCreateInfo dci = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &qci,
            .enabledExtensionCount = req_dev_ext_count,
            .ppEnabledExtensionNames = req_dev_ext_count ? req_dev_exts : NULL,
        };
        vk_dev = create_device_wrapper(vk_gpu, NULL, &dci);
        if (vk_dev == VK_NULL_HANDLE) goto fail;
    }

    if (!load_device_procs(vk_dev, try_direct)) goto fail;
    if (vk_queue == VK_NULL_HANDLE) vk.get_device_queue(vk_dev, vk_queue_family, 0, &vk_queue);

    vk.get_pd_props(vk_gpu, &vk_gpu_props);
    vk.get_pd_mem(vk_gpu, &vk_mem_props);

    if (try_direct && !create_swapchain_direct()) {
        LOG_WARN(mux_module, "[Pickles-Vulkan] keeping live device, falling back to copy");
        if (vk_surface != VK_NULL_HANDLE && vk.destroy_surface) {
            vk.destroy_surface(vk_inst, vk_surface, NULL);
            vk_surface = VK_NULL_HANDLE;
        }
        restore_muos_rotate_env();
        drm_set_master();
        try_direct = 0;
    }

    const VkCommandPoolCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = vk_queue_family,
    };
    if (vk.create_cmd_pool(vk_dev, &cpci, NULL, &vk_cmd_pool) != VK_SUCCESS) goto fail;

    VkCommandBuffer bufs[VK_SYNC_COUNT] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    const VkCommandBufferAllocateInfo cbai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = vk_cmd_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = VK_SYNC_COUNT,
    };
    if (vk.alloc_cmd_bufs(vk_dev, &cbai, bufs) != VK_SUCCESS) goto fail;

    const VkFenceCreateInfo fci = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    const VkSemaphoreCreateInfo semci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < VK_SYNC_COUNT; i++) {
        memset(&slots[i], 0, sizeof(slots[i]));
        slots[i].cmd = bufs[i];
        if (vk.create_fence(vk_dev, &fci, NULL, &slots[i].fence) != VK_SUCCESS) goto fail;
        if (try_direct) {
            if (vk.create_sem(vk_dev, &semci, NULL, &slots[i].acquire_sem) != VK_SUCCESS) goto fail;
            if (vk.create_sem(vk_dev, &semci, NULL, &slots[i].present_sem) != VK_SUCCESS) goto fail;
        }
    }

    vk_direct = try_direct;
    vk_mixed = vk_direct && mixed_present;
    if (vk_direct && !vk_mixed) display_set_external_present(vk_present_ui_frame);

    vk_iface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
    vk_iface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
    vk_iface.handle = &vk_iface;
    vk_iface.instance = vk_inst;
    vk_iface.gpu = vk_gpu;
    vk_iface.device = vk_dev;
    vk_iface.get_device_proc_addr = vk.gdpa;
    vk_iface.get_instance_proc_addr = vk.gipa;
    vk_iface.queue = vk_queue;
    vk_iface.queue_index = vk_queue_family;
    vk_iface.set_image = cb_set_image;
    vk_iface.get_sync_index = cb_get_sync_index;
    vk_iface.get_sync_index_mask = cb_get_sync_index_mask;
    vk_iface.set_command_buffers = cb_set_command_buffers;
    vk_iface.wait_sync_index = cb_wait_sync_index;
    vk_iface.lock_queue = cb_lock_queue;
    vk_iface.unlock_queue = cb_unlock_queue;
    vk_iface.set_signal_semaphore = cb_set_signal_semaphore;

    sync_idx = 0;
    display_slot = 0;
    neg_destroy_called = 0;
    vk_ready = 1;

    snprintf(
        backend_desc, sizeof(backend_desc), "Vulkan %u.%u.%u (%.48s), %s",
        VK_API_VERSION_MAJOR(vk_gpu_props.apiVersion), VK_API_VERSION_MINOR(vk_gpu_props.apiVersion),
        VK_API_VERSION_PATCH(vk_gpu_props.apiVersion), vk_gpu_props.deviceName, vk_direct ? "direct" : "copy"
    );
    LOG_INFO(
        mux_module, "[Pickles-Vulkan] present path: %s | %s | instance by %s | device by %s | qf=%u",
        vk_direct ? "direct (VK_KHR_display blit)" : "copy", backend_desc, core_owns_instance ? "core" : "frontend",
        core_owns_device ? "core" : "frontend", vk_queue_family
    );
    return 1;

fail:
    destroy_vulkan_objects();
    return 0;
}

int vk_bridge_active(void) {
    return vk_active;
}

int vk_bridge_ready(void) {
    return vk_ready;
}

int vk_bridge_direct_active(void) {
    return vk_ready && vk_direct;
}

int vk_bridge_sync_count(void) {
    return vk_ready ? (int) VK_SYNC_COUNT : 0;
}

const char *vk_bridge_description(void) {
    return vk_active && backend_desc[0] ? backend_desc : NULL;
}

int vk_bridge_set_negotiation_interface(const struct retro_hw_render_context_negotiation_interface *iface) {
    if (!iface || iface->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN) return 1;
    neg_iface = (const struct retro_hw_render_context_negotiation_interface_vulkan *) iface;
    LOG_INFO(
        mux_module, "[Pickles-Vulkan] negotiation v%u (get_app_info=%d create_device=%d create_device2=%d)",
        neg_iface->interface_version, neg_iface->get_application_info != NULL, neg_iface->create_device != NULL,
        neg_iface->interface_version >= 2 && neg_iface->create_device2 != NULL
    );
    return 1;
}

int vk_bridge_get_interface(const struct retro_hw_render_interface **iface) {
    if (!iface || !vk_ready) return 0;
    *iface = (const struct retro_hw_render_interface *) &vk_iface;
    return 1;
}

static int probe_device(VkPhysicalDevice gpu, uint32_t queue_family) {
    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo qci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = queue_family,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };
    const VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &qci,
    };
    VkDevice device = VK_NULL_HANDLE;
    if (vk.create_device(gpu, &dci, NULL, &device) != VK_SUCCESS) return 0;

    const PFN_vkDestroyDevice destroy = (PFN_vkDestroyDevice) vk.gdpa(device, "vkDestroyDevice");
    if (destroy) destroy(device, NULL);
    return destroy != NULL;
}

static int probe_driver(void) {
    const char *en = getenv("MUXRETRO_VULKAN");
    if (en && strcmp(en, "0") == 0) return 0;
    if (!load_loader()) return 0;

    uint32_t loader_ver = VK_API_VERSION_1_0;
    if (vk.enum_inst_ver) vk.enum_inst_ver(&loader_ver);
    LOG_INFO(
        mux_module, "[Pickles-Vulkan] loader API %u.%u.%u (video driver=%s)", VK_API_VERSION_MAJOR(loader_ver),
        VK_API_VERSION_MINOR(loader_ver), VK_API_VERSION_PATCH(loader_ver),
        SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "(null)"
    );

    const VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "muxretro-probe",
        .apiVersion = loader_ver >= VK_API_VERSION_1_1 ? VK_API_VERSION_1_1 : VK_API_VERSION_1_0,
    };
    const VkInstanceCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
    };
    VkInstance probe = VK_NULL_HANDLE;
    if (vk.create_instance(&ici, NULL, &probe) != VK_SUCCESS) return 0;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    uint32_t qf = 0;
    const int ok = load_instance_procs(probe) && pick_physical_device(probe, &gpu, &qf) && probe_device(gpu, qf);
    if (vk.destroy_instance) vk.destroy_instance(probe, NULL);
    return ok;
}

int vk_bridge_available(void) {
    if (driver_state < 0) driver_state = probe_driver();
    return driver_state;
}

int vk_bridge_negotiate(struct retro_hw_render_callback *cb) {
    if (!cb || !vk_bridge_available()) return 0;

    core_context_reset = cb->context_reset;
    core_context_destroy = cb->context_destroy;
    cb->get_current_framebuffer = hw_render_bridge_get_current_framebuffer;
    cb->get_proc_address = hw_render_bridge_get_proc_address;

    const char *tim_env = getenv("MUXRETRO_VULKAN_TIMING");
    timing_interval = (tim_env && *tim_env) ? (unsigned) atoi(tim_env) : 0;

    vk_active = 1;
    snprintf(backend_desc, sizeof(backend_desc), "Vulkan");
    return 1;
}

void vk_bridge_configure(unsigned max_width, unsigned max_height) {
    (void) max_width;
    (void) max_height;
    if (!vk_active || vk_ready) return;

    const char *mode = getenv("MUXRETRO_VULKAN_PRESENT");
    const int force_copy = mode && strcmp(mode, "copy") == 0;
    const int force_direct = mode && strcmp(mode, "direct") == 0;
    const char *turn = getenv("MUXRETRO_VULKAN_ROTATE");
    mixed_present =
        !force_copy && !force_direct && !is_kmsdrm() && !(turn && *turn) && !display_video_needs_logical_target();
    const int want_direct = force_direct || mixed_present;

    if (want_direct) {
        if (setup_context(1)) {
            if (core_context_reset) core_context_reset();
            return;
        }
        LOG_WARN(mux_module, "[Pickles-Vulkan] direct mode unavailable, falling back to copy");
    }

    if (setup_context(0)) {
        if (core_context_reset) core_context_reset();
    } else {
        LOG_ERROR(mux_module, "[Pickles-Vulkan] setup failed");
    }
}

void vk_bridge_apply_filter(void) {
    if (!fb_tex) return;
    const int linear = texture_filter_wants_linear_sample(session_settings.texture_filter);
    SDL_SetTextureScaleMode(fb_tex, linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
}

static int straight_rects(unsigned width, unsigned height, SDL_Rect *source, SDL_Rect *output) {
    if (!pending_has_image || pending_image == VK_NULL_HANDLE || width == 0 || height == 0) return 0;
    if (!video_bridge_straight_output(source, output)) return 0;

    const SDL_Rect screen = {0, 0, (int) swap_extent.width, (int) swap_extent.height};
    const SDL_Rect picture = {0, 0, (int) width, (int) height};
    SDL_Rect inside;
    if (!SDL_GetRectIntersection(output, &screen, &inside) || !SDL_RectsEqual(&inside, output)) return 0;
    return SDL_GetRectIntersection(source, &picture, &inside) && SDL_RectsEqual(&inside, source);
}

void vk_bridge_settle(void) {
    if (!straight_waiting) return;
    straight_waiting = 0;
    submit_frame_copy(last_w, last_h, 0);
    copy_stale = 0;
}

void vk_bridge_notify_frame(unsigned width, unsigned height) {
    last_w = width;
    last_h = height;

    if (vk_direct && !vk_mixed) {
        submit_frame_direct(width, height, 0, NULL, NULL);
        return;
    }

    SDL_Rect source, output;
    if (vk_mixed && straight_rects(width, height, &source, &output)) {
        straight_waiting = 1;
        copy_stale = 1;
        return;
    }

    submit_frame_copy(width, height, 0);
    copy_stale = 0;
}

void vk_bridge_notify_dropped_frame(void) {
    if (vk_direct && !vk_mixed) {
        submit_frame_direct(0, 0, 1, NULL, NULL);
    } else {
        submit_frame_copy(0, 0, 1);
    }
}

int vk_bridge_present_straight(void) {
    if (!vk_ready || !vk_mixed || !copy_stale) return 0;

    SDL_Rect source, output;
    if (!straight_rects(last_w, last_h, &source, &output)) return 0;

    straight_waiting = 0;
    if (submit_frame_direct(last_w, last_h, 0, &source, &output)) return 1;

    LOG_WARN(mux_module, "[Pickles-Vulkan] the screen refused a frame, so frames are copied from now on");
    vk_mixed = 0;
    vk_direct = 0;
    return 0;
}

void vk_bridge_draw(SDL_Renderer *renderer, const SDL_Rect *dest_rect, const SDL_Rect *src_rect) {
    if (!vk_ready || (vk_direct && !vk_mixed) || !renderer || !dest_rect) return;

    if (copy_stale) {
        straight_waiting = 0;
        submit_frame_copy(last_w, last_h, 0);
        copy_stale = 0;
    }

    vk_slot_t *slot = &slots[display_slot];
    if (!slot->has_frame || !slot->mapped || slot->w == 0 || slot->h == 0) return;

    const double tw0 = timing_interval ? now_ms() : 0.0;
    if (vk.get_fence_status(vk_dev, slot->fence) != VK_SUCCESS) {
        vk.wait_fences(vk_dev, 1, &slot->fence, VK_TRUE, UINT64_MAX);
    }
    const double tw1 = timing_interval ? now_ms() : 0.0;

    if (!slot->coherent) {
        const VkMappedMemoryRange range = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
            .memory = slot->mem,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
        };
        vk.invalidate_mem(vk_dev, 1, &range);
    }
    const double ti1 = timing_interval ? now_ms() : 0.0;

    if (!fb_tex || fb_renderer != renderer || fb_w != slot->w || fb_h != slot->h || fb_fmt != slot->sdl_fmt) {
        if (fb_tex) {
            SDL_DestroyTexture(fb_tex);
            fb_tex = NULL;
        }
        fb_tex = SDL_CreateTexture(renderer, slot->sdl_fmt, SDL_TEXTUREACCESS_STREAMING, (int) slot->w, (int) slot->h);
        if (!fb_tex) return;
        fb_renderer = renderer;
        fb_w = slot->w;
        fb_h = slot->h;
        fb_fmt = slot->sdl_fmt;
        SDL_SetTextureBlendMode(fb_tex, SDL_BLENDMODE_NONE);
        vk_bridge_apply_filter();
    }

    if (!SDL_UpdateTexture(fb_tex, NULL, slot->mapped, (int) slot->row_bytes)) return;
    const double tu_mid = timing_interval ? now_ms() : 0.0;

    colour_render_pass(renderer, fb_tex, src_rect, dest_rect);

    if (timing_interval) {
        const double tu1 = now_ms();
        timing_wait_ms += tw1 - tw0;
        timing_inv_ms += ti1 - tw1;
        timing_upd_ms += tu_mid - ti1;
        timing_drw_ms += tu1 - tu_mid;
        timing_frames++;
        if (timing_frames >= timing_interval) {
            const double n = (double) timing_frames;
            LOG_INFO(
                mux_module, "[Pickles-Vulkan] copy avg(%llu): submit=%.2f wait=%.2f inv=%.2f upd=%.2f draw=%.2f ms",
                (unsigned long long) timing_frames, timing_submit_ms / n, timing_wait_ms / n, timing_inv_ms / n,
                timing_upd_ms / n, timing_drw_ms / n
            );
            timing_frames = 0;
            timing_submit_ms = 0.0;
            timing_wait_ms = 0.0;
            timing_inv_ms = 0.0;
            timing_upd_ms = 0.0;
            timing_drw_ms = 0.0;
        }
    }
}

void vk_bridge_prepare_core_unload(void) {
    if (vk_ready && core_context_destroy) {
        core_context_destroy();
        core_context_destroy = NULL;
    }
}

void vk_bridge_shutdown(void) {
    if (fb_tex) {
        SDL_DestroyTexture(fb_tex);
        fb_tex = NULL;
    }
    fb_renderer = NULL;
    fb_w = 0;
    fb_h = 0;
    fb_fmt = 0;

    destroy_vulkan_objects();

    free(pending_sems);
    pending_sems = NULL;
    pending_sem_count = 0;
    pending_sem_cap = 0;
    free(wait_stages);
    wait_stages = NULL;
    wait_stage_cap = 0;
    free(pending_cmds);
    pending_cmds = NULL;
    pending_cmd_count = 0;
    pending_cmd_cap = 0;
    free(submit_cmds);
    submit_cmds = NULL;
    submit_cmd_cap = 0;

    if (vk.lib) {
        dlclose(vk.lib);
        vk.lib = NULL;
    }
    memset(&vk, 0, sizeof(vk));
    memset(&vk_iface, 0, sizeof(vk_iface));

    vk_active = 0;
    vk_mixed = 0;
    straight_waiting = 0;
    copy_stale = 0;
    last_w = 0;
    last_h = 0;
    neg_iface = NULL;
    core_context_reset = NULL;
    core_context_destroy = NULL;
    pending_has_image = 0;
    pending_image = VK_NULL_HANDLE;
    pending_signal_sem = VK_NULL_HANDLE;
    logged_first_frame = 0;
    logged_no_image = 0;
    logged_bad_format = 0;
    backend_desc[0] = '\0';
}
