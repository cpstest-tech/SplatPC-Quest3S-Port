#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rbrew_vr {

inline constexpr float kTvAspect = 16.0f / 9.0f;
inline constexpr float kDegreesToRadians = 0.01745329252f;

inline uint32_t square_render_size(uint32_t width, uint32_t height) {
    return uint32_t(std::sqrt(double(width) * height));
}

inline std::array<uint32_t, 2> upscaled_size(uint32_t width, uint32_t height, uint32_t max_width, uint32_t max_height) {
    constexpr uint32_t kMaxUpscaledSide = 1440;
    if (!width || !height) return {width, height};
    const double scale = std::min({1.5, double(std::min(max_width, kMaxUpscaledSide)) / width,
                                   double(std::min(max_height, kMaxUpscaledSide)) / height});
    if (scale <= 1.0) return {width, height};
    return {uint32_t(std::lround(width * scale)), uint32_t(std::lround(height * scale))};
}

// Pixels added on each side of a first-person frame of `width` x `height` (rendered with `aspect` and `fovy`) so its
// layer reaches `degrees` further out: the reprojection of a turning head shows the frame's repeated edge, not black.
inline std::array<uint32_t, 2> overscan_border(uint32_t width, uint32_t height, float aspect, float fovy,
                                               float degrees) {
    if (!(degrees > 0)) return {0, 0};
    const float half_y = fovy * kDegreesToRadians * 0.5f;
    const float half_x = std::atan(std::tan(half_y) * aspect);
    auto border = [&](uint32_t size, float half) {
        const float wider = std::min(half + degrees * kDegreesToRadians, 80 * kDegreesToRadians);
        return uint32_t(std::lround(size * (std::tan(wider) / std::tan(half) - 1.0f) * 0.5f));
    };
    return {border(width, half_x), border(height, half_y)};
}

inline std::array<float, 2> hud_scale(float aspect, float fovy) {
    // Fit the TV layout inside the central 76 degrees and keep its proportions in the headset.
    const float half_width = std::tan(fovy * kDegreesToRadians * 0.5f) * aspect;
    const float x = std::min({0.9f, 0.7813f / half_width, 0.9f * kTvAspect / aspect});
    return {x, x * aspect / kTvAspect};
}

// The HUD's part of a first-person frame (pixels): the centred rectangle hud_scale() squeezes the TV layout into.
struct HudRect {
    uint32_t x = 0, y = 0, width = 0, height = 0;
};
inline HudRect hud_rect(uint32_t width, uint32_t height, float aspect, float fovy) {
    const auto scale = hud_scale(aspect, fovy);
    // Rounded outwards to whole pixels, so the edges of the HUD stay inside.
    const auto span = [](uint32_t size, float share) {
        const uint32_t inner = std::min(size, uint32_t(std::ceil(double(size) * share)) + 2);
        return std::array<uint32_t, 2>{(size - inner) / 2, inner + (size - inner) % 2};
    };
    const auto [x, w] = span(width, scale[0]);
    const auto [y, h] = span(height, scale[1]);
    return {x, y, w, h};
}

// Size (metres) of a head-locked quad `distance` ahead that covers `rect` exactly as the projection layer shows the
// `width` x `height` image rendered with `aspect` and `fovy` (a symmetric frustum).
inline std::array<float, 2> hud_quad_size(const HudRect& rect, uint32_t width, uint32_t height, float aspect,
                                          float fovy, float distance) {
    const float tan_y = std::tan(fovy * kDegreesToRadians * 0.5f);
    const float tan_x = tan_y * aspect;
    return {2.0f * tan_x * distance * float(rect.width) / float(width),
            2.0f * tan_y * distance * float(rect.height) / float(height)};
}

} // namespace rbrew_vr
