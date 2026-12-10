#pragma once

#include "https_download.hpp"
#include "vecto/application/asset_packs.hpp"
#include <stop_token>

namespace vecto::ui::windows {
using PackTransferProgress = std::function<void(QString, std::uint64_t, std::optional<std::uint64_t>)>;
struct PreparedIconPack {
  application::AssetPack pack;
  std::vector<application::AssetPackIcon> icons;
};
[[nodiscard]] std::vector<application::AssetPackRelease> icon_pack_catalog_entries();
[[nodiscard]] application::AssetPackRelease resolve_icon_pack(const std::string& id, const std::atomic_bool& canceled);
[[nodiscard]] application::AssetPackRelease parse_npm_icon_release(const std::string& id, const QByteArray& metadata);
[[nodiscard]] PreparedIconPack prepare_icon_archive(const application::AssetPackRelease&, const QByteArray&, std::stop_token = {});
[[nodiscard]] PreparedIconPack download_icon_pack(const application::AssetPackRelease&,
    const std::atomic_bool& canceled, std::stop_token = {}, PackTransferProgress = {});
[[nodiscard]] application::AssetPackRelease bootstrap_icon_catalog_entry();
[[nodiscard]] application::AssetPackRelease resolve_bootstrap_icons(const std::atomic_bool& canceled);
// The same byte validation/normalization is used by online acquisition and offline checks.
[[nodiscard]] PreparedIconPack prepare_bootstrap_icons(const application::AssetPackRelease&,
    const QByteArray& sprite, const QByteArray& license, std::stop_token = {});
[[nodiscard]] PreparedIconPack download_bootstrap_icons(const application::AssetPackRelease&,
    const std::atomic_bool& canceled, std::stop_token = {}, PackTransferProgress = {});
}  // namespace vecto::ui::windows
