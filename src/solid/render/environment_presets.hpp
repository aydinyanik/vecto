#pragma once
#include "scene.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include <array>
#include <filesystem>

namespace vecto::solid {
// Bundled studio lighting, shipped under <application>/environment-presets/.
struct EnvironmentPreset { const char* name; const char* file; const char* digest; };
// In core::EnvironmentSource order (core::environment_preset_index).
inline constexpr std::array<EnvironmentPreset,4> environment_presets{{
    {"Fly Studio 03","fly-studio-03_1K.exr","9cba683ef713de9390e051a49d674861e8bf883123d92a762510b69526f12e7f"},
    {"Fluorescent Machinery Room","fluorescent-lit-machinery-room_1K.exr","ac5c73a6d9dbe1581e5d55db96d285b17163b0292a8d7750ed7524b527bf557b"},
    {"Neogothic Church Exterior","neogothic-church-exterior_1K.exr","e9417b134df04e658493bbb893544a715793ef81e2a5cce3b7bddf05f27079ae"},
    {"Rock Theatre Viewpoint","rock-theatre-viewpoint_1K.exr","644afd255fac46ea78605fa1d445a96421e1f3c87302f0fff2c71d41add74546"}}};
static_assert(*core::environment_preset_index(core::EnvironmentSource::rock_theatre)+1==environment_presets.size());
// The preset file under `asset_directory` (the directory holding environment-presets/).
std::filesystem::path environment_preset_path(const std::filesystem::path& asset_directory, std::size_t index);
// Decoded into the rendering space; throws when the file is missing or invalid.
std::shared_ptr<const EnvironmentMap> load_environment_preset(const std::filesystem::path& asset_directory,
    std::size_t index, core::RenderingSpace);
}
