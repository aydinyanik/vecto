#include "asset_drag_drop.hpp"
#include "vecto/core/editor.hpp"
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMimeData>
#include <QtGui/QDropEvent>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
namespace {
QString path_text(const std::filesystem::path& path) {
  return QFileInfo(QString::fromStdU16String(path.u16string())).absoluteFilePath();
}

class AssetDropTarget final : public QObject {
 public:
  AssetDropTarget(QWidget& target, ResourceDrop drop) : QObject(&target), drop_(std::move(drop)) {
    target.setAcceptDrops(true);
    target.installEventFilter(this);
  }
 protected:
  bool eventFilter(QObject*, QEvent* event) override {
    if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove && event->type() != QEvent::Drop)
      return false;
    auto* drop = static_cast<QDropEvent*>(event);
    return drop_(*drop, event->type() == QEvent::Drop);
  }
 private:
  ResourceDrop drop_;
};
}  // namespace

QMimeData* make_asset_drag_mime(const application::LibraryAsset& asset) {
  if (asset.is_template() && !asset.is_native_selection()) return nullptr;
  const QJsonObject object{{"id", QString::fromStdString(asset.id)}, {"name", QString::fromStdString(asset.name)},
      {"file", path_text(asset.file)}, {"resources", path_text(asset.resource_directory)}};
  auto* mime = new QMimeData;
  mime->setData(kLibraryAssetMime, QJsonDocument(object).toJson(QJsonDocument::Compact));
  return mime;
}

std::optional<application::LibraryAsset> decode_asset_drag(const QMimeData* mime) {
  if (!mime || !mime->hasFormat(kLibraryAssetMime)) return std::nullopt;
  const auto bytes = mime->data(kLibraryAssetMime);
  if (bytes.size() > 64 * 1024) return std::nullopt;
  const auto object = QJsonDocument::fromJson(bytes).object();
  const auto id = object.value("id").toString(), name = object.value("name").toString();
  const auto file = object.value("file").toString(), resources = object.value("resources").toString();
  if (id.isEmpty() || name.trimmed().isEmpty() || !QDir::isAbsolutePath(file) || !QDir::isAbsolutePath(resources))
    return std::nullopt;
  application::LibraryAsset asset{id.toStdString(), name.toStdString(),
      std::filesystem::path(file.toStdU16String()), std::filesystem::path(resources.toStdU16String())};
  if (!application::AssetLibrary::supports(asset.file) || (asset.is_template() && !asset.is_native_selection())) return std::nullopt;
  return asset;
}

core::CreationMode asset_creation_mode(Qt::KeyboardModifiers modifiers) noexcept {
  if (modifiers.testFlag(Qt::ShiftModifier)) return core::CreationMode::child;
  if (modifiers.testFlag(Qt::AltModifier)) return core::CreationMode::parent;
  if (modifiers.testFlag(Qt::ControlModifier)) return core::CreationMode::sibling;
  return core::CreationMode::normal;
}

void install_resource_drop_target(QWidget& target, ResourceDrop drop) {
  new AssetDropTarget(target, std::move(drop));
}

void install_asset_drop_target(QWidget& target, AssetPlacement place) {
  install_resource_drop_target(target, [place=std::move(place)](QDropEvent& drop, bool commit) {
    if (!drop.mimeData()->hasFormat(kLibraryAssetMime)) return false;
    const auto asset = decode_asset_drag(drop.mimeData());
    if (!asset || !place || !drop.possibleActions().testFlag(Qt::CopyAction)) {
      drop.ignore(); return true;
    }
    drop.setDropAction(Qt::CopyAction); drop.accept();
    if (commit) place(*asset, asset_creation_mode(drop.modifiers()));
    return true;
  });
}
}  // namespace vecto::ui::windows
