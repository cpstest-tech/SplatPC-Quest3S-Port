// gx2_vr_hud.cpp - the TV image before its HUD (gx2_vr_hud.h).
#include "gx2_vr_hud.h"
#include "gx2_weather.h"
#include "vk/gx2_render_vk_state.h"
#include "vk/gx2_vk.h"
#include "../../hooks/vr_first_person.h"
#include <cstdint>

namespace gx2vrhud {
namespace {

gx2vk::Image s_scene;   // the TV image just before the HUD
gx2vk::Image s_encoded; // the same, converted like the scan-out copy
VkImage s_source = VK_NULL_HANDLE;
uint64_t s_checked_frame = UINT64_MAX; // the HUD start was handled this frame
uint64_t s_scene_frame = UINT64_MAX;   // s_scene holds this frame's scene

bool ensure(gx2vk::Image& image, uint32_t width, uint32_t height, VkFormat format) {
    if (image.image && image.desc.width == width && image.desc.height == height && image.desc.format == format)
        return true;
    gx2vk::destroy_image(image);
    gx2vk::ImageDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    // The headset samples sRGB bytes held in UNORM images through an sRGB view.
    if (format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_B8G8R8A8_UNORM)
        desc.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    return gx2vk::create_image(image, desc);
}

} // namespace

void before_draw() {
    const uint64_t frame = gx2vk::present_count();
    if (frame == s_checked_frame || !gx2weather::vr_hud_active()) return;
    s_checked_frame = frame;
    if (!rbrew_vr::options().hud_layer) return;
    gx2vk::Image& tv = gx2r::state().framebuffer.colors[0]->image;
    if (!ensure(s_scene, tv.desc.width, tv.desc.height, tv.desc.format)) return;
    gx2r::end_rendering();
    VkCommandBuffer cb = gx2vk::cmd();
    gx2vk::barrier_if_dirty();
    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {tv.desc.width, tv.desc.height, 1};
    vkCmdCopyImage(cb, tv.image, VK_IMAGE_LAYOUT_GENERAL, s_scene.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    gx2vk::note_gpu_write(s_scene);
    s_source = tv.image;
    s_scene_frame = frame;
}

gx2vk::Image* scene_for(gx2vk::Image& tv, gx2vk::Image& shown) {
    if (s_scene_frame != gx2vk::present_count() || s_source != tv.image) return nullptr;
    s_scene_frame = UINT64_MAX;
    if (shown.desc.format == s_scene.desc.format) return &s_scene;
    // The scan-out copy converted the TV image (an sRGB-encoding blit): the scene gets the same conversion.
    if (!ensure(s_encoded, s_scene.desc.width, s_scene.desc.height, shown.desc.format)) return nullptr;
    gx2r::end_rendering();
    VkCommandBuffer cb = gx2vk::cmd();
    gx2vk::barrier_if_dirty();
    VkImageBlit blit{};
    blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = blit.dstOffsets[1] = {int32_t(s_scene.desc.width), int32_t(s_scene.desc.height), 1};
    vkCmdBlitImage(cb, s_scene.image, VK_IMAGE_LAYOUT_GENERAL, s_encoded.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                   VK_FILTER_NEAREST);
    gx2vk::note_gpu_write(s_encoded);
    return &s_encoded;
}

} // namespace gx2vrhud
