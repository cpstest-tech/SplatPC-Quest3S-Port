#pragma once

#include "gx2_vk.h"
#include <map>

namespace gx2vk {

class SpatialUpscale {
public:
    VkImageView prepare(Image& source, VkFormat output_format);
    void record(VkCommandBuffer cb, VkImageView source, VkExtent2D source_extent, VkImageView output,
                VkFormat output_format, VkExtent2D output_extent, bool antialias) const;
    void shutdown();

private:
    VkDescriptorSetLayout m_set = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
    std::map<VkFormat, VkPipeline> m_pipelines;
};

} // namespace gx2vk
