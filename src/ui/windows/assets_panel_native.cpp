#include "assets_panel.hpp"
#include "native_asset_controller.hpp"
#include "asset_tag_controller.hpp"
#include "vecto/core/editor.hpp"
#include "product_dialog.hpp"
#include "../numeric_field.hpp"
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <cmath>

#include <algorithm>

namespace vecto::ui::windows {
void AssetsPanel::bind_native_assets(core::Editor& editor, std::function<void()> changed,
    std::function<QString(const QString&)> open_copy) {
  if (tagging_) tagging_->set_document_busy([&editor] { return editor.timeline.playing() || editor.session.transaction_active() || editor.session.text_edit(); });
  if (native_) return;
  open_copy_ = std::move(open_copy);
  native_ = new NativeAssetController(editor, [this] { return writable_libraries(); }, this,
      [this](QString message) { if (status_message_) status_message_(message); },
      [this, changed = std::move(changed)](std::filesystem::path library) {
        const auto watched = library.empty() ? folders_.end() : std::ranges::find_if(folders_, [&](const auto& folder) {
          return std::filesystem::weakly_canonical(folder.path) == std::filesystem::weakly_canonical(library); });
        if (watched != folders_.end()) scan_folders(QString::fromStdString(watched->id), false, {});
        else refresh();
        if (changed) changed();
      });
  auto* save = new QPushButton(QStringLiteral("Save Selection to Library…"), this);
  save->setObjectName(QStringLiteral("AssetLibrarySaveSelection"));
  save->setToolTip(QStringLiteral("Save editable selected hierarchies, animation and collected resources"));
  static_cast<QVBoxLayout*>(layout())->insertWidget(1, save);
  connect(save, &QPushButton::clicked, this, &AssetsPanel::save_selection);
}
void AssetsPanel::save_selection() { if (native_) native_->save_selection(); }
void AssetsPanel::edit_selected_asset() {
  if (native_ && open_copy_ && selected() && selected()->is_native_selection()) native_->edit(*selected(), open_copy_);
}
bool AssetsPanel::update_edited_asset() { return native_ && native_->update_edited(); }
void AssetsPanel::save_pose(const core::Uuid& tag, const core::Uuid& pose) { if (native_) native_->save_pose(tag, pose); }
bool AssetsPanel::pose_asset(const application::LibraryAsset& asset) {
  return asset.is_native_selection() && std::ranges::any_of(asset.organization.tags, [](const std::string& tag) {
    return QString::fromStdString(tag).compare(QStringLiteral("pose"), Qt::CaseInsensitive) == 0;
  });
}
void AssetsPanel::save_character_template(const core::Uuid& id) { if (native_) native_->save_character_template(id); }
bool AssetsPanel::character_template_asset(const application::LibraryAsset& asset) {
  return asset.is_native_selection() && std::ranges::any_of(asset.organization.tags, [](const std::string& tag) {
    return QString::fromStdString(tag).compare(QStringLiteral("character template"), Qt::CaseInsensitive) == 0;
  });
}
bool AssetsPanel::drawings_asset(const application::LibraryAsset& asset) {
  return asset.is_native_selection() && std::ranges::any_of(asset.organization.tags, [](const std::string& tag) {
    const auto text = QString::fromStdString(tag);
    return text.compare(QStringLiteral("drawings"), Qt::CaseInsensitive) == 0 ||
           text.compare(QStringLiteral("mouth set"), Qt::CaseInsensitive) == 0;
  });
}
void AssetsPanel::save_drawings(const core::Uuid& layer, std::optional<std::pair<std::int32_t, std::int32_t>> range) {
  if (native_) native_->save_drawings(layer, range);
}
void AssetsPanel::insert_native(const application::LibraryAsset& asset, core::CreationMode mode) {
  if (!native_) return;
  if (pose_asset(asset)) native_->apply_pose(asset, false);
  else if (character_template_asset(asset)) native_->add_character_template(asset);
  // Drawings go into the selected Drawing Layer; without one they arrive as their own layer.
  else if (drawings_asset(asset) && native_->drawing_layer_selected()) native_->insert_drawings(asset, 1, true);
  else native_->insert(asset, mode);
}
void AssetsPanel::pick_drawings(QWidget* parent) {
  if (!native_) return;
  if (!native_->drawing_layer_selected()) {
    show_message(parent, DialogTone::info, QStringLiteral("Insert Drawings"), QStringLiteral("Select one Drawing Layer first."));
    return;
  }
  std::vector<application::LibraryAsset> choices;
  for (const auto& asset : assets_) if (drawings_asset(asset) && asset.available) choices.push_back(asset);
  ProductDialog dialog(parent, QStringLiteral("Insert Drawings"), choices.empty()
      ? QStringLiteral("The library has no drawings yet. Save some with Drawing › Save Drawings to Library… in the Dope Sheet.")
      : QStringLiteral("Add drawings, a cycle or a mouth set to the selected Drawing Layer, timed from the playhead."),
      DialogTone::question, u"library");
  dialog.setObjectName(QStringLiteral("InsertDrawingsDialog"));
  auto* body = new QWidget(&dialog);
  auto* form = new QFormLayout(body);
  form->setContentsMargins(0, 0, 0, 0);
  auto* search = new QLineEdit(body);
  search->setObjectName(QStringLiteral("InsertDrawingsSearch"));
  search->setPlaceholderText(QStringLiteral("Search names, tags and categories"));
  search->setClearButtonEnabled(true);
  form->addRow(search);
  auto* list = new QListWidget(body);
  list->setObjectName(QStringLiteral("InsertDrawingsList"));
  list->setIconSize({72, 72});
  list->setMinimumSize(380, 260);
  for (const auto& asset : choices) {
    QStringList labels;
    for (const auto& category : asset.categories) labels << QString::fromStdString(category);
    for (const auto& tag : asset.organization.tags) labels << QString::fromStdString(tag);
    auto* item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(QString::fromStdString(asset.name), labels.join(QStringLiteral(", "))), list);
    if (const QPixmap preview(QString::fromStdU16String((asset.file.parent_path() / "preview.png").u16string())); !preview.isNull())
      item->setIcon(QIcon(preview));
    item->setData(Qt::UserRole, (labels << QString::fromStdString(asset.name)).join(' '));
  }
  if (list->count()) list->setCurrentRow(0);
  QObject::connect(search, &QLineEdit::textChanged, list, [list](const QString& text) {
    for (int row = 0; row < list->count(); ++row)
      list->item(row)->setHidden(!list->item(row)->data(Qt::UserRole).toString().contains(text, Qt::CaseInsensitive));
  });
  form->addRow(list);
  auto* repeat = new ScrubbableDoubleSpinBox(body);
  repeat->setObjectName(QStringLiteral("InsertDrawingsRepeat"));
  repeat->setAccessibleName(QStringLiteral("Repeat the timing"));
  repeat->setDecimals(0);
  repeat->setRange(1, 1000);
  repeat->setSingleStep(1);
  repeat->setSuffix(QStringLiteral("×"));
  repeat->setToolTip(QStringLiteral("Play a cycle this many times in a row"));
  form->addRow(QStringLiteral("Repeat"), repeat);
  auto* linked = new QCheckBox(QStringLiteral("Reuse drawings already inserted"), body);
  linked->setObjectName(QStringLiteral("InsertDrawingsLinked"));
  linked->setChecked(true);
  linked->setToolTip(QStringLiteral("Expose the drawings an earlier insertion of this asset added to the layer instead of adding "
                                    "new copies; Make Unique still separates one"));
  form->addRow(linked);
  dialog.add_body(body);
  auto* confirm = dialog.add_button(QStringLiteral("Insert"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
  confirm->setObjectName(QStringLiteral("InsertDrawingsConfirm"));
  confirm->setEnabled(!choices.empty());
  dialog.add_cancel_button();
  dialog.set_default_button(confirm);
  dialog.set_initial_focus(search);
  QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, [&dialog] { dialog.done(QDialog::Accepted); });
  if (dialog.exec() != QDialog::Accepted || list->currentRow() < 0 || list->currentItem()->isHidden()) return;
  native_->insert_drawings(choices[std::size_t(list->currentRow())], std::int32_t(std::lround(repeat->value())), linked->isChecked());
}
}  // namespace vecto::ui::windows
