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
layout(push_constant) uniform Scale {
    vec2 source_extent;
    vec2 inverse_output_extent;
    vec2 origin;
    float antialias;
    float filtered;
} scale;
layout(location = 0) out vec4 color;

vec3 sample_frame(vec2 p, vec2 texel) {
    return texture(frame, clamp(p, vec2(0.5), scale.source_extent - 0.5) * texel).rgb;
}

void main() {
    vec2 texel = 1.0 / vec2(textureSize(frame, 0));
    // Outside the frame's rectangle the clamp repeats its edge pixels.
    vec2 p = (gl_FragCoord.xy - scale.origin) * scale.inverse_output_extent * scale.source_extent;
    vec3 center = sample_frame(p, texel);
    if (scale.filtered == 0.0) {
        color = vec4(center, 1.0);
        return;
    }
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

constexpr char kHudFragment[] = R"(#version 450
layout(set = 0, binding = 0) uniform sampler2D shown_frame;
layout(set = 0, binding = 1) uniform sampler2D scene_frame;
layout(push_constant) uniform Crop { ivec2 origin; } crop;
layout(location = 0) out vec4 color;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy) + crop.origin;
    vec3 shown = texelFetch(shown_frame, p, 0).rgb;
    vec3 scene = texelFetch(scene_frame, p, 0).rgb;
    if (all(equal(shown, scene))) {
        color = vec4(0.0);
        return;
    }
    // Compared close to display encoding, so dark HUD parts count as much as bright ones.
    vec3 change = abs(sqrt(shown) - sqrt(scene));
    float alpha = smoothstep(0.0, 0.06, max(change.r, max(change.g, change.b)));
    color = vec4(shown * alpha, alpha);
}
)";

VkPipeline make_pipeline(VkPipelineLayout layout, VkFormat format, const char* fragment) {
    const VkShaderModule vs = shader_module(VK_SHADER_STAGE_VERTEX_BIT, kVertex);
    const VkShaderModule fs = shader_module(VK_SHADER_STAGE_FRAGMENT_BIT, fragment);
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

// One push-descriptor set of `images` combined samplers, read by the fragment stage, and `push_bytes` of constants.
bool make_layout(uint32_t images, uint32_t push_bytes, VkDescriptorSetLayout& set_layout, VkPipelineLayout& layout) {
    VkDescriptorSetLayoutBinding bindings[2]{};
    for (uint32_t i = 0; i < images; ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    set.bindingCount = images;
    set.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(device(), &set, nullptr, &set_layout) != VK_SUCCESS) return false;
    const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, push_bytes};
    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.setLayoutCount = 1;
    info.pSetLayouts = &set_layout;
    info.pushConstantRangeCount = 1;
    info.pPushConstantRanges = &range;
    return vkCreatePipelineLayout(device(), &info, nullptr, &layout) == VK_SUCCESS;
}

// The scanout bytes are sRGB, including in the UNORM transfer images: the view that decodes them, if any.
bool sampled_as(const Image& image, VkFormat output_format) {
    const VkFormat paired_unorm =
        output_format == VK_FORMAT_R8G8B8A8_SRGB ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_B8G8R8A8_UNORM;
    return (image.desc.usage & VK_IMAGE_USAGE_SAMPLED_BIT) &&
           (image.desc.format == output_format ||
            (image.desc.format == paired_unorm && (image.desc.flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT)));
}

bool output_supported(VkFormat output_format) {
    return caps().push_descriptor && vkCmdPushDescriptorSetKHR &&
           (output_format == VK_FORMAT_R8G8B8A8_SRGB || output_format == VK_FORMAT_B8G8R8A8_SRGB) &&
           format_supports(output_format,
                           VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT);
}

void begin_output(VkCommandBuffer cb, VkImageView output, VkExtent2D extent, VkAttachmentLoadOp load) {
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = output;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = load;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {{0, 0}, extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    vkCmdBeginRendering(cb, &rendering);
    const VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    vkCmdSetViewport(cb, 0, 1, &viewport);
    vkCmdSetScissor(cb, 0, 1, &rendering.renderArea);
}
} // namespace

VkImageView SpatialUpscale::prepare(Image& source, VkFormat output_format) {
    if (!output_supported(output_format) || !sampled_as(source, output_format)) return VK_NULL_HANDLE;
    if (!m_set) {
        if (!make_layout(1, 8 * sizeof(float), m_set, m_layout)) {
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
    if (added) pipeline->second = make_pipeline(m_layout, output_format, kFragment);
    if (!pipeline->second) return VK_NULL_HANDLE;
    ViewDesc view;
    view.format = output_format;
    return image_view(source, view);
}

void SpatialUpscale::record(VkCommandBuffer cb, VkImageView source, VkExtent2D source_extent, VkImageView output,
                            VkFormat output_format, const UpscaleArea& area, bool antialias) const {
    begin_output(cb, output, area.target, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.at(output_format));
    // A frame shown at its own size is copied as it is.
    const bool filtered = area.extent.width != source_extent.width || area.extent.height != source_extent.height;
    const float scale[] = {
        float(source_extent.width),       float(source_extent.height), 1.0f / float(area.extent.width),
        1.0f / float(area.extent.height), float(area.origin.x),        float(area.origin.y),
        antialias ? 1.0f : 0.0f,          filtered ? 1.0f : 0.0f};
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

bool HudExtract::prepare(Image& shown, Image& scene, VkFormat output_format) {
    if (!output_supported(output_format) || !sampled_as(shown, output_format) || !sampled_as(scene, output_format) ||
        shown.desc.width != scene.desc.width || shown.desc.height != scene.desc.height)
        return false;
    if (!m_set) {
        if (!make_layout(2, 2 * sizeof(int32_t), m_set, m_layout)) {
            shutdown();
            return false;
        }
        VkSamplerCreateInfo nearest{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        nearest.addressModeU = nearest.addressModeV = nearest.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        m_sampler = sampler(nearest);
    }
    if (!m_sampler) return false;
    const auto [pipeline, added] = m_pipelines.try_emplace(output_format);
    if (added) pipeline->second = make_pipeline(m_layout, output_format, kHudFragment);
    if (!pipeline->second) return false;
    ViewDesc view;
    view.format = output_format;
    m_shown = image_view(shown, view);
    m_scene = image_view(scene, view);
    return m_shown && m_scene;
}

void HudExtract::record(VkCommandBuffer cb, VkOffset2D origin, VkExtent2D extent, VkImageView output,
                        VkFormat output_format) const {
    begin_output(cb, output, extent, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelines.at(output_format));
    const int32_t crop[] = {origin.x, origin.y};
    vkCmdPushConstants(cb, m_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(crop), crop);
    const VkDescriptorImageInfo images[] = {{m_sampler, m_shown, VK_IMAGE_LAYOUT_GENERAL},
                                            {m_sampler, m_scene, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[2]{};
    for (uint32_t i = 0; i < 2; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
    }
    vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 2, writes);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
}

void HudExtract::shutdown() {
    for (const auto& [format, pipeline] : m_pipelines)
        if (pipeline) vkDestroyPipeline(device(), pipeline, nullptr);
    if (m_layout) vkDestroyPipelineLayout(device(), m_layout, nullptr);
    if (m_set) vkDestroyDescriptorSetLayout(device(), m_set, nullptr);
    *this = {};
}

} // namespace gx2vk
