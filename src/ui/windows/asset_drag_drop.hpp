#pragma once

#include "vecto/application/asset_library.hpp"
#include <QtCore/Qt>
#include <cstdint>
#include <functional>
#include <optional>

class QMimeData;
class QDropEvent;
class QWidget;
namespace vecto::core { enum class CreationMode : std::uint8_t; }

namespace vecto::ui::windows {
inline constexpr char kLibraryAssetMime[] = "application/x-vecto-library-asset";
using AssetPlacement = std::function<void(const application::LibraryAsset&, core::CreationMode)>;

QMimeData* make_asset_drag_mime(const application::LibraryAsset& asset);
std::optional<application::LibraryAsset> decode_asset_drag(const QMimeData* mime);
core::CreationMode asset_creation_mode(Qt::KeyboardModifiers modifiers) noexcept;
inline constexpr char kMaterialMime[] = "application/x-vecto-material";
using ResourceDrop = std::function<bool(QDropEvent&, bool)>;
void install_resource_drop_target(QWidget& target, ResourceDrop drop);
// Owned by the target widget; unrelated canvas drag protocols pass through.
void install_asset_drop_target(QWidget& target, AssetPlacement place);
}  // namespace vecto::ui::windows
