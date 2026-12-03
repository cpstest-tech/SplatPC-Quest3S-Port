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

inline std::array<float, 2> hud_scale(float aspect, float fovy) {
    // Fit the TV layout inside the central 76 degrees and keep its proportions in the headset.
    const float half_width = std::tan(fovy * kDegreesToRadians * 0.5f) * aspect;
    const float x = std::min({0.9f, 0.7813f / half_width, 0.9f * kTvAspect / aspect});
    return {x, x * aspect / kTvAspect};
}

} // namespace rbrew_vr
