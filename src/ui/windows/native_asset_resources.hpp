#pragma once
#include "vecto/application/native_asset.hpp"
#include "image_link_job.hpp"

namespace vecto::ui::windows {
// Uses the References collection pipeline, including accepted font/media bytes.
[[nodiscard]] ImageLinkJob::Cache collect_native_resources(application::NativeAsset&,
    const std::filesystem::path&, std::stop_token);
[[nodiscard]] std::vector<std::uint8_t> prepare_native_preview(application::NativeAsset&,
    const std::filesystem::path&, std::stop_token);
}  // namespace vecto::ui::windows
