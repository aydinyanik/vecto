#pragma once
#include <string>
#include <vector>

namespace vecto::application {
struct NativeAsset;
// Preset kinds are ordinary editable category paths, independent of media type.
// Plain artwork has no derived preset category. Dependencies do not determine kind.
[[nodiscard]] std::string native_asset_preset_category(const NativeAsset&);
// An explicitly supplied Setup Presets category takes precedence over inference.
[[nodiscard]] std::vector<std::string> native_asset_categories(
    const NativeAsset&, std::vector<std::string> categories);
}  // namespace vecto::application
