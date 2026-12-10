#pragma once

#include "gx2_vk.h"
#include <map>

namespace gx2vk {

// Where the frame goes in the output image: around it, the frame's edge pixels repeat to the image's edges.
struct UpscaleArea {
    VkExtent2D target{}; // the whole output image
    VkOffset2D origin{};
    VkExtent2D extent{}; // the frame, scaled
};

class SpatialUpscale {
public:
    VkImageView prepare(Image& source, VkFormat output_format);
    // Filtered when the frame is scaled, copied as it is otherwise.
    void record(VkCommandBuffer cb, VkImageView source, VkExtent2D source_extent, VkImageView output,
                VkFormat output_format, const UpscaleArea& area, bool antialias) const;
    void shutdown();

private:
    VkDescriptorSetLayout m_set = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
    std::map<VkFormat, VkPipeline> m_pipelines;
};

// The HUD of a first-person frame on its own: every pixel the HUD draws changed between `scene` (the frame before
// the HUD) and `shown` (the finished frame) keeps its colour, the rest turns transparent. Premultiplied alpha.
class HudExtract {
public:
    // Both images: same size and format, sampled, sRGB bytes (UNORM ones need a mutable format). False: unsupported.
    bool prepare(Image& shown, Image& scene, VkFormat output_format);
    // After prepare(): the `extent` rectangle at `origin` of the frames into `output` (colour attachment layout).
    void record(VkCommandBuffer cb, VkOffset2D origin, VkExtent2D extent, VkImageView output,
                VkFormat output_format) const;
    void shutdown();

private:
    VkDescriptorSetLayout m_set = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkImageView m_shown = VK_NULL_HANDLE, m_scene = VK_NULL_HANDLE;
    std::map<VkFormat, VkPipeline> m_pipelines;
};

} // namespace gx2vk
