#include "assets_panel.hpp"
#include "window_header.hpp"
#include "ui_theme.hpp"

#include <QtCore/QItemSelectionModel>
#include <QtCore/QSortFilterProxyModel>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListView>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QStringList text_list(const std::vector<std::string>& values) {
  QStringList result;
  for (const auto& value : values) result.push_back(QString::fromStdString(value));
  return result;
}
QStringList parse_values(const QString& text, bool categories) {
  QStringList values;
  for (auto value : text.split(',')) {
    value = value.trimmed();
    if (categories) {
      auto levels = value.split('/');
      for (auto& level : levels) level = level.trimmed();
      value = levels.join('/');
    }
    if (!value.isEmpty() && !values.contains(value, Qt::CaseInsensitive)) values.push_back(value);
  }
  return values;
}
std::vector<std::string> edit_values(const std::vector<std::string>& existing, const QStringList& edit, int mode) {
  if (mode == 0) return existing;
  auto values = mode == 3 ? QStringList{} : text_list(existing);
  if (mode == 2) {
    values.removeIf([&](const auto& value) { return edit.contains(value, Qt::CaseInsensitive); });
  } else for (const auto& value : edit) if (!values.contains(value, Qt::CaseInsensitive)) values.push_back(value);
  std::vector<std::string> result;
  for (const auto& value : values) result.push_back(value.toStdString());
  return result;
}
struct ValuesEditor { QLineEdit* text; QComboBox* mode; };
ValuesEditor values_editor(QDialog& dialog, QFormLayout& form, const QString& label, const char* name,
    const QStringList& initial, bool mixed, bool multiple) {
  auto* row = new QWidget(&dialog);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  auto* text = new QLineEdit(row);
  text->setObjectName(name);
  text->setAccessibleName(label);
  text->setPlaceholderText(mixed ? "—" : "Comma-separated values");
  if (!mixed) text->setText(initial.join(", "));
  auto* mode = new QComboBox(row);
  mode->setObjectName(QString::fromLatin1(name) + "Mode");
  mode->setAccessibleName(label + " edit operation");
  mode->addItems({"Keep existing", "Add", "Remove", "Replace"});
  mode->setCurrentIndex(multiple ? 0 : 3);
  QObject::connect(text, &QLineEdit::textChanged, mode, [mode] { if (mode->currentIndex() == 0) mode->setCurrentIndex(1); });
  layout->addWidget(text, 1); layout->addWidget(mode);
  form.addRow(label, row);
  return {text, mode};
}
}  // namespace

std::vector<application::LibraryAsset> AssetsPanel::selected_assets() const {
  std::vector<application::LibraryAsset> result;
  if (!list_ || !list_->selectionModel()) return result;
  for (const auto& index : list_->selectionModel()->selectedRows()) {
    const auto source = filter_->mapToSource(index);
    if (source.isValid() && static_cast<std::size_t>(source.row()) < assets_.size())
      result.push_back(assets_[static_cast<std::size_t>(source.row())]);
  }
  return result;
}

void AssetsPanel::organize_selected() {
  auto assets = selected_assets();
  if (assets.empty() || work_.valid()) return;
  const auto& first = assets.front();
  const bool multiple = assets.size() > 1;
  const bool mixed_collection = std::ranges::any_of(assets, [&](const auto& asset) { return asset.organization.collection != first.organization.collection; });
  const bool mixed_tags = std::ranges::any_of(assets, [&](const auto& asset) { return asset.organization.tags != first.organization.tags; });
  const bool mixed_categories = std::ranges::any_of(assets, [&](const auto& asset) { return asset.categories != first.categories; });
  const bool mixed_favorite = std::ranges::any_of(assets, [&](const auto& asset) { return asset.organization.favorite != first.organization.favorite; });
  QDialog dialog(this);
  dialog.setObjectName("AssetLibraryOrganization");
  dialog.setWindowTitle(multiple ? QString("Organize %1 Assets").arg(assets.size()) : "Organize Asset");
  dialog.setStyleSheet(product_theme());
  dialog.setMinimumWidth(460);
  auto* form = new QFormLayout(&dialog);
  if (multiple) {
    auto* note = new QLabel("Mixed values stay unchanged until edited. Add/Remove preserves each asset's other values.", &dialog);
    note->setWordWrap(true);
    form->addRow(note);
  }
  auto* collection = new QComboBox(&dialog);
  collection->setObjectName("AssetCollectionEdit"); collection->setEditable(true); collection->addItem("");
  for (int i = 2; i < collection_->count(); ++i) collection->addItem(collection_->itemText(i));
  collection->setCurrentText(mixed_collection ? QString{} : QString::fromStdString(first.organization.collection));
  if (mixed_collection) collection->lineEdit()->setPlaceholderText("—");
  bool collection_changed{};
  connect(collection, &QComboBox::currentTextChanged, &dialog, [&] { collection_changed = true; });
  connect(collection, &QComboBox::activated, &dialog, [&] { collection_changed = true; });
  form->addRow("Collection", collection);
  const auto categories = values_editor(dialog, *form, "Categories", "AssetCategoriesEdit", text_list(first.categories), mixed_categories, multiple);
  categories.text->setToolTip("Nested category paths: Shapes/Geometric, Illustrations. Icon packs also have the provider category Icons.");
  const auto tags = values_editor(dialog, *form, "Tags", "AssetTagsEdit", text_list(first.organization.tags), mixed_tags, multiple);
  auto* favorite = new QCheckBox("Favorite", &dialog);
  favorite->setObjectName("AssetFavoriteEdit");
  favorite->setTristate(multiple);
  favorite->setCheckState(mixed_favorite ? Qt::PartiallyChecked : first.organization.favorite ? Qt::Checked : Qt::Unchecked);
  form->addRow(favorite);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  form->addRow(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  install_title_bar(dialog, {}, true);
  if (dialog.exec() != QDialog::Accepted) return;
  const auto tag_values = parse_values(tags.text->text(), false);
  const auto category_values = parse_values(categories.text->text(), true);
  for (auto& asset : assets) {
    if (collection_changed) asset.organization.collection = collection->currentText().trimmed().toStdString();
    asset.organization.tags = edit_values(asset.organization.tags, tag_values, tags.mode->currentIndex());
    asset.categories = edit_values(asset.categories, category_values, categories.mode->currentIndex());
    if (favorite->checkState() != Qt::PartiallyChecked) asset.organization.favorite = favorite->isChecked();
  }
  start([assets = std::move(assets)](const auto& library, std::stop_token stop) {
    for (const auto& asset : assets) application::validate_asset_metadata(asset.organization, asset.categories);
    std::size_t completed{};
    for (const auto& asset : assets) {
      if (stop.stop_requested()) break;
      library.organize(asset.id, asset.organization);
      library.categorize(asset.id, asset.categories);
      ++completed;
    }
    return QString("Organized %1 assets").arg(completed);
  });
}

void AssetsPanel::favorite_selected() {
  auto assets = selected_assets();
  if (assets.empty() || work_.valid()) return;
  const bool favorite = !std::ranges::all_of(assets, [](const auto& asset) { return asset.organization.favorite; });
  start([assets = std::move(assets), favorite](const auto& library, std::stop_token stop) {
    for (auto asset : assets) {
      if (stop.stop_requested()) break;
      asset.organization.favorite = favorite;
      library.organize(asset.id, asset.organization);
    }
    return QString{};
  });
}
}  // namespace vecto::ui::windows
