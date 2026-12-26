/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_vk.c - Backend 3D hardware nativo Vulkan 1.x (Win32 / load dinamico).
 *
 * - Carga vulkan-1.dll en runtime (sin requerir libreria de importacion).
 * - Shaders SPIR-V embebidos (mw_vk_spv.h, compilados con glslc -O):
 *     * world.{vert,frag}: terreno, portales, modelos y billboards alfa-test
 *     * water.{vert,frag}: olas sinusoidales, Fresnel y destello especular
 *     * inst.{vert,frag}:  instancing nativo MDL3 con frustum culling
 *     * hud.{vert,frag}:   overlay 8bpp via R8_UNORM + LUT paleta 256x1 RGBA
 * - Mipmaps nativos (VK_SAMPLER_MIPMAP_MODE_LINEAR) para texturas opacas.
 * - Stencil portal masking (D24S8 / D32S8) + scissor dinamico por region.
 * - Doble frame-in-flight con fences/semaforos y staging asincrono en CB
 *   (cero vkDeviceWaitIdle por frame o por textura).
 * - Recreacion limpia de swapchain en WM_SIZE / OUT_OF_DATE / SUBOPTIMAL.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mw_vk.h"
#include "mw_vk_spv.h"
#include "mw_render.h"
#include "mw_model.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

/* ------------------------------------------------------------------------- */
/* Loader dinamico                                                           */
/* ------------------------------------------------------------------------- */
static HMODULE g_vk_dll;
static PFN_vkGetInstanceProcAddr p_vkGetInstanceProcAddr;

#define VK_GLOBAL_FUNCS(X) \
    X(vkCreateInstance) \
    X(vkEnumerateInstanceExtensionProperties)

#define VK_INST_FUNCS(X) \
    X(vkDestroyInstance) \
    X(vkGetDeviceProcAddr) \
    X(vkCreateWin32SurfaceKHR) \
    X(vkDestroySurfaceKHR) \
    X(vkEnumeratePhysicalDevices) \
    X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceSurfaceSupportKHR) \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR) \
    X(vkGetPhysicalDeviceFormatProperties) \
    X(vkCreateDevice)

#define VK_DEV_FUNCS(X) \
    X(vkDestroyDevice) \
    X(vkGetDeviceQueue) \
    X(vkDeviceWaitIdle) \
    X(vkCreateSwapchainKHR) \
    X(vkDestroySwapchainKHR) \
    X(vkGetSwapchainImagesKHR) \
    X(vkAcquireNextImageKHR) \
    X(vkQueuePresentKHR) \
    X(vkQueueSubmit) \
    X(vkCreateImage) \
    X(vkDestroyImage) \
    X(vkGetImageMemoryRequirements) \
    X(vkBindImageMemory) \
    X(vkCreateImageView) \
    X(vkDestroyImageView) \
    X(vkCreateBuffer) \
    X(vkDestroyBuffer) \
    X(vkGetBufferMemoryRequirements) \
    X(vkBindBufferMemory) \
    X(vkAllocateMemory) \
    X(vkFreeMemory) \
    X(vkMapMemory) \
    X(vkUnmapMemory) \
    X(vkCreateSampler) \
    X(vkDestroySampler) \
    X(vkCreateDescriptorSetLayout) \
    X(vkDestroyDescriptorSetLayout) \
    X(vkCreateDescriptorPool) \
    X(vkDestroyDescriptorPool) \
    X(vkAllocateDescriptorSets) \
    X(vkUpdateDescriptorSets) \
    X(vkCreatePipelineLayout) \
    X(vkDestroyPipelineLayout) \
    X(vkCreateShaderModule) \
    X(vkDestroyShaderModule) \
    X(vkCreateRenderPass) \
    X(vkDestroyRenderPass) \
    X(vkCreateFramebuffer) \
    X(vkDestroyFramebuffer) \
    X(vkCreateGraphicsPipelines) \
    X(vkDestroyPipeline) \
    X(vkCreateCommandPool) \
    X(vkDestroyCommandPool) \
    X(vkAllocateCommandBuffers) \
    X(vkResetCommandBuffer) \
    X(vkBeginCommandBuffer) \
    X(vkEndCommandBuffer) \
    X(vkCmdBeginRenderPass) \
    X(vkCmdEndRenderPass) \
    X(vkCmdBindPipeline) \
    X(vkCmdBindDescriptorSets) \
    X(vkCmdBindVertexBuffers) \
    X(vkCmdPushConstants) \
    X(vkCmdSetViewport) \
    X(vkCmdSetScissor) \
    X(vkCmdSetStencilReference) \
    X(vkCmdDraw) \
    X(vkCmdPipelineBarrier) \
    X(vkCmdCopyBufferToImage) \
    X(vkCmdCopyImageToBuffer) \
    X(vkCreateSemaphore) \
    X(vkDestroySemaphore) \
    X(vkCreateFence) \
    X(vkDestroyFence) \
    X(vkWaitForFences) \
    X(vkResetFences)

#define DECL_VK(fn) static PFN_##fn p_##fn;
VK_GLOBAL_FUNCS(DECL_VK)
VK_INST_FUNCS(DECL_VK)
VK_DEV_FUNCS(DECL_VK)
#undef DECL_VK

/* ------------------------------------------------------------------------- */
/* Estado                                                                    */
/* ------------------------------------------------------------------------- */
#define VK_FRAMES_IN_FLIGHT 2
#define VK_MAX_VERTS        65536
#define VK_MAX_RUNS         4096
#define VK_MAX_INST_TOTAL   4096
#define VK_MAX_INST_RUNS    256
#define VK_INST_CACHE       32
#define VK_META_CACHE       32
#define VK_MAX_PORTAL_MASKS 16
#define VK_MAX_SWAP         4
#define VK_STAGE_SIZE       (1024u * 1024u)

typedef struct {
    float x, y, z;
    float u, v;
    float r, g, b;
    float fog;
} vk_vert;

typedef struct {
    float uMVP[16];
    float uView[16];
    float uFogColor[4];
    float uFogParams[4];
    float uExtra[4];
} vk_world_pc;

typedef struct {
    float uMVP[16];
    float uView[16];
    float uFogColor[4];
    float uParams[4];
    float uCamPos[4];
} vk_water_pc;

typedef struct {
    float uMVP[16];
    float uView[16];
    float uFogColor[4];
    float uFogParams[4];
} vk_inst_pc;

typedef struct {
    int first;
    int count;
    int texture;
    int pass; /* 0 = sky, 1 = opaque, 2 = alpha billboard, 3 = water */
    int has_scissor;
    VkRect2D scissor;
    u8 portal_ref;
} vk_run;

typedef struct {
    const mw_model_asset *model;
    int frame;
    int texture;
    VkBuffer vbuf;
    VkDeviceMemory mem;
    int verts;
    u32 stamp;
} vk_inst_mesh;

typedef struct {
    const mw_model_asset *model;
    int frame;
    u32 tex_mask;
    fx bound_r;
} vk_inst_meta;

typedef struct {
    int mesh_idx;
    int texture;
    uint32_t first_inst;
    uint32_t inst_count;
} vk_inst_run;

typedef struct {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkDescriptorSet ds;
    u32 w, h;
    u32 levels;
    u32 gen;
    u8  initialized;
} vk_tex;

static HWND g_hwnd;
static int g_ready;
static int g_vsync;
static int g_need_resize;
static uint32_t g_sw = MW_SCREEN_W * MW_WIN_SCALE;
static uint32_t g_sh = MW_SCREEN_H * MW_WIN_SCALE;
static char g_device_name[256] = "Vulkan";
static char g_version[64] = "Vulkan 1.1";

static VkInstance g_inst;
static VkSurfaceKHR g_surf;
static VkPhysicalDevice g_phys;
static VkPhysicalDeviceMemoryProperties g_mem_props;
static uint32_t g_qfam;
static VkDevice g_dev;
static VkQueue g_queue;

static VkSwapchainKHR g_swap;
static VkFormat g_swap_fmt;
static VkColorSpaceKHR g_swap_cs;
static VkExtent2D g_extent;
static uint32_t g_swap_count;
static VkImage g_swap_imgs[VK_MAX_SWAP];
static VkImageView g_swap_views[VK_MAX_SWAP];
static VkFramebuffer g_fbs[VK_MAX_SWAP];
static uint32_t g_last_img_idx;
static int g_have_last_img;

static VkImage g_depth_img;
static VkDeviceMemory g_depth_mem;
static VkImageView g_depth_view;
static VkFormat g_depth_fmt;
static int g_has_stencil;

static VkRenderPass g_rp;
static VkSampler g_samp_repeat;
static VkSampler g_samp_repeat_mip;
static VkSampler g_samp_clamp;
static VkDescriptorSetLayout g_dsl_tex;
static VkDescriptorSetLayout g_dsl_hud;
static VkDescriptorPool g_dp;

static VkPipelineLayout g_pl_world;
static VkPipelineLayout g_pl_water;
static VkPipelineLayout g_pl_inst;
static VkPipelineLayout g_pl_hud;
static VkPipeline g_pipe_sky;
static VkPipeline g_pipe_stencil;
static VkPipeline g_pipe_world;
static VkPipeline g_pipe_world_st;
static VkPipeline g_pipe_water;
static VkPipeline g_pipe_water_st;
static VkPipeline g_pipe_inst;
static VkPipeline g_pipe_hud;

static VkCommandPool g_cpool;
static VkCommandBuffer g_cmd[VK_FRAMES_IN_FLIGHT];
static VkCommandBuffer g_upload_cmd;
static VkSemaphore g_sem_acq[VK_FRAMES_IN_FLIGHT];
static VkSemaphore g_sem_done[VK_FRAMES_IN_FLIGHT];
static VkFence g_fence[VK_FRAMES_IN_FLIGHT];
static int g_frame;
static int g_frame_fenced;

static VkBuffer g_vbuf[VK_FRAMES_IN_FLIGHT];
static VkDeviceMemory g_vbuf_mem[VK_FRAMES_IN_FLIGHT];
static vk_vert *g_vbuf_map[VK_FRAMES_IN_FLIGHT];

static VkBuffer g_inst_buf[VK_FRAMES_IN_FLIGHT];
static VkDeviceMemory g_inst_mem[VK_FRAMES_IN_FLIGHT];
static float *g_inst_map[VK_FRAMES_IN_FLIGHT];

static VkBuffer g_stage_buf[VK_FRAMES_IN_FLIGHT];
static VkDeviceMemory g_stage_mem[VK_FRAMES_IN_FLIGHT];
static u8 *g_stage_map[VK_FRAMES_IN_FLIGHT];
static size_t g_stage_off;

static vk_tex g_textures[MW_MAX_TEXTURES];
static vk_tex g_white_tex;
static vk_tex g_pal_tex;
static vk_tex g_hud_idx_tex;
static VkDescriptorSet g_hud_ds;
static int g_pal_uploaded;
static int g_hud_initialized;

static vk_inst_mesh g_inst_cache[VK_INST_CACHE];
static u32 g_inst_stamp;
static vk_inst_meta g_meta_cache[VK_META_CACHE];
static int g_meta_next;
static vk_inst_run g_inst_runs[VK_MAX_INST_RUNS];
static int g_inst_run_count;
static uint32_t g_inst_count;

static vk_run g_runs[VK_MAX_RUNS];
static int g_run_count;
static int g_vert_count;
static VkRect2D g_portal_rects[VK_MAX_PORTAL_MASKS];
static int g_portal_count;
static int g_portal_quad_first;

static mw_camera g_cam;
static mw_vec3 g_cam_r, g_cam_u, g_cam_f;
static float g_proj_mat[16], g_view_mat[16], g_mvp_mat[16];
static float g_ortho_mvp[16];
static float g_ident[16] = {
    1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
};
static int g_cur_tex;
static int g_cur_pass;
static int g_cur_has_sc;
static VkRect2D g_cur_sc;
static u8 g_cur_portal_ref;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */
static float fxf(fx v) { return (float)v * (1.0f / 65536.0f); }

static size_t align_up_sz(size_t v, size_t a)
{
    return (a > 1u) ? ((v + a - 1u) & ~(a - 1u)) : v;
}

static void pal_color(u8 index, float out[3])
{
    u32 c = mw_pal_rgb[index];
    out[0] = (float)((c >> 16) & 0xFFu) / 255.0f;
    out[1] = (float)((c >> 8) & 0xFFu) / 255.0f;
    out[2] = (float)(c & 0xFFu) / 255.0f;
}

static void mat_mul4(float out[16], const float a[16], const float b[16])
{
    int i, j;
    for (j = 0; j < 4; ++j)
        for (i = 0; i < 4; ++i)
            out[j * 4 + i] =
                a[0 * 4 + i] * b[j * 4 + 0] +
                a[1 * 4 + i] * b[j * 4 + 1] +
                a[2 * 4 + i] * b[j * 4 + 2] +
                a[3 * 4 + i] * b[j * 4 + 3];
}

static uint32_t find_mem_type(uint32_t filter, VkMemoryPropertyFlags props)
{
    uint32_t i;
    for (i = 0; i < g_mem_props.memoryTypeCount; ++i) {
        if ((filter & (1u << i)) &&
            (g_mem_props.memoryTypes[i].propertyFlags & props) == props)
            return i;
    }
    return UINT32_MAX;
}

static int create_buffer(VkDeviceSize sz, VkBufferUsageFlags usage,
                         VkMemoryPropertyFlags props,
                         VkBuffer *buf, VkDeviceMemory *mem)
{
    VkBufferCreateInfo bi;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    uint32_t mt;

    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = sz;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (p_vkCreateBuffer(g_dev, &bi, NULL, buf) != VK_SUCCESS)
        return 0;
    p_vkGetBufferMemoryRequirements(g_dev, *buf, &req);
    mt = find_mem_type(req.memoryTypeBits, props);
    if (mt == UINT32_MAX)
        return 0;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mt;
    if (p_vkAllocateMemory(g_dev, &ai, NULL, mem) != VK_SUCCESS)
        return 0;
    p_vkBindBufferMemory(g_dev, *buf, *mem, 0);
    return 1;
}

static int create_image(uint32_t w, uint32_t h, uint32_t levels, VkFormat fmt,
                        VkImageUsageFlags usage, VkImageAspectFlags aspect,
                        VkImage *img, VkDeviceMemory *mem, VkImageView *view)
{
    VkImageCreateInfo ii;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkImageViewCreateInfo vi;
    uint32_t mt;

    memset(&ii, 0, sizeof(ii));
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = fmt;
    ii.extent.width = w;
    ii.extent.height = h;
    ii.extent.depth = 1;
    ii.mipLevels = levels;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (p_vkCreateImage(g_dev, &ii, NULL, img) != VK_SUCCESS)
        return 0;
    p_vkGetImageMemoryRequirements(g_dev, *img, &req);
    mt = find_mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt == UINT32_MAX)
        return 0;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mt;
    if (p_vkAllocateMemory(g_dev, &ai, NULL, mem) != VK_SUCCESS)
        return 0;
    p_vkBindImageMemory(g_dev, *img, *mem, 0);

    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = *img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = levels;
    vi.subresourceRange.layerCount = 1;
    if (p_vkCreateImageView(g_dev, &vi, NULL, view) != VK_SUCCESS)
        return 0;
    return 1;
}

static void img_barrier_mips(VkCommandBuffer cb, VkImage img, uint32_t levels,
                             VkImageLayout oldL, VkImageLayout newL,
                             VkAccessFlags srcA, VkAccessFlags dstA,
                             VkPipelineStageFlags srcS, VkPipelineStageFlags dstS,
                             VkImageAspectFlags aspect)
{
    VkImageMemoryBarrier b;
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = oldL;
    b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = levels;
    b.subresourceRange.layerCount = 1;
    b.srcAccessMask = srcA;
    b.dstAccessMask = dstA;
    p_vkCmdPipelineBarrier(cb, srcS, dstS, 0, 0, NULL, 0, NULL, 1, &b);
}

static void stage_upload_async(VkCommandBuffer cb, int frame_idx, VkImage img,
                               uint32_t w, uint32_t h,
                               const void *data, size_t bytes,
                               int first_upload)
{
    VkBufferImageCopy r;
    size_t off = align_up_sz(g_stage_off, 4u);
    if (off + bytes > VK_STAGE_SIZE)
        return;
    memcpy(g_stage_map[frame_idx] + off, data, bytes);
    g_stage_off = off + bytes;

    img_barrier_mips(cb, img, 1u,
                     first_upload ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     first_upload ? 0 : VK_ACCESS_SHADER_READ_BIT,
                     VK_ACCESS_TRANSFER_WRITE_BIT,
                     first_upload ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
    memset(&r, 0, sizeof(r));
    r.bufferOffset = (VkDeviceSize)off;
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.imageSubresource.layerCount = 1;
    r.imageExtent.width = w;
    r.imageExtent.height = h;
    r.imageExtent.depth = 1;
    p_vkCmdCopyBufferToImage(cb, g_stage_buf[frame_idx], img,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    img_barrier_mips(cb, img, 1u,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
}

static VkShaderModule make_shader(const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo ci;
    VkShaderModule m = VK_NULL_HANDLE;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = bytes;
    ci.pCode = code;
    p_vkCreateShaderModule(g_dev, &ci, NULL, &m);
    return m;
}

static VkDescriptorSet alloc_single_tex_ds(VkImageView view, VkSampler samp)
{
    VkDescriptorSetAllocateInfo ai;
    VkDescriptorSet ds = VK_NULL_HANDLE;
    VkDescriptorImageInfo ii;
    VkWriteDescriptorSet w;

    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = g_dp;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &g_dsl_tex;
    if (p_vkAllocateDescriptorSets(g_dev, &ai, &ds) != VK_SUCCESS)
        return VK_NULL_HANDLE;

    memset(&ii, 0, sizeof(ii));
    ii.sampler = samp;
    ii.imageView = view;
    ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    memset(&w, 0, sizeof(w));
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = ds;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    p_vkUpdateDescriptorSets(g_dev, 1, &w, 0, NULL);
    return ds;
}

static void destroy_tex(vk_tex *t)
{
    if (t->view) p_vkDestroyImageView(g_dev, t->view, NULL);
    if (t->img)  p_vkDestroyImage(g_dev, t->img, NULL);
    if (t->mem)  p_vkFreeMemory(g_dev, t->mem, NULL);
    memset(t, 0, sizeof(*t));
}

/* Sube textura y toda su cadena mipmap directamente en el CB activo. */
static int ensure_texture_async(VkCommandBuffer cb, int frame_idx, int idx)
{
    const mw_texture *src;
    vk_tex *dst;
    uint32_t w, h, levels, lvl;
    VkBufferImageCopy copies[MW_TEX_MIP_LEVELS];
    size_t saved_off;
    int first = 0;

    if (idx < 0 || idx >= MW_MAX_TEXTURES)
        return 0;
    src = &mw_textures[idx];
    if (!src->pixels || src->w == 0 || src->h == 0)
        return 0;
    dst = &g_textures[idx];
    if (dst->img && dst->initialized && dst->gen == src->generation)
        return 1;

    w = src->w > 256 ? 256u : (uint32_t)src->w;
    h = src->h > 256 ? 256u : (uint32_t)src->h;
    levels = 1u;
    if (!src->masked) {
        while (levels < MW_TEX_MIP_LEVELS &&
               src->mip[levels] &&
               src->mip_w[levels] > 0 && src->mip_h[levels] > 0) {
            levels++;
        }
    }

    if (!dst->img || dst->w != w || dst->h != h || dst->levels != levels) {
        if (dst->img) {
            p_vkDeviceWaitIdle(g_dev);
            destroy_tex(dst);
        }
        if (!create_image(w, h, levels, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT,
                          &dst->img, &dst->mem, &dst->view))
            return 0;
        dst->w = w;
        dst->h = h;
        dst->levels = levels;
        dst->ds = alloc_single_tex_ds(dst->view,
                                      src->masked ? g_samp_clamp
                                                  : (levels > 1u ? g_samp_repeat_mip
                                                                 : g_samp_repeat));
        first = 1;
    }

    saved_off = g_stage_off;
    for (lvl = 0; lvl < levels; ++lvl) {
        const u8 *pix = (lvl == 0) ? src->pixels : src->mip[lvl];
        uint32_t sw = (lvl == 0) ? (uint32_t)src->w : (uint32_t)src->mip_w[lvl];
        uint32_t lw = (lvl == 0) ? w : (uint32_t)src->mip_w[lvl];
        uint32_t lh = (lvl == 0) ? h : (uint32_t)src->mip_h[lvl];
        size_t bytes = (size_t)lw * (size_t)lh * 4u;
        size_t off = align_up_sz(g_stage_off, 4u);
        uint32_t x, y;
        u8 *out;

        if (!pix || off + bytes > VK_STAGE_SIZE) {
            g_stage_off = saved_off;
            return 0;
        }
        out = g_stage_map[frame_idx] + off;
        for (y = 0; y < lh; ++y) {
            for (x = 0; x < lw; ++x) {
                u8 p = pix[y * sw + x];
                u32 c = mw_pal_rgb[p];
                u8 *d = out + ((size_t)y * lw + x) * 4u;
                d[0] = (u8)((c >> 16) & 0xFFu);
                d[1] = (u8)((c >> 8) & 0xFFu);
                d[2] = (u8)(c & 0xFFu);
                d[3] = (u8)((src->masked && p == 0) ? 0u : 255u);
            }
        }
        memset(&copies[lvl], 0, sizeof(copies[lvl]));
        copies[lvl].bufferOffset = (VkDeviceSize)off;
        copies[lvl].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copies[lvl].imageSubresource.mipLevel = lvl;
        copies[lvl].imageSubresource.layerCount = 1;
        copies[lvl].imageExtent.width = lw;
        copies[lvl].imageExtent.height = lh;
        copies[lvl].imageExtent.depth = 1;
        g_stage_off = off + bytes;
    }

    img_barrier_mips(cb, dst->img, levels,
                     first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     first ? 0 : VK_ACCESS_SHADER_READ_BIT,
                     VK_ACCESS_TRANSFER_WRITE_BIT,
                     first ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
    p_vkCmdCopyBufferToImage(cb, g_stage_buf[frame_idx], dst->img,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, copies);
    img_barrier_mips(cb, dst->img, levels,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);

    dst->gen = src->generation;
    dst->initialized = 1;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Camera / batching                                                         */
/* ------------------------------------------------------------------------- */
static void camera_basis(const mw_camera *cam, mw_vec3 *r, mw_vec3 *u, mw_vec3 *f)
{
    if (cam->custom) {
        *r = cam->right; *u = cam->up; *f = cam->fwd;
        return;
    }
    {
        fx sy = fx_sin(cam->yaw), cy = fx_cos(cam->yaw);
        fx sp = fx_sin(cam->pitch), cp = fx_cos(cam->pitch);
        f->x = fx_mul(sy, cp); f->y = sp; f->z = fx_mul(cy, cp);
        r->x = cy; r->y = 0; r->z = -sy;
        u->x = -fx_mul(sp, sy); u->y = cp; u->z = -fx_mul(sp, cy);
    }
}

static void build_matrices(void)
{
    const float nearz = 1.0f;
    const float farz = 200000.0f;
    float focal = (g_cam.focal > 0) ? fxf(g_cam.focal) : (float)MW_FOCAL;
    float hw = nearz * ((float)MW_SCREEN_W * 0.5f) / focal;
    float hh = nearz * ((float)MW_SCREEN_H * 0.5f) / focal;
    float px = fxf(g_cam.x), py = fxf(g_cam.y), pz = fxf(g_cam.z);
    mw_vec3 r = g_cam_r, u = g_cam_u, f = g_cam_f;

    memset(g_proj_mat, 0, sizeof(g_proj_mat));
    g_proj_mat[0]  = nearz / hw;
    g_proj_mat[5]  = nearz / hh;
    g_proj_mat[10] = -farz / (farz - nearz);
    g_proj_mat[11] = -1.0f;
    g_proj_mat[14] = -(farz * nearz) / (farz - nearz);

    g_view_mat[0]  = fxf(r.x);  g_view_mat[4]  = fxf(r.y);  g_view_mat[8]  = fxf(r.z);
    g_view_mat[12] = -(g_view_mat[0]*px + g_view_mat[4]*py + g_view_mat[8]*pz);
    g_view_mat[1]  = fxf(u.x);  g_view_mat[5]  = fxf(u.y);  g_view_mat[9]  = fxf(u.z);
    g_view_mat[13] = -(g_view_mat[1]*px + g_view_mat[5]*py + g_view_mat[9]*pz);
    g_view_mat[2]  = -fxf(f.x); g_view_mat[6]  = -fxf(f.y); g_view_mat[10] = -fxf(f.z);
    g_view_mat[14] = -(g_view_mat[2]*px + g_view_mat[6]*py + g_view_mat[10]*pz);
    g_view_mat[3] = 0; g_view_mat[7] = 0; g_view_mat[11] = 0; g_view_mat[15] = 1;

    mat_mul4(g_mvp_mat, g_proj_mat, g_view_mat);

    memset(g_ortho_mvp, 0, sizeof(g_ortho_mvp));
    g_ortho_mvp[0]  = 2.0f / (float)MW_SCREEN_W;
    g_ortho_mvp[5]  = -2.0f / (float)MW_SCREEN_H;
    g_ortho_mvp[10] = 1.0f;
    g_ortho_mvp[12] = -1.0f;
    g_ortho_mvp[13] = 1.0f;
    g_ortho_mvp[15] = 1.0f;
}

static VkRect2D region_to_scissor(const mw_region *r, int *has_sc)
{
    VkRect2D sc;
    int x0, y0, x1, y1;
    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        *has_sc = 0;
        sc.offset.x = 0; sc.offset.y = 0;
        sc.extent = g_extent;
        return sc;
    }
    x0 = (r->minx * (int)g_extent.width) / MW_SCREEN_W;
    y0 = (r->miny * (int)g_extent.height) / MW_SCREEN_H;
    x1 = ((r->maxx + 1) * (int)g_extent.width + MW_SCREEN_W - 1) / MW_SCREEN_W;
    y1 = ((r->maxy + 1) * (int)g_extent.height + MW_SCREEN_H - 1) / MW_SCREEN_H;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)g_extent.width) x1 = (int)g_extent.width;
    if (y1 > (int)g_extent.height) y1 = (int)g_extent.height;
    *has_sc = 1;
    sc.offset.x = x0;
    sc.offset.y = y0;
    sc.extent.width = (x1 > x0) ? (uint32_t)(x1 - x0) : 0u;
    sc.extent.height = (y1 > y0) ? (uint32_t)(y1 - y0) : 0u;
    return sc;
}

static int scissor_eq(const VkRect2D *a, const VkRect2D *b)
{
    return a->offset.x == b->offset.x && a->offset.y == b->offset.y &&
           a->extent.width == b->extent.width && a->extent.height == b->extent.height;
}

static u8 portal_ref_for(const VkRect2D *sc)
{
    int i;
    for (i = 0; i < g_portal_count; ++i) {
        if (scissor_eq(&g_portal_rects[i], sc))
            return (u8)(i + 1);
    }
    if (g_portal_count < VK_MAX_PORTAL_MASKS) {
        g_portal_rects[g_portal_count] = *sc;
        return (u8)(++g_portal_count);
    }
    return 0;
}

static vk_vert *alloc_verts(int n, int tex, int pass, const mw_region *reg)
{
    int has_sc = 0;
    VkRect2D sc = region_to_scissor(reg, &has_sc);
    u8 pref = has_sc ? portal_ref_for(&sc) : 0;
    vk_vert *out;

    if (g_vert_count + n > VK_MAX_VERTS || g_run_count >= VK_MAX_RUNS)
        return NULL;

    if (g_run_count == 0 || g_cur_tex != tex || g_cur_pass != pass ||
        g_cur_has_sc != has_sc || g_cur_portal_ref != pref ||
        (has_sc && !scissor_eq(&g_cur_sc, &sc))) {
        vk_run *run = &g_runs[g_run_count++];
        run->first = g_vert_count;
        run->count = 0;
        run->texture = tex;
        run->pass = pass;
        run->has_scissor = has_sc;
        run->scissor = sc;
        run->portal_ref = pref;
        g_cur_tex = tex;
        g_cur_pass = pass;
        g_cur_has_sc = has_sc;
        g_cur_sc = sc;
        g_cur_portal_ref = pref;
    }
    out = &g_vbuf_map[g_frame][g_vert_count];
    g_vert_count += n;
    g_runs[g_run_count - 1].count += n;
    return out;
}

static void push_sky(void)
{
    float top[3], hor[3];
    fx sp, cp;
    float t, off, horizon;
    vk_vert *v;

    if (g_cam.space || mw_render_env_scene() == 2)
        return;
    sp = fx_sin(g_cam.pitch);
    cp = fx_cos(g_cam.pitch);
    if (cp < (FX_ONE / 16))
        cp = FX_ONE / 16;
    t = (float)sp / (float)cp;
    if (t > 3.0f) t = 3.0f;
    if (t < -3.0f) t = -3.0f;
    off = fxf(g_cam.focal) * t;
    horizon = (float)MW_SCREEN_H * 0.5f + off;
    if (horizon < 0.0f) horizon = 0.0f;
    if (horizon > (float)MW_SCREEN_H) horizon = (float)MW_SCREEN_H;

    pal_color(MW_PAL_SKY(15), top);
    pal_color(MW_PAL_SKY(0), hor);
    v = alloc_verts(12, -1, 0, NULL);
    if (!v)
        return;
    v[0] = (vk_vert){ 0, 0, 0.5f, 0,0, top[0], top[1], top[2], 0 };
    v[1] = (vk_vert){ (float)MW_SCREEN_W, 0, 0.5f, 0,0, top[0], top[1], top[2], 0 };
    v[2] = (vk_vert){ (float)MW_SCREEN_W, horizon, 0.5f, 0,0, hor[0], hor[1], hor[2], 0 };
    v[3] = v[0];
    v[4] = v[2];
    v[5] = (vk_vert){ 0, horizon, 0.5f, 0,0, hor[0], hor[1], hor[2], 0 };
    v[6]  = (vk_vert){ 0, horizon, 0.5f, 0,0, hor[0], hor[1], hor[2], 0 };
    v[7]  = (vk_vert){ (float)MW_SCREEN_W, horizon, 0.5f, 0,0, hor[0], hor[1], hor[2], 0 };
    v[8]  = (vk_vert){ (float)MW_SCREEN_W, (float)MW_SCREEN_H, 0.5f, 0,0, hor[0], hor[1], hor[2], 0 };
    v[9]  = v[6];
    v[10] = v[8];
    v[11] = (vk_vert){ 0, (float)MW_SCREEN_H, 0.5f, 0,0, hor[0], hor[1], hor[2], 0 };
}

/* ------------------------------------------------------------------------- */
/* Instancing MDL3 nativo                                                    */
/* ------------------------------------------------------------------------- */
static void instance_matrix(const mw_model_instance *in, float m[16])
{
    fx cy = fx_cos(in->yaw), sy = fx_sin(in->yaw);
    fx cp = fx_cos(in->pitch), sp = fx_sin(in->pitch);
    fx cr = fx_cos(in->roll), sr = fx_sin(in->roll);
    float sc = fxf(in->scale > 0 ? in->scale : FX_ONE);
    float r00 = fxf(cr), r01 = -fxf(sr);
    float r10 = fxf(fx_mul(cp, sr)), r11 = fxf(fx_mul(cp, cr)), r12 = -fxf(sp);
    float r20 = fxf(fx_mul(sp, sr)), r21 = fxf(fx_mul(sp, cr)), r22 = fxf(cp);
    float a00 = fxf(cy), a01 = fxf(sy), a10 = -fxf(sy), a11 = fxf(cy);

    m[0]  = (a00 * r00 + a01 * r20) * sc; m[1]  = r10 * sc;
    m[2]  = (a10 * r00 + a11 * r20) * sc; m[3]  = 0.0f;
    m[4]  = (a00 * r01 + a01 * r21) * sc; m[5]  = r11 * sc;
    m[6]  = (a10 * r01 + a11 * r21) * sc; m[7]  = 0.0f;
    m[8]  = (a01 * r22) * sc;             m[9]  = r12 * sc;
    m[10] = (a11 * r22) * sc;             m[11] = 0.0f;
    m[12] = fxf(in->pos.x);               m[13] = fxf(in->pos.y);
    m[14] = fxf(in->pos.z);               m[15] = 1.0f;
}

static vk_inst_meta *inst_get_meta(const mw_model_asset *m, int frame)
{
    int i, t;
    u32 mask = 0;
    mw_vec3 mn, mx, c, ext;

    for (i = 0; i < VK_META_CACHE; ++i) {
        if (g_meta_cache[i].model == m && g_meta_cache[i].frame == frame)
            return &g_meta_cache[i];
    }
    for (t = 0; t < (int)m->hdr->num_tris; ++t) {
        const mw_mdl_tri *tri = &m->tris[t];
        int tt = (tri->flags & MW_MDL_TRI_TEX) ? (int)tri->pad : (int)m->hdr->tex_id;
        if (tt >= 0 && tt < 32)
            mask |= (1u << tt);
    }
    mw_model_bounds(m, frame, FX_ONE, &mn, &mx);
    c = mw_vec3_scale(mw_vec3_add(mn, mx), FX_ONE / 2);
    ext = mw_vec3_sub(mx, c);

    i = g_meta_next;
    g_meta_next = (g_meta_next + 1) % VK_META_CACHE;
    g_meta_cache[i].model = m;
    g_meta_cache[i].frame = frame;
    g_meta_cache[i].tex_mask = mask;
    g_meta_cache[i].bound_r = mw_vec3_length(ext) + mw_vec3_length(c);
    return &g_meta_cache[i];
}

static int inst_find_or_build(const mw_model_asset *m, int frame, int tex)
{
    int i, oldest = 0;
    u32 stamp = 0xFFFFFFFFu;
    vk_inst_mesh *c;
    const mw_mdl_header *h = m->hdr;
    const mw_mdl_frame *fr;
    const mw_mdl_vert *vb;
    static float buf[16384 * 6];
    int t, n = 0, maxv;
    void *map = NULL;

    for (i = 0; i < VK_INST_CACHE; ++i) {
        if (g_inst_cache[i].model == m && g_inst_cache[i].frame == frame &&
            g_inst_cache[i].texture == tex && g_inst_cache[i].vbuf) {
            g_inst_cache[i].stamp = ++g_inst_stamp;
            return i;
        }
        if (g_inst_cache[i].stamp < stamp) {
            stamp = g_inst_cache[i].stamp;
            oldest = i;
        }
    }

    c = &g_inst_cache[oldest];
    if (c->vbuf) {
        p_vkDeviceWaitIdle(g_dev);
        p_vkDestroyBuffer(g_dev, c->vbuf, NULL);
        p_vkFreeMemory(g_dev, c->mem, NULL);
        memset(c, 0, sizeof(*c));
    }

    fr = &m->frames[frame];
    vb = m->verts + fr->first_vert;
    maxv = (int)h->num_tris * 3;
    if (maxv * 6 > (int)(sizeof(buf) / sizeof(buf[0])))
        return -1;
    for (t = 0; t < (int)h->num_tris; ++t) {
        const mw_mdl_tri *tri = &m->tris[t];
        int ttex = (tri->flags & MW_MDL_TRI_TEX) ? (int)tri->pad : (int)h->tex_id;
        int k;
        if (ttex != tex)
            continue;
        for (k = 0; k < 3; ++k) {
            const mw_mdl_vert *v = &vb[tri->v[k]];
            float *d = &buf[(size_t)n * 6];
            d[0] = fxf((fx)((s64)v->x * h->scale[0]));
            d[1] = fxf((fx)((s64)v->y * h->scale[1]));
            d[2] = fxf((fx)((s64)v->z * h->scale[2]));
            d[3] = (float)tri->u[k] / 16.0f / (float)mw_textures[tex].w;
            d[4] = (float)tri->v_tex[k] / 16.0f / (float)mw_textures[tex].h;
            d[5] = (float)v->light;
            ++n;
        }
    }
    if (!n)
        return -1;
    if (!create_buffer((VkDeviceSize)n * 6u * sizeof(float),
                       VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &c->vbuf, &c->mem))
        return -1;
    p_vkMapMemory(g_dev, c->mem, 0, VK_WHOLE_SIZE, 0, &map);
    memcpy(map, buf, (size_t)n * 6u * sizeof(float));
    p_vkUnmapMemory(g_dev, c->mem);
    c->model = m;
    c->frame = frame;
    c->texture = tex;
    c->verts = n;
    c->stamp = ++g_inst_stamp;
    return oldest;
}

static int vk_instances_draw(const mw_model_asset *m, int frame,
                             const mw_model_instance *inst, int count,
                             u8 shade, int texture)
{
    vk_inst_meta *meta;
    u32 tex_mask;
    uint32_t first_inst, visible = 0;
    int i, tex;

    (void)shade;
    if (!g_ready || !g_frame_fenced || !m || !m->hdr || count <= 0)
        return 0;
    if (frame < 0) frame = 0;
    if (frame >= (int)m->hdr->num_frames) frame = (int)m->hdr->num_frames - 1;

    meta = inst_get_meta(m, frame);
    tex_mask = (texture >= 0 && texture < 32) ? (1u << texture) : meta->tex_mask;
    if (!tex_mask)
        return 0;

    first_inst = g_inst_count;
    for (i = 0; i < count && g_inst_count < VK_MAX_INST_TOTAL; ++i) {
        fx scale = (inst[i].scale > 0) ? inst[i].scale : FX_ONE;
        if (!mw_render_sphere_visible(inst[i].pos.x, inst[i].pos.y, inst[i].pos.z,
                                      fx_mul(meta->bound_r, scale), 0))
            continue;
        instance_matrix(&inst[i], &g_inst_map[g_frame][g_inst_count * 16u]);
        g_inst_count++;
        visible++;
    }
    if (!visible)
        return 0;

    for (tex = 0; tex < MW_MAX_TEXTURES; ++tex) {
        int mi;
        if (!(tex_mask & (1u << tex)))
            continue;
        if (g_inst_run_count >= VK_MAX_INST_RUNS)
            break;
        mi = inst_find_or_build(m, frame, tex);
        if (mi < 0)
            continue;
        g_inst_runs[g_inst_run_count++] = (vk_inst_run){
            mi, tex, first_inst, visible
        };
        mw_stats.triangles += (u32)(g_inst_cache[mi].verts / 3) * visible;
        mw_stats.draw_calls++;
    }
    return (int)visible;
}

/* ------------------------------------------------------------------------- */
/* mw_render_backend                                                         */
/* ------------------------------------------------------------------------- */
static void vk_backend_begin(const mw_camera *cam)
{
    if (g_ready && !g_frame_fenced) {
        p_vkWaitForFences(g_dev, 1, &g_fence[g_frame], VK_TRUE, UINT64_MAX);
        g_frame_fenced = 1;
    }
    g_cam = *cam;
    if (g_cam.focal <= 0)
        g_cam.focal = FX(MW_FOCAL);
    camera_basis(&g_cam, &g_cam_r, &g_cam_u, &g_cam_f);
    build_matrices();
    g_run_count = 0;
    g_vert_count = 0;
    g_inst_run_count = 0;
    g_inst_count = 0;
    g_portal_count = 0;
    g_portal_quad_first = -1;
    g_cur_tex = -99;
    g_cur_pass = -1;
    g_cur_has_sc = 0;
    g_cur_portal_ref = 0;
    push_sky();
    /* Quad de cobertura total para escribir mascara stencil en portales. */
    if (g_vert_count + 6 <= VK_MAX_VERTS) {
        vk_vert *q = &g_vbuf_map[g_frame][g_vert_count];
        g_portal_quad_first = g_vert_count;
        q[0] = (vk_vert){ 0, 0, 0.0f, 0,0, 1,1,1, 0 };
        q[1] = (vk_vert){ (float)MW_SCREEN_W, 0, 0.0f, 0,0, 1,1,1, 0 };
        q[2] = (vk_vert){ (float)MW_SCREEN_W, (float)MW_SCREEN_H, 0.0f, 0,0, 1,1,1, 0 };
        q[3] = q[0]; q[4] = q[2];
        q[5] = (vk_vert){ 0, (float)MW_SCREEN_H, 0.0f, 0,0, 1,1,1, 0 };
        g_vert_count += 6;
    }
}

static void vk_backend_set_region(const mw_region *r)
{
    (void)r;
}

static void vk_backend_tri(const mw_vertex *a, const mw_vertex *b,
                           const mw_vertex *c, int texture,
                           const mw_region *region)
{
    const mw_vertex *in[3] = { a, b, c };
    const mw_texture *t;
    vk_vert *v;
    float inv_w, inv_h;
    int pass, i;

    if (!g_ready || !g_frame_fenced || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (texture < 0 || texture >= MW_MAX_TEXTURES)
        return;
    t = &mw_textures[texture];
    inv_w = (t->w > 0) ? (1.0f / (float)t->w) : 1.0f;
    inv_h = (t->h > 0) ? (1.0f / (float)t->h) : 1.0f;
    pass = (texture == MW_TEX_WATER) ? 3 : (t->masked ? 2 : 1);
    v = alloc_verts(3, texture, pass, region);
    if (!v)
        return;
    for (i = 0; i < 3; ++i) {
        float s = 0.08f + 0.92f * ((float)(in[i]->shade > 15 ? 15u : in[i]->shade) / 15.0f);
        v[i].x = fxf(in[i]->x);
        v[i].y = fxf(in[i]->y);
        v[i].z = fxf(in[i]->z);
        v[i].u = fxf(in[i]->u) * inv_w;
        v[i].v = fxf(in[i]->v) * inv_h;
        v[i].r = s; v[i].g = s; v[i].b = s;
        v[i].fog = (float)(in[i]->fog > 15 ? 15u : in[i]->fog) / 15.0f;
    }
}

static void vk_backend_billboard(fx x, fx y, fx z, fx w, fx h,
                                 int texture, u8 shade, u8 fog,
                                 const mw_region *region)
{
    float cx = fxf(x), cy = fxf(y) + fxf(h) * 0.5f, cz = fxf(z);
    float hw = fxf(w) * 0.5f, hh = fxf(h) * 0.5f;
    float rx = fxf(g_cam_r.x), ry = fxf(g_cam_r.y), rz = fxf(g_cam_r.z);
    float ux = fxf(g_cam_u.x), uy = fxf(g_cam_u.y), uz = fxf(g_cam_u.z);
    float s = 0.08f + 0.92f * ((float)(shade > 15 ? 15u : shade) / 15.0f);
    float fg = (float)(fog > 15 ? 15u : fog) / 15.0f;
    vk_vert *v;

    if (!g_ready || !g_frame_fenced)
        return;
    if (region && region->maxx < region->minx)
        return;
    v = alloc_verts(6, texture, 2, region);
    if (!v)
        return;
    v[0] = (vk_vert){ cx - rx*hw - ux*hh, cy - ry*hw - uy*hh, cz - rz*hw - uz*hh, 0,1, s,s,s, fg };
    v[1] = (vk_vert){ cx + rx*hw - ux*hh, cy + ry*hw - uy*hh, cz + rz*hw - uz*hh, 1,1, s,s,s, fg };
    v[2] = (vk_vert){ cx + rx*hw + ux*hh, cy + ry*hw + uy*hh, cz + rz*hw + uz*hh, 1,0, s,s,s, fg };
    v[3] = v[0];
    v[4] = v[2];
    v[5] = (vk_vert){ cx - rx*hw + ux*hh, cy - ry*hw + uy*hh, cz - rz*hw + uz*hh, 0,0, s,s,s, fg };
}

static void vk_backend_end(void)
{
}

static const mw_render_backend k_vk_backend = {
    vk_backend_begin,
    vk_backend_set_region,
    vk_backend_tri,
    vk_backend_billboard,
    vk_backend_end
};

/* ------------------------------------------------------------------------- */
/* Init / Swapchain / Pipelines                                              */
/* ------------------------------------------------------------------------- */
static int load_global(void)
{
    g_vk_dll = LoadLibraryA("vulkan-1.dll");
    if (!g_vk_dll)
        return 0;
    p_vkGetInstanceProcAddr =
        (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g_vk_dll, "vkGetInstanceProcAddr");
    if (!p_vkGetInstanceProcAddr)
        return 0;
#define LOAD_G(fn) p_##fn = (PFN_##fn)p_vkGetInstanceProcAddr(NULL, #fn); if (!p_##fn) return 0;
    VK_GLOBAL_FUNCS(LOAD_G)
#undef LOAD_G
    return 1;
}

static void destroy_swapchain_resources(void)
{
    uint32_t i;
    for (i = 0; i < g_swap_count; ++i) {
        if (g_fbs[i]) p_vkDestroyFramebuffer(g_dev, g_fbs[i], NULL);
        if (g_swap_views[i]) p_vkDestroyImageView(g_dev, g_swap_views[i], NULL);
        g_fbs[i] = VK_NULL_HANDLE;
        g_swap_views[i] = VK_NULL_HANDLE;
    }
    g_swap_count = 0;
    if (g_depth_view) { p_vkDestroyImageView(g_dev, g_depth_view, NULL); g_depth_view = VK_NULL_HANDLE; }
    if (g_depth_img)  { p_vkDestroyImage(g_dev, g_depth_img, NULL); g_depth_img = VK_NULL_HANDLE; }
    if (g_depth_mem)  { p_vkFreeMemory(g_dev, g_depth_mem, NULL); g_depth_mem = VK_NULL_HANDLE; }
    if (g_swap)       { p_vkDestroySwapchainKHR(g_dev, g_swap, NULL); g_swap = VK_NULL_HANDLE; }
    g_have_last_img = 0;
}

static int create_swapchain_resources(void)
{
    VkSurfaceCapabilitiesKHR caps;
    VkPresentModeKHR pmodes[16];
    uint32_t npmodes = 16, i;
    VkPresentModeKHR pm = VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainCreateInfoKHR swci;
    RECT rc;

    GetClientRect(g_hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0)
        return 0;
    g_sw = (uint32_t)rc.right;
    g_sh = (uint32_t)rc.bottom;

    p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_phys, g_surf, &caps);
    g_extent = (caps.currentExtent.width != UINT32_MAX)
                   ? caps.currentExtent
                   : (VkExtent2D){ g_sw, g_sh };
    if (g_extent.width == 0 || g_extent.height == 0)
        return 0;
    g_sw = g_extent.width;
    g_sh = g_extent.height;

    p_vkGetPhysicalDeviceSurfacePresentModesKHR(g_phys, g_surf, &npmodes, pmodes);
    if (!g_vsync) {
        for (i = 0; i < npmodes; ++i)
            if (pmodes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) { pm = pmodes[i]; break; }
        for (i = 0; i < npmodes; ++i)
            if (pmodes[i] == VK_PRESENT_MODE_MAILBOX_KHR) { pm = pmodes[i]; break; }
    }
    g_swap_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && g_swap_count > caps.maxImageCount)
        g_swap_count = caps.maxImageCount;
    if (g_swap_count > VK_MAX_SWAP) g_swap_count = VK_MAX_SWAP;

    memset(&swci, 0, sizeof(swci));
    swci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swci.surface = g_surf;
    swci.minImageCount = g_swap_count;
    swci.imageFormat = g_swap_fmt;
    swci.imageColorSpace = g_swap_cs;
    swci.imageExtent = g_extent;
    swci.imageArrayLayers = 1;
    swci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    swci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swci.preTransform = caps.currentTransform;
    swci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    swci.presentMode = pm;
    swci.clipped = VK_TRUE;
    if (p_vkCreateSwapchainKHR(g_dev, &swci, NULL, &g_swap) != VK_SUCCESS)
        return 0;

    p_vkGetSwapchainImagesKHR(g_dev, g_swap, &g_swap_count, NULL);
    if (g_swap_count > VK_MAX_SWAP) g_swap_count = VK_MAX_SWAP;
    p_vkGetSwapchainImagesKHR(g_dev, g_swap, &g_swap_count, g_swap_imgs);
    for (i = 0; i < g_swap_count; ++i) {
        VkImageViewCreateInfo vi;
        memset(&vi, 0, sizeof(vi));
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = g_swap_imgs[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = g_swap_fmt;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = 1;
        vi.subresourceRange.layerCount = 1;
        if (p_vkCreateImageView(g_dev, &vi, NULL, &g_swap_views[i]) != VK_SUCCESS)
            return 0;
    }

    if (!create_image(g_extent.width, g_extent.height, 1u, g_depth_fmt,
                      VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                      g_has_stencil ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                    : VK_IMAGE_ASPECT_DEPTH_BIT,
                      &g_depth_img, &g_depth_mem, &g_depth_view))
        return 0;

    for (i = 0; i < g_swap_count; ++i) {
        VkImageView views[2] = { g_swap_views[i], g_depth_view };
        VkFramebufferCreateInfo fbi;
        memset(&fbi, 0, sizeof(fbi));
        fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbi.renderPass = g_rp;
        fbi.attachmentCount = 2;
        fbi.pAttachments = views;
        fbi.width = g_extent.width;
        fbi.height = g_extent.height;
        fbi.layers = 1;
        if (p_vkCreateFramebuffer(g_dev, &fbi, NULL, &g_fbs[i]) != VK_SUCCESS)
            return 0;
    }
    return 1;
}

static int recreate_swapchain(void)
{
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0)
        return 0;
    p_vkDeviceWaitIdle(g_dev);
    destroy_swapchain_resources();
    if (!create_swapchain_resources())
        return 0;
    g_need_resize = 0;
    return 1;
}

static int create_pipelines(void)
{
    VkShaderModule wv = make_shader(g_spv_world_vert, sizeof(g_spv_world_vert));
    VkShaderModule wf = make_shader(g_spv_world_frag, sizeof(g_spv_world_frag));
    VkShaderModule wav = make_shader(g_spv_water_vert, sizeof(g_spv_water_vert));
    VkShaderModule waf = make_shader(g_spv_water_frag, sizeof(g_spv_water_frag));
    VkShaderModule iv = make_shader(g_spv_inst_vert, sizeof(g_spv_inst_vert));
    VkShaderModule ifg = make_shader(g_spv_inst_frag, sizeof(g_spv_inst_frag));
    VkShaderModule hv = make_shader(g_spv_hud_vert, sizeof(g_spv_hud_vert));
    VkShaderModule hf = make_shader(g_spv_hud_frag, sizeof(g_spv_hud_frag));
    VkVertexInputBindingDescription bind, ibind[2];
    VkVertexInputAttributeDescription attr[4], iattr[7];
    VkPipelineVertexInputStateCreateInfo vi, vi_inst, vi_empty;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds_off, ds_on, ds_ro, ds_st_write, ds_on_st, ds_ro_st;
    VkStencilOpState st_write, st_test;
    VkPipelineColorBlendAttachmentState cb_off, cb_none, cb_on;
    VkPipelineColorBlendStateCreateInfo cbs_off, cbs_none, cbs_on;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkDynamicState dyn_st[3] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                 VK_DYNAMIC_STATE_STENCIL_REFERENCE };
    VkPipelineDynamicStateCreateInfo dyns, dyns_st;
    VkPipelineShaderStageCreateInfo st[2];
    VkGraphicsPipelineCreateInfo pi;
    int ok = 1;

    if (!wv || !wf || !wav || !waf || !iv || !ifg || !hv || !hf)
        return 0;

    memset(&bind, 0, sizeof(bind));
    bind.binding = 0; bind.stride = sizeof(vk_vert); bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    attr[0] = (VkVertexInputAttributeDescription){ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 };
    attr[1] = (VkVertexInputAttributeDescription){ 1, 0, VK_FORMAT_R32G32_SFLOAT, 12 };
    attr[2] = (VkVertexInputAttributeDescription){ 2, 0, VK_FORMAT_R32G32B32_SFLOAT, 20 };
    attr[3] = (VkVertexInputAttributeDescription){ 3, 0, VK_FORMAT_R32_SFLOAT, 32 };
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 4; vi.pVertexAttributeDescriptions = attr;

    ibind[0] = (VkVertexInputBindingDescription){ 0, 6u * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX };
    ibind[1] = (VkVertexInputBindingDescription){ 1, 16u * sizeof(float), VK_VERTEX_INPUT_RATE_INSTANCE };
    iattr[0] = (VkVertexInputAttributeDescription){ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 };
    iattr[1] = (VkVertexInputAttributeDescription){ 1, 0, VK_FORMAT_R32G32_SFLOAT, 12 };
    iattr[2] = (VkVertexInputAttributeDescription){ 2, 0, VK_FORMAT_R32_SFLOAT, 20 };
    iattr[3] = (VkVertexInputAttributeDescription){ 3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 };
    iattr[4] = (VkVertexInputAttributeDescription){ 4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16 };
    iattr[5] = (VkVertexInputAttributeDescription){ 5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32 };
    iattr[6] = (VkVertexInputAttributeDescription){ 6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48 };
    memset(&vi_inst, 0, sizeof(vi_inst));
    vi_inst.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi_inst.vertexBindingDescriptionCount = 2; vi_inst.pVertexBindingDescriptions = ibind;
    vi_inst.vertexAttributeDescriptionCount = 7; vi_inst.pVertexAttributeDescriptions = iattr;

    memset(&vi_empty, 0, sizeof(vi_empty));
    vi_empty.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1; vp.scissorCount = 1;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    memset(&st_write, 0, sizeof(st_write));
    st_write.failOp = VK_STENCIL_OP_REPLACE;
    st_write.passOp = VK_STENCIL_OP_REPLACE;
    st_write.depthFailOp = VK_STENCIL_OP_REPLACE;
    st_write.compareOp = VK_COMPARE_OP_ALWAYS;
    st_write.compareMask = 0xFFu;
    st_write.writeMask = 0xFFu;
    st_write.reference = 1u;

    memset(&st_test, 0, sizeof(st_test));
    st_test.failOp = VK_STENCIL_OP_KEEP;
    st_test.passOp = VK_STENCIL_OP_KEEP;
    st_test.depthFailOp = VK_STENCIL_OP_KEEP;
    st_test.compareOp = VK_COMPARE_OP_EQUAL;
    st_test.compareMask = 0xFFu;
    st_test.writeMask = 0x00u;
    st_test.reference = 1u;

    memset(&ds_off, 0, sizeof(ds_off));
    ds_off.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds_on = ds_off;
    ds_on.depthTestEnable = VK_TRUE;
    ds_on.depthWriteEnable = VK_TRUE;
    ds_on.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    ds_ro = ds_on;
    ds_ro.depthWriteEnable = VK_FALSE;

    ds_st_write = ds_off;
    ds_st_write.stencilTestEnable = g_has_stencil ? VK_TRUE : VK_FALSE;
    ds_st_write.front = st_write; ds_st_write.back = st_write;

    ds_on_st = ds_on;
    ds_on_st.stencilTestEnable = g_has_stencil ? VK_TRUE : VK_FALSE;
    ds_on_st.front = st_test; ds_on_st.back = st_test;

    ds_ro_st = ds_ro;
    ds_ro_st.stencilTestEnable = g_has_stencil ? VK_TRUE : VK_FALSE;
    ds_ro_st.front = st_test; ds_ro_st.back = st_test;

    memset(&cb_off, 0, sizeof(cb_off));
    cb_off.colorWriteMask = 0xFu;
    cb_none = cb_off;
    cb_none.colorWriteMask = 0u;
    cb_on = cb_off;
    cb_on.blendEnable = VK_TRUE;
    cb_on.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cb_on.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cb_on.colorBlendOp = VK_BLEND_OP_ADD;
    cb_on.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cb_on.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    cb_on.alphaBlendOp = VK_BLEND_OP_ADD;

    memset(&cbs_off, 0, sizeof(cbs_off));
    cbs_off.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cbs_off.attachmentCount = 1; cbs_off.pAttachments = &cb_off;
    cbs_none = cbs_off; cbs_none.pAttachments = &cb_none;
    cbs_on = cbs_off; cbs_on.pAttachments = &cb_on;

    memset(&dyns, 0, sizeof(dyns));
    dyns.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyns.dynamicStateCount = 2; dyns.pDynamicStates = dyn;

    memset(&dyns_st, 0, sizeof(dyns_st));
    dyns_st.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyns_st.dynamicStateCount = 3; dyns_st.pDynamicStates = dyn_st;

    memset(st, 0, sizeof(st));
    st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].pName = "main";
    st[1] = st[0]; st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;

    memset(&pi, 0, sizeof(pi));
    pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pi.stageCount = 2; pi.pStages = st;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDynamicState = &dyns;
    pi.renderPass = g_rp;

    st[0].module = wv; st[1].module = wf;
    pi.pVertexInputState = &vi;
    pi.layout = g_pl_world;
    pi.pDepthStencilState = &ds_off;
    pi.pColorBlendState = &cbs_off;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_sky) != VK_SUCCESS)
        ok = 0;

    pi.pDepthStencilState = &ds_on;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_world) != VK_SUCCESS)
        ok = 0;

    pi.pDynamicState = &dyns_st;
    pi.pDepthStencilState = &ds_st_write;
    pi.pColorBlendState = &cbs_none;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_stencil) != VK_SUCCESS)
        ok = 0;

    pi.pDepthStencilState = &ds_on_st;
    pi.pColorBlendState = &cbs_off;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_world_st) != VK_SUCCESS)
        ok = 0;

    st[0].module = wav; st[1].module = waf;
    pi.layout = g_pl_water;
    pi.pDynamicState = &dyns;
    pi.pDepthStencilState = &ds_ro;
    pi.pColorBlendState = &cbs_on;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_water) != VK_SUCCESS)
        ok = 0;

    pi.pDynamicState = &dyns_st;
    pi.pDepthStencilState = &ds_ro_st;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_water_st) != VK_SUCCESS)
        ok = 0;

    st[0].module = iv; st[1].module = ifg;
    pi.pVertexInputState = &vi_inst;
    pi.layout = g_pl_inst;
    pi.pDynamicState = &dyns;
    pi.pDepthStencilState = &ds_on;
    pi.pColorBlendState = &cbs_off;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_inst) != VK_SUCCESS)
        ok = 0;

    st[0].module = hv; st[1].module = hf;
    pi.pVertexInputState = &vi_empty;
    pi.layout = g_pl_hud;
    pi.pDepthStencilState = &ds_off;
    pi.pColorBlendState = &cbs_off;
    if (p_vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL, &g_pipe_hud) != VK_SUCCESS)
        ok = 0;

    p_vkDestroyShaderModule(g_dev, wv, NULL);
    p_vkDestroyShaderModule(g_dev, wf, NULL);
    p_vkDestroyShaderModule(g_dev, wav, NULL);
    p_vkDestroyShaderModule(g_dev, waf, NULL);
    p_vkDestroyShaderModule(g_dev, iv, NULL);
    p_vkDestroyShaderModule(g_dev, ifg, NULL);
    p_vkDestroyShaderModule(g_dev, hv, NULL);
    p_vkDestroyShaderModule(g_dev, hf, NULL);
    return ok;
}

int mw_vk_init(void *hwnd, int vsync)
{
    VkApplicationInfo ai;
    VkInstanceCreateInfo ici;
    const char *iexts[2] = { VK_KHR_SURFACE_EXTENSION_NAME,
                             VK_KHR_WIN32_SURFACE_EXTENSION_NAME };
    VkWin32SurfaceCreateInfoKHR sci;
    uint32_t ndev = 0, i, j, qcount = 0;
    VkPhysicalDevice devs[8];
    VkPhysicalDeviceProperties props;
    VkQueueFamilyProperties qprops[16];
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci;
    const char *dexts[1] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dci;
    VkSurfaceFormatKHR fmts[32];
    uint32_t nfmts = 32;

    if (g_ready)
        return 1;
    g_hwnd = (HWND)hwnd;
    g_vsync = vsync;
    if (!load_global())
        return 0;

    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    ai.pApplicationName = "Dulcelina3D";
    ai.pEngineName = "Dulcelina3D";
    ai.apiVersion = VK_API_VERSION_1_1;

    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &ai;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = iexts;
    if (p_vkCreateInstance(&ici, NULL, &g_inst) != VK_SUCCESS)
        return 0;

#define LOAD_I(fn) p_##fn = (PFN_##fn)p_vkGetInstanceProcAddr(g_inst, #fn); if (!p_##fn) goto fail;
    VK_INST_FUNCS(LOAD_I)
#undef LOAD_I

    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hinstance = GetModuleHandleA(NULL);
    sci.hwnd = g_hwnd;
    if (p_vkCreateWin32SurfaceKHR(g_inst, &sci, NULL, &g_surf) != VK_SUCCESS)
        goto fail;

    p_vkEnumeratePhysicalDevices(g_inst, &ndev, NULL);
    if (ndev == 0)
        goto fail;
    if (ndev > 8) ndev = 8;
    p_vkEnumeratePhysicalDevices(g_inst, &ndev, devs);
    g_phys = VK_NULL_HANDLE;
    {
        int best_score = -1;
        for (i = 0; i < ndev; ++i) {
            int score = 1;
            qcount = 16;
            p_vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qcount, qprops);
            p_vkGetPhysicalDeviceProperties(devs[i], &props);
            if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 3;
            else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 2;
            for (j = 0; j < qcount; ++j) {
                VkBool32 sup = VK_FALSE;
                p_vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], j, g_surf, &sup);
                if ((qprops[j].queueFlags & VK_QUEUE_GRAPHICS_BIT) && sup) {
                    if (score > best_score) {
                        best_score = score;
                        g_phys = devs[i];
                        g_qfam = j;
                        snprintf(g_device_name, sizeof(g_device_name), "%s", props.deviceName);
                        snprintf(g_version, sizeof(g_version), "Vulkan %u.%u.%u",
                                 VK_VERSION_MAJOR(props.apiVersion),
                                 VK_VERSION_MINOR(props.apiVersion),
                                 VK_VERSION_PATCH(props.apiVersion));
                    }
                    break;
                }
            }
        }
    }
    if (!g_phys)
        goto fail;
    p_vkGetPhysicalDeviceMemoryProperties(g_phys, &g_mem_props);

    memset(&qci, 0, sizeof(qci));
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = g_qfam;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    memset(&dci, 0, sizeof(dci));
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dexts;
    if (p_vkCreateDevice(g_phys, &dci, NULL, &g_dev) != VK_SUCCESS)
        goto fail;

#define LOAD_D(fn) p_##fn = (PFN_##fn)p_vkGetDeviceProcAddr(g_dev, #fn); if (!p_##fn) goto fail;
    VK_DEV_FUNCS(LOAD_D)
#undef LOAD_D
    p_vkGetDeviceQueue(g_dev, g_qfam, 0, &g_queue);

    p_vkGetPhysicalDeviceSurfaceFormatsKHR(g_phys, g_surf, &nfmts, fmts);
    g_swap_fmt = fmts[0].format;
    g_swap_cs = fmts[0].colorSpace;
    for (i = 0; i < nfmts; ++i) {
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM ||
            fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            g_swap_fmt = fmts[i].format;
            g_swap_cs = fmts[i].colorSpace;
            break;
        }
    }

    /* Preferir formatos con stencil para mascaras de portal nativas. */
    {
        VkFormat cands[4] = {
            VK_FORMAT_D24_UNORM_S8_UINT,
            VK_FORMAT_D32_SFLOAT_S8_UINT,
            VK_FORMAT_D32_SFLOAT,
            VK_FORMAT_D16_UNORM
        };
        g_depth_fmt = VK_FORMAT_D32_SFLOAT;
        g_has_stencil = 0;
        for (i = 0; i < 4; ++i) {
            VkFormatProperties fp;
            p_vkGetPhysicalDeviceFormatProperties(g_phys, cands[i], &fp);
            if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                g_depth_fmt = cands[i];
                g_has_stencil = (cands[i] == VK_FORMAT_D24_UNORM_S8_UINT ||
                                 cands[i] == VK_FORMAT_D32_SFLOAT_S8_UINT);
                break;
            }
        }
    }

    {
        VkAttachmentDescription att[2];
        VkAttachmentReference cref, dref;
        VkSubpassDescription sp;
        VkSubpassDependency dep;
        VkRenderPassCreateInfo rpi;
        memset(att, 0, sizeof(att));
        att[0].format = g_swap_fmt;
        att[0].samples = VK_SAMPLE_COUNT_1_BIT;
        att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        att[1].format = g_depth_fmt;
        att[1].samples = VK_SAMPLE_COUNT_1_BIT;
        att[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att[1].stencilLoadOp = g_has_stencil ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        cref = (VkAttachmentReference){ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        dref = (VkAttachmentReference){ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        memset(&sp, 0, sizeof(sp));
        sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sp.colorAttachmentCount = 1; sp.pColorAttachments = &cref;
        sp.pDepthStencilAttachment = &dref;
        memset(&dep, 0, sizeof(dep));
        dep.srcSubpass = VK_SUBPASS_EXTERNAL; dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        memset(&rpi, 0, sizeof(rpi));
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpi.attachmentCount = 2; rpi.pAttachments = att;
        rpi.subpassCount = 1; rpi.pSubpasses = &sp;
        rpi.dependencyCount = 1; rpi.pDependencies = &dep;
        if (p_vkCreateRenderPass(g_dev, &rpi, NULL, &g_rp) != VK_SUCCESS)
            goto fail;
    }

    if (!create_swapchain_resources())
        goto fail;

    {
        VkSamplerCreateInfo si;
        memset(&si, 0, sizeof(si));
        si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter = VK_FILTER_NEAREST;
        si.minFilter = VK_FILTER_NEAREST;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        if (p_vkCreateSampler(g_dev, &si, NULL, &g_samp_repeat) != VK_SUCCESS)
            goto fail;

        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.maxLod = (float)(MW_TEX_MIP_LEVELS - 1);
        if (p_vkCreateSampler(g_dev, &si, NULL, &g_samp_repeat_mip) != VK_SUCCESS)
            goto fail;

        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.maxLod = 0.0f;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (p_vkCreateSampler(g_dev, &si, NULL, &g_samp_clamp) != VK_SUCCESS)
            goto fail;
    }

    {
        VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                            1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
        VkDescriptorSetLayoutBinding bh[2] = {
            { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL },
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL }
        };
        VkDescriptorSetLayoutCreateInfo li;
        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64 };
        VkDescriptorPoolCreateInfo dpi;
        memset(&li, 0, sizeof(li));
        li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        li.bindingCount = 1; li.pBindings = &b0;
        if (p_vkCreateDescriptorSetLayout(g_dev, &li, NULL, &g_dsl_tex) != VK_SUCCESS)
            goto fail;
        li.bindingCount = 2; li.pBindings = bh;
        if (p_vkCreateDescriptorSetLayout(g_dev, &li, NULL, &g_dsl_hud) != VK_SUCCESS)
            goto fail;
        memset(&dpi, 0, sizeof(dpi));
        dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpi.maxSets = 64;
        dpi.poolSizeCount = 1; dpi.pPoolSizes = &ps;
        if (p_vkCreateDescriptorPool(g_dev, &dpi, NULL, &g_dp) != VK_SUCCESS)
            goto fail;
    }

    {
        VkPushConstantRange pcr_w = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                      0, sizeof(vk_world_pc) };
        VkPushConstantRange pcr_wa = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                       0, sizeof(vk_water_pc) };
        VkPushConstantRange pcr_in = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                       0, sizeof(vk_inst_pc) };
        VkPipelineLayoutCreateInfo pli;
        memset(&pli, 0, sizeof(pli));
        pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pli.setLayoutCount = 1; pli.pSetLayouts = &g_dsl_tex;
        pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr_w;
        if (p_vkCreatePipelineLayout(g_dev, &pli, NULL, &g_pl_world) != VK_SUCCESS)
            goto fail;
        pli.pPushConstantRanges = &pcr_wa;
        if (p_vkCreatePipelineLayout(g_dev, &pli, NULL, &g_pl_water) != VK_SUCCESS)
            goto fail;
        pli.pPushConstantRanges = &pcr_in;
        if (p_vkCreatePipelineLayout(g_dev, &pli, NULL, &g_pl_inst) != VK_SUCCESS)
            goto fail;
        pli.pSetLayouts = &g_dsl_hud;
        pli.pushConstantRangeCount = 0; pli.pPushConstantRanges = NULL;
        if (p_vkCreatePipelineLayout(g_dev, &pli, NULL, &g_pl_hud) != VK_SUCCESS)
            goto fail;
    }

    if (!create_pipelines())
        goto fail;

    {
        VkCommandPoolCreateInfo cpi;
        VkCommandBufferAllocateInfo cbai;
        VkCommandBuffer cbs[VK_FRAMES_IN_FLIGHT + 1];
        VkSemaphoreCreateInfo smi;
        VkFenceCreateInfo fi;
        memset(&cpi, 0, sizeof(cpi));
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = g_qfam;
        if (p_vkCreateCommandPool(g_dev, &cpi, NULL, &g_cpool) != VK_SUCCESS)
            goto fail;
        memset(&cbai, 0, sizeof(cbai));
        cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbai.commandPool = g_cpool;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = VK_FRAMES_IN_FLIGHT + 1;
        if (p_vkAllocateCommandBuffers(g_dev, &cbai, cbs) != VK_SUCCESS)
            goto fail;
        for (i = 0; i < VK_FRAMES_IN_FLIGHT; ++i)
            g_cmd[i] = cbs[i];
        g_upload_cmd = cbs[VK_FRAMES_IN_FLIGHT];

        memset(&smi, 0, sizeof(smi));
        smi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        memset(&fi, 0, sizeof(fi));
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        for (i = 0; i < VK_FRAMES_IN_FLIGHT; ++i) {
            p_vkCreateSemaphore(g_dev, &smi, NULL, &g_sem_acq[i]);
            p_vkCreateSemaphore(g_dev, &smi, NULL, &g_sem_done[i]);
            p_vkCreateFence(g_dev, &fi, NULL, &g_fence[i]);
        }
    }

    for (i = 0; i < VK_FRAMES_IN_FLIGHT; ++i) {
        if (!create_buffer((VkDeviceSize)VK_MAX_VERTS * sizeof(vk_vert),
                           VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           &g_vbuf[i], &g_vbuf_mem[i]))
            goto fail;
        p_vkMapMemory(g_dev, g_vbuf_mem[i], 0, VK_WHOLE_SIZE, 0, (void **)&g_vbuf_map[i]);

        if (!create_buffer((VkDeviceSize)VK_MAX_INST_TOTAL * 16u * sizeof(float),
                           VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           &g_inst_buf[i], &g_inst_mem[i]))
            goto fail;
        p_vkMapMemory(g_dev, g_inst_mem[i], 0, VK_WHOLE_SIZE, 0, (void **)&g_inst_map[i]);

        if (!create_buffer(VK_STAGE_SIZE,
                           VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           &g_stage_buf[i], &g_stage_mem[i]))
            goto fail;
        p_vkMapMemory(g_dev, g_stage_mem[i], 0, VK_WHOLE_SIZE, 0, (void **)&g_stage_map[i]);
    }

    {
        if (!create_image(1, 1, 1u, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT,
                          &g_white_tex.img, &g_white_tex.mem, &g_white_tex.view))
            goto fail;
        g_white_tex.ds = alloc_single_tex_ds(g_white_tex.view, g_samp_clamp);

        if (!create_image(256, 1, 1u, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT,
                          &g_pal_tex.img, &g_pal_tex.mem, &g_pal_tex.view))
            goto fail;

        if (!create_image(MW_SCREEN_W, MW_SCREEN_H, 1u, VK_FORMAT_R8_UNORM,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT,
                          &g_hud_idx_tex.img, &g_hud_idx_tex.mem, &g_hud_idx_tex.view))
            goto fail;

        {
            VkDescriptorSetAllocateInfo ai;
            VkDescriptorImageInfo ii[2];
            VkWriteDescriptorSet w[2];
            memset(&ai, 0, sizeof(ai));
            ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            ai.descriptorPool = g_dp;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &g_dsl_hud;
            p_vkAllocateDescriptorSets(g_dev, &ai, &g_hud_ds);
            ii[0] = (VkDescriptorImageInfo){ g_samp_clamp, g_hud_idx_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            ii[1] = (VkDescriptorImageInfo){ g_samp_clamp, g_pal_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            memset(w, 0, sizeof(w));
            w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[0].dstSet = g_hud_ds; w[0].dstBinding = 0; w[0].descriptorCount = 1;
            w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii[0];
            w[1] = w[0]; w[1].dstBinding = 1; w[1].pImageInfo = &ii[1];
            p_vkUpdateDescriptorSets(g_dev, 2, w, 0, NULL);
        }
    }

    g_frame = 0;
    g_frame_fenced = 0;
    g_pal_uploaded = 0;
    g_hud_initialized = 0;
    g_white_tex.initialized = 0;
    mw_render_set_backend(&k_vk_backend);
    mw_model_set_instance_backend(vk_instances_draw);
    mw_render_set_caps(MW_CAP_HARDWARE | MW_CAP_SHADERS | MW_CAP_WATER_SHADER |
                       MW_CAP_UNDERWATER);
    mw_render_set_backend_name("VULKAN 1.1 SPIR-V");
    g_ready = 1;
    return 1;

fail:
    mw_vk_shutdown();
    return 0;
}

static void render_and_submit(int present)
{
    int fi = g_frame;
    VkCommandBuffer cb = g_cmd[fi];
    uint32_t img_idx = 0;
    VkResult res;
    int i, p;
    VkCommandBufferBeginInfo bi;
    VkRenderPassBeginInfo rbi;
    VkClearValue clears[2];
    VkViewport vp;
    VkRect2D sc_full;
    VkDeviceSize off = 0;
    VkSubmitInfo si;
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkPresentInfoKHR pri;

    if (!g_ready)
        return;

    if (g_need_resize) {
        if (!recreate_swapchain())
            return;
    }

    if (!g_frame_fenced) {
        p_vkWaitForFences(g_dev, 1, &g_fence[fi], VK_TRUE, UINT64_MAX);
        g_frame_fenced = 1;
    }

    res = p_vkAcquireNextImageKHR(g_dev, g_swap, UINT64_MAX, g_sem_acq[fi],
                                  VK_NULL_HANDLE, &img_idx);
    if (res == VK_ERROR_OUT_OF_DATE_KHR) {
        recreate_swapchain();
        return;
    }
    if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR)
        return;
    p_vkResetFences(g_dev, 1, &g_fence[fi]);
    g_frame_fenced = 0;
    g_last_img_idx = img_idx;
    g_have_last_img = 1;

    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    p_vkResetCommandBuffer(cb, 0);
    p_vkBeginCommandBuffer(cb, &bi);

    /* Subidas asincronas en el propio CB antes de iniciar el render pass. */
    g_stage_off = 0;
    if (!g_white_tex.initialized) {
        u8 white[4] = { 255, 255, 255, 255 };
        stage_upload_async(cb, fi, g_white_tex.img, 1, 1, white, 4, 1);
        g_white_tex.initialized = 1;
    }
    if (!g_pal_uploaded) {
        u8 pal[256 * 4];
        for (i = 0; i < 256; ++i) {
            u32 c = mw_pal_rgb[i];
            pal[i*4+0] = (u8)((c >> 16) & 0xFFu);
            pal[i*4+1] = (u8)((c >> 8) & 0xFFu);
            pal[i*4+2] = (u8)(c & 0xFFu);
            pal[i*4+3] = (i == MW_HUD_TRANSPARENT) ? 0u : 255u;
        }
        stage_upload_async(cb, fi, g_pal_tex.img, 256, 1, pal, sizeof(pal), 1);
        g_pal_uploaded = 1;
    }
    for (i = 0; i < g_run_count; ++i) {
        if (g_runs[i].texture >= 0)
            ensure_texture_async(cb, fi, g_runs[i].texture);
    }
    for (i = 0; i < g_inst_run_count; ++i)
        ensure_texture_async(cb, fi, g_inst_runs[i].texture);
    stage_upload_async(cb, fi, g_hud_idx_tex.img, MW_SCREEN_W, MW_SCREEN_H,
                       mw_fb, MW_SCREEN_W * MW_SCREEN_H, !g_hud_initialized);
    g_hud_initialized = 1;

    memset(clears, 0, sizeof(clears));
    clears[0].color.float32[3] = 1.0f;
    clears[1].depthStencil.depth = 1.0f;
    clears[1].depthStencil.stencil = 0u;

    memset(&rbi, 0, sizeof(rbi));
    rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rbi.renderPass = g_rp;
    rbi.framebuffer = g_fbs[img_idx];
    rbi.renderArea.extent = g_extent;
    rbi.clearValueCount = 2;
    rbi.pClearValues = clears;
    p_vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);

    vp = (VkViewport){ 0.0f, 0.0f, (float)g_extent.width, (float)g_extent.height, 0.0f, 1.0f };
    sc_full = (VkRect2D){ {0, 0}, g_extent };
    p_vkCmdSetViewport(cb, 0, 1, &vp);
    p_vkCmdSetScissor(cb, 0, 1, &sc_full);
    p_vkCmdBindVertexBuffers(cb, 0, 1, &g_vbuf[fi], &off);

    /* Escribe mascara stencil unica (1..N) para cada region de portal activa. */
    if (g_has_stencil && g_portal_count > 0 && g_portal_quad_first >= 0) {
        vk_world_pc spc;
        memset(&spc, 0, sizeof(spc));
        memcpy(spc.uMVP, g_ortho_mvp, sizeof(spc.uMVP));
        memcpy(spc.uView, g_ident, sizeof(spc.uView));
        p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipe_stencil);
        p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  g_pl_world, 0, 1, &g_white_tex.ds, 0, NULL);
        p_vkCmdPushConstants(cb, g_pl_world,
                             VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                             0, sizeof(spc), &spc);
        for (p = 0; p < g_portal_count; ++p) {
            p_vkCmdSetScissor(cb, 0, 1, &g_portal_rects[p]);
            p_vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK,
                                       (uint32_t)(p + 1));
            p_vkCmdDraw(cb, 6u, 1u, (uint32_t)g_portal_quad_first, 0u);
        }
    }

    {
        int scene = mw_render_env_scene();
        int under = mw_render_env_underwater();
        float fogc[3];
        float tsec = (float)(mw_render_env_tick() & 0xFFFFFFu) * 0.001f;
        int phase;
        {
            u8 fo = mw_render_fog_color();
            pal_color(under ? MW_PAL_RAMP(MW_HUE_TEAL, 4)
                            : (fo ? fo :
                               (scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX)),
                      fogc);
        }

        /* Dos pasadas: 0 = cielo + opacos + billboards + instancing; 1 = agua. */
        for (phase = 0; phase < 2; ++phase) {
            for (i = 0; i < g_run_count; ++i) {
                const vk_run *r = &g_runs[i];
                int use_st = (g_has_stencil && r->portal_ref > 0u);
                if (r->count <= 0)
                    continue;
                if (phase == 0 && r->pass == 3)
                    continue;
                if (phase == 1 && r->pass != 3)
                    continue;
                p_vkCmdSetScissor(cb, 0, 1, r->has_scissor ? &r->scissor : &sc_full);
                if (r->pass == 0) {
                    vk_world_pc pc;
                    memset(&pc, 0, sizeof(pc));
                    memcpy(pc.uMVP, g_ortho_mvp, sizeof(pc.uMVP));
                    memcpy(pc.uView, g_ident, sizeof(pc.uView));
                    pc.uExtra[1] = 1.0f;
                    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipe_sky);
                    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                              g_pl_world, 0, 1, &g_white_tex.ds, 0, NULL);
                    p_vkCmdPushConstants(cb, g_pl_world,
                                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                         0, sizeof(pc), &pc);
                    p_vkCmdDraw(cb, (uint32_t)r->count, 1, (uint32_t)r->first, 0);
                } else if (r->pass == 3) {
                    vk_water_pc pc;
                    VkDescriptorSet ds = (r->texture >= 0 && g_textures[r->texture].ds)
                                             ? g_textures[r->texture].ds : g_white_tex.ds;
                    memcpy(pc.uMVP, g_mvp_mat, sizeof(pc.uMVP));
                    memcpy(pc.uView, g_view_mat, sizeof(pc.uView));
                    pc.uFogColor[0] = fogc[0]; pc.uFogColor[1] = fogc[1];
                    pc.uFogColor[2] = fogc[2]; pc.uFogColor[3] = 1.0f;
                    pc.uParams[0] = tsec;
                    pc.uParams[1] = under ? 1.0f : 0.0f;
                    pc.uParams[2] = under ? 0.5f : 0.0f;
                    pc.uParams[3] = under ? 18.0f : 1.0f;
                    pc.uCamPos[0] = fxf(g_cam.x);
                    pc.uCamPos[1] = fxf(g_cam.y);
                    pc.uCamPos[2] = fxf(g_cam.z);
                    pc.uCamPos[3] = 0.0f;
                    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                        use_st ? g_pipe_water_st : g_pipe_water);
                    if (use_st)
                        p_vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK,
                                                   (uint32_t)r->portal_ref);
                    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                              g_pl_water, 0, 1, &ds, 0, NULL);
                    p_vkCmdPushConstants(cb, g_pl_water,
                                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                         0, sizeof(pc), &pc);
                    p_vkCmdDraw(cb, (uint32_t)r->count, 1, (uint32_t)r->first, 0);
                } else {
                    vk_world_pc pc;
                    VkDescriptorSet ds = (r->texture >= 0 && g_textures[r->texture].ds)
                                             ? g_textures[r->texture].ds : g_white_tex.ds;
                    memcpy(pc.uMVP, g_mvp_mat, sizeof(pc.uMVP));
                    memcpy(pc.uView, g_view_mat, sizeof(pc.uView));
                    pc.uFogColor[0] = fogc[0]; pc.uFogColor[1] = fogc[1];
                    pc.uFogColor[2] = fogc[2]; pc.uFogColor[3] = 1.0f;
                    pc.uFogParams[0] = 1.0f;
                    pc.uFogParams[1] = under ? 0.5f : 0.0f;
                    pc.uFogParams[2] = under ? 18.0f : 1.0f;
                    pc.uFogParams[3] = under ? 1.0f : 0.0f;
                    pc.uExtra[0] = (r->pass == 2) ? 1.0f : 0.0f;
                    pc.uExtra[1] = 1.0f;
                    pc.uExtra[2] = 0.0f; pc.uExtra[3] = 0.0f;
                    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                        use_st ? g_pipe_world_st : g_pipe_world);
                    if (use_st)
                        p_vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK,
                                                   (uint32_t)r->portal_ref);
                    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                              g_pl_world, 0, 1, &ds, 0, NULL);
                    p_vkCmdPushConstants(cb, g_pl_world,
                                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                         0, sizeof(pc), &pc);
                    p_vkCmdDraw(cb, (uint32_t)r->count, 1, (uint32_t)r->first, 0);
                }
            }

            if (phase == 0 && g_inst_run_count > 0) {
                vk_inst_pc ipc;
                memcpy(ipc.uMVP, g_mvp_mat, sizeof(ipc.uMVP));
                memcpy(ipc.uView, g_view_mat, sizeof(ipc.uView));
                ipc.uFogColor[0] = fogc[0]; ipc.uFogColor[1] = fogc[1];
                ipc.uFogColor[2] = fogc[2]; ipc.uFogColor[3] = 1.0f;
                if (under) {
                    ipc.uFogParams[0] = 1.0f; ipc.uFogParams[1] = 0.5f;
                    ipc.uFogParams[2] = 18.0f; ipc.uFogParams[3] = 0.0f;
                } else if (scene == 5) {
                    ipc.uFogParams[0] = 1.0f; ipc.uFogParams[1] = 30.0f;
                    ipc.uFogParams[2] = 80.0f; ipc.uFogParams[3] = 0.0f;
                } else {
                    ipc.uFogParams[0] = 0.0f; ipc.uFogParams[1] = 0.0f;
                    ipc.uFogParams[2] = 1.0f; ipc.uFogParams[3] = 0.0f;
                }
                p_vkCmdSetScissor(cb, 0, 1, &sc_full);
                p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipe_inst);
                p_vkCmdPushConstants(cb, g_pl_inst,
                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                     0, sizeof(ipc), &ipc);
                for (i = 0; i < g_inst_run_count; ++i) {
                    const vk_inst_run *ir = &g_inst_runs[i];
                    const vk_inst_mesh *mesh = &g_inst_cache[ir->mesh_idx];
                    VkBuffer vbs[2] = { mesh->vbuf, g_inst_buf[fi] };
                    VkDeviceSize offs[2] = { 0, 0 };
                    VkDescriptorSet ds = (ir->texture >= 0 && g_textures[ir->texture].ds)
                                             ? g_textures[ir->texture].ds : g_white_tex.ds;
                    p_vkCmdBindVertexBuffers(cb, 0, 2, vbs, offs);
                    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                              g_pl_inst, 0, 1, &ds, 0, NULL);
                    p_vkCmdDraw(cb, (uint32_t)mesh->verts, ir->inst_count,
                                0u, ir->first_inst);
                }
                p_vkCmdBindVertexBuffers(cb, 0, 1, &g_vbuf[fi], &off);
            }
        }
    }

    p_vkCmdSetScissor(cb, 0, 1, &sc_full);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipe_hud);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              g_pl_hud, 0, 1, &g_hud_ds, 0, NULL);
    p_vkCmdDraw(cb, 3, 1, 0, 0);

    p_vkCmdEndRenderPass(cb);
    p_vkEndCommandBuffer(cb);

    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &g_sem_acq[fi];
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g_sem_done[fi];
    p_vkQueueSubmit(g_queue, 1, &si, g_fence[fi]);

    if (present) {
        memset(&pri, 0, sizeof(pri));
        pri.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pri.waitSemaphoreCount = 1;
        pri.pWaitSemaphores = &g_sem_done[fi];
        pri.swapchainCount = 1;
        pri.pSwapchains = &g_swap;
        pri.pImageIndices = &img_idx;
        res = p_vkQueuePresentKHR(g_queue, &pri);
        if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR)
            g_need_resize = 1;
    }

    g_frame = (g_frame + 1) % VK_FRAMES_IN_FLIGHT;
}

void mw_vk_present(void)
{
    render_and_submit(1);
}

void mw_vk_resize(void)
{
    if (g_ready)
        g_need_resize = 1;
}

int mw_vk_screenshot(const char *path)
{
    VkBuffer rb = VK_NULL_HANDLE;
    VkDeviceMemory rm = VK_NULL_HANDLE;
    u8 *map = NULL;
    VkDeviceSize sz;
    VkCommandBufferBeginInfo bi;
    VkBufferImageCopy reg;
    VkSubmitInfo si;
    FILE *f;
    uint32_t x, y;
    int is_bgra;

    if (!g_ready || !path)
        return 0;
    render_and_submit(1);
    if (!g_have_last_img)
        return 0;
    p_vkDeviceWaitIdle(g_dev);

    sz = (VkDeviceSize)g_extent.width * (VkDeviceSize)g_extent.height * 4u;
    if (!create_buffer(sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &rb, &rm))
        return 0;
    p_vkMapMemory(g_dev, rm, 0, VK_WHOLE_SIZE, 0, (void **)&map);

    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    p_vkResetCommandBuffer(g_upload_cmd, 0);
    p_vkBeginCommandBuffer(g_upload_cmd, &bi);
    img_barrier_mips(g_upload_cmd, g_swap_imgs[g_last_img_idx], 1u,
                     VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_ACCESS_MEMORY_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
    memset(&reg, 0, sizeof(reg));
    reg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    reg.imageSubresource.layerCount = 1;
    reg.imageExtent.width = g_extent.width;
    reg.imageExtent.height = g_extent.height;
    reg.imageExtent.depth = 1;
    p_vkCmdCopyImageToBuffer(g_upload_cmd, g_swap_imgs[g_last_img_idx],
                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &reg);
    img_barrier_mips(g_upload_cmd, g_swap_imgs[g_last_img_idx], 1u,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
    p_vkEndCommandBuffer(g_upload_cmd);

    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &g_upload_cmd;
    p_vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
    p_vkDeviceWaitIdle(g_dev);

    f = fopen(path, "wb");
    if (!f) {
        p_vkUnmapMemory(g_dev, rm);
        p_vkDestroyBuffer(g_dev, rb, NULL);
        p_vkFreeMemory(g_dev, rm, NULL);
        return 0;
    }
    fprintf(f, "P6\n%u %u\n255\n", g_extent.width, g_extent.height);
    is_bgra = (g_swap_fmt == VK_FORMAT_B8G8R8A8_UNORM ||
               g_swap_fmt == VK_FORMAT_B8G8R8A8_SRGB);
    for (y = 0; y < g_extent.height; ++y) {
        for (x = 0; x < g_extent.width; ++x) {
            const u8 *p = map + ((size_t)y * g_extent.width + x) * 4u;
            u8 rgb[3];
            rgb[0] = is_bgra ? p[2] : p[0];
            rgb[1] = p[1];
            rgb[2] = is_bgra ? p[0] : p[2];
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    p_vkUnmapMemory(g_dev, rm);
    p_vkDestroyBuffer(g_dev, rb, NULL);
    p_vkFreeMemory(g_dev, rm, NULL);
    return 1;
}

void mw_vk_redraw(void)
{
    if (g_ready)
        render_and_submit(1);
}

void mw_vk_shutdown(void)
{
    uint32_t i;
    if (g_dev && p_vkDeviceWaitIdle)
        p_vkDeviceWaitIdle(g_dev);
    mw_model_set_instance_backend(MW_NULL);
    mw_render_set_backend(NULL);
    if (g_dev) {
        for (i = 0; i < VK_INST_CACHE; ++i) {
            if (g_inst_cache[i].vbuf) p_vkDestroyBuffer(g_dev, g_inst_cache[i].vbuf, NULL);
            if (g_inst_cache[i].mem)  p_vkFreeMemory(g_dev, g_inst_cache[i].mem, NULL);
            memset(&g_inst_cache[i], 0, sizeof(g_inst_cache[i]));
        }
        for (i = 0; i < MW_MAX_TEXTURES; ++i)
            destroy_tex(&g_textures[i]);
        destroy_tex(&g_white_tex);
        destroy_tex(&g_pal_tex);
        destroy_tex(&g_hud_idx_tex);
        for (i = 0; i < VK_FRAMES_IN_FLIGHT; ++i) {
            if (g_vbuf_map[i] && g_vbuf_mem[i]) p_vkUnmapMemory(g_dev, g_vbuf_mem[i]);
            if (g_vbuf[i]) p_vkDestroyBuffer(g_dev, g_vbuf[i], NULL);
            if (g_vbuf_mem[i]) p_vkFreeMemory(g_dev, g_vbuf_mem[i], NULL);
            if (g_inst_map[i] && g_inst_mem[i]) p_vkUnmapMemory(g_dev, g_inst_mem[i]);
            if (g_inst_buf[i]) p_vkDestroyBuffer(g_dev, g_inst_buf[i], NULL);
            if (g_inst_mem[i]) p_vkFreeMemory(g_dev, g_inst_mem[i], NULL);
            if (g_stage_map[i] && g_stage_mem[i]) p_vkUnmapMemory(g_dev, g_stage_mem[i]);
            if (g_stage_buf[i]) p_vkDestroyBuffer(g_dev, g_stage_buf[i], NULL);
            if (g_stage_mem[i]) p_vkFreeMemory(g_dev, g_stage_mem[i], NULL);
            if (g_sem_acq[i]) p_vkDestroySemaphore(g_dev, g_sem_acq[i], NULL);
            if (g_sem_done[i]) p_vkDestroySemaphore(g_dev, g_sem_done[i], NULL);
            if (g_fence[i]) p_vkDestroyFence(g_dev, g_fence[i], NULL);
        }
        if (g_cpool) p_vkDestroyCommandPool(g_dev, g_cpool, NULL);
        if (g_pipe_sky) p_vkDestroyPipeline(g_dev, g_pipe_sky, NULL);
        if (g_pipe_stencil) p_vkDestroyPipeline(g_dev, g_pipe_stencil, NULL);
        if (g_pipe_world) p_vkDestroyPipeline(g_dev, g_pipe_world, NULL);
        if (g_pipe_world_st) p_vkDestroyPipeline(g_dev, g_pipe_world_st, NULL);
        if (g_pipe_water) p_vkDestroyPipeline(g_dev, g_pipe_water, NULL);
        if (g_pipe_water_st) p_vkDestroyPipeline(g_dev, g_pipe_water_st, NULL);
        if (g_pipe_inst) p_vkDestroyPipeline(g_dev, g_pipe_inst, NULL);
        if (g_pipe_hud) p_vkDestroyPipeline(g_dev, g_pipe_hud, NULL);
        if (g_pl_world) p_vkDestroyPipelineLayout(g_dev, g_pl_world, NULL);
        if (g_pl_water) p_vkDestroyPipelineLayout(g_dev, g_pl_water, NULL);
        if (g_pl_inst) p_vkDestroyPipelineLayout(g_dev, g_pl_inst, NULL);
        if (g_pl_hud) p_vkDestroyPipelineLayout(g_dev, g_pl_hud, NULL);
        if (g_dp) p_vkDestroyDescriptorPool(g_dev, g_dp, NULL);
        if (g_dsl_tex) p_vkDestroyDescriptorSetLayout(g_dev, g_dsl_tex, NULL);
        if (g_dsl_hud) p_vkDestroyDescriptorSetLayout(g_dev, g_dsl_hud, NULL);
        if (g_samp_repeat) p_vkDestroySampler(g_dev, g_samp_repeat, NULL);
        if (g_samp_repeat_mip) p_vkDestroySampler(g_dev, g_samp_repeat_mip, NULL);
        if (g_samp_clamp) p_vkDestroySampler(g_dev, g_samp_clamp, NULL);
        destroy_swapchain_resources();
        if (g_rp) p_vkDestroyRenderPass(g_dev, g_rp, NULL);
        p_vkDestroyDevice(g_dev, NULL);
        g_dev = NULL;
    }
    if (g_inst) {
        if (g_surf) p_vkDestroySurfaceKHR(g_inst, g_surf, NULL);
        p_vkDestroyInstance(g_inst, NULL);
        g_inst = NULL;
    }
    if (g_vk_dll) {
        FreeLibrary(g_vk_dll);
        g_vk_dll = NULL;
    }
    memset(g_meta_cache, 0, sizeof(g_meta_cache));
    memset(g_vbuf, 0, sizeof(g_vbuf));
    memset(g_vbuf_mem, 0, sizeof(g_vbuf_mem));
    memset(g_vbuf_map, 0, sizeof(g_vbuf_map));
    memset(g_inst_buf, 0, sizeof(g_inst_buf));
    memset(g_inst_mem, 0, sizeof(g_inst_mem));
    memset(g_inst_map, 0, sizeof(g_inst_map));
    memset(g_stage_buf, 0, sizeof(g_stage_buf));
    memset(g_stage_mem, 0, sizeof(g_stage_mem));
    memset(g_stage_map, 0, sizeof(g_stage_map));
    memset(g_sem_acq, 0, sizeof(g_sem_acq));
    memset(g_sem_done, 0, sizeof(g_sem_done));
    memset(g_fence, 0, sizeof(g_fence));
    g_ready = 0;
}

int mw_vk_ready(void) { return g_ready; }
const char *mw_vk_renderer_name(void) { return g_device_name; }
const char *mw_vk_version(void) { return g_version; }
