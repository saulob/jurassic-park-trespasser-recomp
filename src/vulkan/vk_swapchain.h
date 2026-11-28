#ifndef JPT_VK_SWAPCHAIN_H
#define JPT_VK_SWAPCHAIN_H

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#include <stddef.h>
#include <stdint.h>

#include "vk_context.h"
#include "vk_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

#define JPT_VK_MAX_SWAPCHAIN_IMAGES 8

typedef struct {
    VkCommandPool cmd_pool;
    VkCommandBuffer cmd;
    VkFence in_flight;
    VkSemaphore image_available;
} jpt_vk_frame_sync_t;

typedef struct {
    jpt_vk_context_t* ctx;
    VkSwapchainKHR swapchain;
    VkFormat format;
    VkColorSpaceKHR color_space;
    VkPresentModeKHR present_mode;
    VkExtent2D extent;
    uint32_t image_count;
    VkImage images[JPT_VK_MAX_SWAPCHAIN_IMAGES];
    VkImageView views[JPT_VK_MAX_SWAPCHAIN_IMAGES];
    VkFramebuffer framebuffers[JPT_VK_MAX_SWAPCHAIN_IMAGES];
    VkSemaphore render_finished[JPT_VK_MAX_SWAPCHAIN_IMAGES];

    /* Offscreen target used when ctx->headless is set */
    VkImage headless_image;
    jpt_vk_allocation_t headless_alloc;

    VkRenderPass present_pass;
    jpt_vk_frame_sync_t frames[JPT_VK_FRAMES_IN_FLIGHT];
    uint32_t frame_index;
    uint32_t acquired_image;
    int frame_begun, image_acquired;
    jpt_vk_swapchain_health_t health;
} jpt_vk_swapchain_t;

int jpt_vk_swapchain_init(jpt_vk_swapchain_t* sc, jpt_vk_context_t* ctx, uint32_t width, uint32_t height, int vsync,
                          int fullscreen);
int jpt_vk_swapchain_recreate(jpt_vk_swapchain_t* sc, uint32_t width, uint32_t height, int vsync, int fullscreen);
void jpt_vk_swapchain_shutdown(jpt_vk_swapchain_t* sc);

/* Returns JPT_VK_SC_ACTION_OK with *out_cmd ready to record when a frame can proceed. */
jpt_vk_sc_action_t jpt_vk_swapchain_begin_frame(jpt_vk_swapchain_t* sc, VkCommandBuffer* out_cmd,
                                                VkFramebuffer* out_fb, VkExtent2D* out_extent);
jpt_vk_sc_action_t jpt_vk_swapchain_end_frame(jpt_vk_swapchain_t* sc);

/* A finished frame for the thread that owns queue submission: its command buffer, synchronisation and Present. */
typedef struct {
    VkQueue graphics_queue, present_queue;
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore wait, signal;
    VkSwapchainKHR swapchain;
    uint32_t image;
    int present;
    /* set by jpt_vk_swapchain_execute */
    VkResult submit_result, present_result;
    double present_ms;
} jpt_vk_submission_t;

/* Threaded rendering: the frame begins without a swap chain image (fence wait, command buffer begun); the image is
 * acquired by jpt_vk_swapchain_acquire right before the frame's last pass, once the render thread no longer presents. */
jpt_vk_sc_action_t jpt_vk_swapchain_begin_frame_deferred(jpt_vk_swapchain_t* sc, VkCommandBuffer* out_cmd);
jpt_vk_sc_action_t jpt_vk_swapchain_acquire(jpt_vk_swapchain_t* sc, VkFramebuffer* out_fb, VkExtent2D* out_extent);
/* Ends the command buffer and describes its submission (with Present when an image was acquired); the next frame
 * slot becomes current. */
jpt_vk_sc_action_t jpt_vk_swapchain_end_frame_submission(jpt_vk_swapchain_t* sc, jpt_vk_submission_t* out);
/* Runs on the render thread: vkQueueSubmit, then vkQueuePresentKHR. */
void jpt_vk_swapchain_execute(const jpt_vk_loader_t* vk, jpt_vk_submission_t* s);
/* On the recording thread: the swap chain's health from an executed submission. */
jpt_vk_sc_action_t jpt_vk_swapchain_submission_done(jpt_vk_swapchain_t* sc, const jpt_vk_submission_t* s);

/* Submits what the open frame recorded, waits for it, and continues recording in the same frame (readbacks mid-frame). */
int jpt_vk_swapchain_flush_frame(jpt_vk_swapchain_t* sc);

/* Reads back the last rendered headless frame as tightly packed RGBA8 pixels. */
int jpt_vk_swapchain_readback_headless(jpt_vk_swapchain_t* sc, uint8_t* dst_rgba, size_t dst_bytes);

#ifdef __cplusplus
}
#endif

#endif
