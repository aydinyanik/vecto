#include "assets_panel.hpp"
#include "assets_panel_filter.hpp"
#include "asset_library_resources.hpp"
#include "file_browser_dialog.hpp"
#include <QtCore/QSortFilterProxyModel>

namespace vecto::ui::windows {
using namespace asset_panel_detail;
void AssetsPanel::request_library_import() {
  const auto file = run_file_browser(this, {.title = "Import Library Pack", .filters = "Vecto Library (*.vectolib)"});
  if (!file.isEmpty()) import_library(file);
}
void AssetsPanel::request_library_export(bool selection_only) {
  const auto file = run_file_browser(this, {.mode = FileBrowserMode::save, .title = "Export Library Pack",
      .filters = "Vecto Library (*.vectolib)", .suggested_name = "Library.vectolib"});
  if (!file.isEmpty()) export_library(file, selection_only);
}
void AssetsPanel::import_library(const QString& file) {
  if (file.isEmpty() || work_.valid()) return;
  clear_filters();
  exchange_active_ = true; report_status("Importing library pack… · Cancel in Library options");
  start([file](const auto& library, std::stop_token stop) {
    const auto count = library.import_library(std::filesystem::path(file.toStdU16String()), stop);
    return QString("Imported %1 independent assets from library pack").arg(static_cast<qulonglong>(count));
  });
}
void AssetsPanel::export_library(const QString& file, bool selection_only) {
  if (file.isEmpty() || work_.valid()) return;
  std::vector<std::string> ids;
  if (selection_only) for (const auto& asset : selected_assets()) ids.push_back(asset.id);
  else for (int row = 0; row < filter_->rowCount(); ++row) {
    const auto index = filter_->index(row, 0);
    const auto variants = static_cast<AssetFilter*>(filter_)->variants(index);
    if (variants.empty()) ids.push_back(index.data(IdentityRole).toString().toStdString());
    else for (const auto& variant : variants) ids.push_back(variant.data(IdentityRole).toString().toStdString());
  }
  if (ids.empty()) { report_status("Select assets or show results to export"); return; }
  exchange_active_ = true;
  report_status(QString("Exporting %1 assets… · Cancel in Library options").arg(static_cast<qulonglong>(ids.size())));
  start([file, ids = std::move(ids)](const auto& library, std::stop_token stop) {
    library.export_library(std::filesystem::path(file.toStdU16String()), ids, prepare_portable_asset, stop);
    return QString("Exported %1 assets to %2").arg(static_cast<qulonglong>(ids.size())).arg(file);
  });
}
}  // namespace vecto::ui::windows
