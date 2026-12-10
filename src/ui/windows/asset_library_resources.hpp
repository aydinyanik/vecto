#pragma once
#include "vecto/application/asset_library.hpp"

namespace vecto::ui::windows {
// Preserve editable source intent; only resource paths are relocated into the bundle.
void prepare_portable_asset(const application::LibraryAsset&, const std::filesystem::path& target, std::stop_token);
}  // namespace vecto::ui::windows
