#include "gx2_vk_upscale.h"
#include "gx2_vk_shader.h"

namespace gx2vk {
namespace {
constexpr char kVertex[] = R"(#version 450
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr char kFragment[] = R"(#version 450
layout(set = 0, binding = 0) uniform sampler2D frame;
layout(push_constant) uniform Scale { vec2 source_extent; vec2 inverse_output_extent; float antialias; } scale;
layout(location = 0) out vec4 color;

vec3 sample_frame(vec2 p, vec2 texel) {
    return texture(frame, clamp(p, vec2(0.5), scale.source_extent - 0.5) * texel).rgb;
}

void main() {
    vec2 texel = 1.0 / vec2(textureSize(frame, 0));
    vec2 p = gl_FragCoord.xy * scale.inverse_output_extent * scale.source_extent;
    vec3 center = sample_frame(p, texel);
    vec3 left = sample_frame(p + vec2(-1, 0), texel);
    vec3 right = sample_frame(p + vec2(1, 0), texel);
    vec3 top = sample_frame(p + vec2(0, -1), texel);
    vec3 bottom = sample_frame(p + vec2(0, 1), texel);
    vec3 low = min(center, min(min(left, right), min(top, bottom)));
    vec3 high = max(center, max(max(left, right), max(top, bottom)));
    vec3 average = (left + right + top + bottom) * 0.25;
    float detail_gain = 0.35;
    if (scale.antialias > 0.0) {
        const vec3 weights = vec3(0.299, 0.587, 0.114);
        // Absolute channel differences catch boundaries between inks with similar luminance.
        float contrast = dot(high - low, weights);
        float threshold = max(0.025, 0.1 * dot(high, weights));
        float dx = dot(abs(right - left), weights);
        float dy = dot(abs(bottom - top), weights);
        float diagonal = 2.0 * min(dx, dy) / max(dx + dy, 0.001);
        // Diagonal edges blend towards their neighbors. Straight edges and flat areas keep the original filter.
        float edge = smoothstep(threshold, 2.0 * threshold, contrast) * smoothstep(0.25, 0.8, diagonal);
        detail_gain = mix(detail_gain, -0.5, edge);
    }
    color = vec4(clamp(center + (center - average) * detail_gain, low, high), 1.0);
}
)";

VkPipeline make_pipeline(VkPipelineLayout layout, VkFormat format) {
    const VkShaderModule vs = shader_module(VK_SHADER_STAGE_VERTEX_BIT, kVertex);
    const VkShaderModule fs = shader_module(VK_SHADER_STAGE_FRAGMENT_BIT, kFragment);
    if (!vs || !fs) return VK_NULL_HANDLE;
    const VkPipelineShaderStageCreateInfo stages[] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main"},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main"}};
    VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState rgba{};
    rgba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &rgba;
    const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = states;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    return vkCreateGraphicsPipelines(device(), pipeline_cache(), 1, &info, nullptr, &pipeline) == VK_SUCCESS
               ? pipeline
               : VK_NULL_HANDLE;
}
} // namespace

VkImageView SpatialUpscale::prepare(Image& source, VkFormat output_format) {
    // The scanout bytes are sRGB, including in the UNORM transfer images.
    if (!caps().push_descriptor || !vkCmdPushDescriptorSetKHR || !(source.desc.usage & VK_IMAGE_USAGE_SAMPLED_BIT) ||
        (output_format != VK_FORMAT_R8G8B8A8_SRGB && output_format != VK_FORMAT_B8G8R8A8_SRGB))
        return VK_NULL_HANDLE;
    const VkFormat paired_unorm =
        output_format == VK_FORMAT_R8G8B8A8_SRGB ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_B8G8R8A8_UNORM;
    if (source.desc.format != output_format &&
        (source.desc.format != paired_unorm || !(source.desc.flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT)))
        return VK_NULL_HANDLE;
    if (!format_supports(output_format,
                         VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT))
        return VK_NULL_HANDLE;
    if (!m_set) {
        const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                                   VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
        set.bindingCount = 1;
        set.pBindings = &binding;
        if (vkCreateDescriptorSetLayout(device(), &set, nullptr, &m_set) != VK_SUCCESS) return VK_NULL_HANDLE;
        const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 5 * sizeof(float)};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &m_set;
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &range;
        if (vkCreatePipelineLayout(device(), &layout, nullptr, &m_layout) != VK_SUCCESS) {
            shutdown();
            return VK_NULL_HANDLE;
        }
        VkSamplerCreateInfo linear{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        linear.magFilter = linear.minFilter = VK_FILTER_LINEAR;
        linear.addressModeU = linear.addressModeV = linear.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        m_sampler = sampler(linear);
    }
    if (!m_sampler) return VK_NULL_HANDLE;
    const auto [pipeline, added] = m_pipelines.try_emplace(output_format);
    if (added) pipeline->second = make_pipeline(m_layout, output_format);
    if (!pipeline->second) return VK_NULL_HANDLE;
    ViewDesc view;
    view.format = output_format;
    return image_view(source, view);
}

void SpatialUpscale::record(VkCommandBuffer cb, VkImageView source, VkExtent2D source_extent, VkImageView output,
                            VkFormat output_format, VkExtent2D output_extent, bool antialias) const {
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = output;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {{0, 0}, output_extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    vkCmdBeginRendering(cb, &rendering);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.at(output_format));
    const VkViewport viewport{0, 0, float(output_extent.width), float(output_extent.height), 0, 1};
    vkCmdSetViewport(cb, 0, 1, &viewport);
    vkCmdSetScissor(cb, 0, 1, &rendering.renderArea);
    const float scale[] = {float(source_extent.width), float(source_extent.height), 1.0f / viewport.width,
                           1.0f / viewport.height, antialias ? 1.0f : 0.0f};
    vkCmdPushConstants(cb, m_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(scale), scale);
    const VkDescriptorImageInfo image{m_sampler, source, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &write);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
}

void SpatialUpscale::shutdown() {
    for (const auto& [format, pipeline] : m_pipelines)
        if (pipeline) vkDestroyPipeline(device(), pipeline, nullptr);
    if (m_layout) vkDestroyPipelineLayout(device(), m_layout, nullptr);
    if (m_set) vkDestroyDescriptorSetLayout(device(), m_set, nullptr);
    *this = {};
}

} // namespace gx2vk
