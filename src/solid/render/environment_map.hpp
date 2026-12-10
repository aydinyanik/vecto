#pragma once
#include "scene.hpp"
#include <cstdint>
#include <filesystem>
#include <span>
#include <stop_token>
#include <string_view>

namespace vecto::solid {
// Decodes a still, linear Rec.709 Radiance HDR or OpenEXR lat-long image into the
// rendering space. `name` only labels errors.
std::shared_ptr<const EnvironmentMap> decode_environment(std::span<const std::uint8_t> bytes, std::string_view name,
    core::RenderingSpace, std::stop_token = {});
std::shared_ptr<const EnvironmentMap> load_environment(const std::filesystem::path&, core::RenderingSpace,
    std::stop_token = {});
std::shared_ptr<const EnvironmentMap> convert_environment(const EnvironmentMap&, color::RgbMatrix);
}
