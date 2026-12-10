#include "environment_presets.hpp"
#include "environment_map.hpp"

namespace vecto::solid {
std::filesystem::path environment_preset_path(const std::filesystem::path& asset_directory, std::size_t index) {
  return asset_directory/"environment-presets"/environment_presets.at(index).file;
}
std::shared_ptr<const EnvironmentMap> load_environment_preset(const std::filesystem::path& asset_directory,
    std::size_t index, core::RenderingSpace space) {
  return load_environment(environment_preset_path(asset_directory,index),space);
}
}
