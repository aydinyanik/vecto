#include "asset_tag_controller.hpp"
#include "window_header.hpp"
#include "ui_theme.hpp"
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
class TagNameDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    return index.column() == 0 && index.parent().isValid() ? QStyledItemDelegate::createEditor(parent, option, index) : nullptr;
  }
};
struct TagEdit { std::string original, name; bool accepted{}; };
struct AssetEdits { application::LibraryAsset asset; std::vector<TagEdit> tags; };
}  // namespace

void AssetTagController::show_review(std::vector<application::LibraryAsset> assets, std::vector<QString> errors) {
  auto* dialog = new QDialog(owner_);
  review_dialog_ = dialog;
  dialog->setObjectName("AssetTagReview");
  dialog->setWindowTitle("Review AI Tags");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->resize(730, 540);
  auto* layout = new QVBoxLayout(dialog);
  auto* explanation = new QLabel(QString("Suggestions for %1 selected asset(s). New tags are checked by default. "
      "Uncheck any tag to reject it, or double-click its name to rename it. Accept applies all checked tags. "
      "Previous rejections stay unchecked; renamed tags are saved as manual tags.").arg(assets.size()), dialog);
  explanation->setWordWrap(true); layout->addWidget(explanation);
  auto* tree = new QTreeWidget(dialog);
  tree->setObjectName("AssetTagReviewItems");
  set_themed_style_sheet(*tree, QStringLiteral("QTreeWidget{background:palette(base);color:palette(text);}"));
  tree->setAccessibleName("Suggested tags grouped by selected asset");
  tree->setHeaderLabels({"Asset / tag", "Origin", "Score"});
  tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
  tree->setUniformRowHeights(true);
  tree->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
  tree->setItemDelegate(new TagNameDelegate(tree));
  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  std::size_t count{};
  for (std::size_t i = 0; i < assets.size(); ++i) {
    const auto& asset = assets[i];
    auto* group = new QTreeWidgetItem(tree, {QString::fromStdString(asset.name)});
    group->setData(0, Qt::UserRole, QString::fromStdString(asset.id));
    group->setData(0, Qt::UserRole + 1, static_cast<qulonglong>(i));
    group->setFirstColumnSpanned(true);
    group->setToolTip(0, QString::fromStdU16String(asset.file.u16string()));
    if (!errors[i].isEmpty() || asset.tagging.suggestions.empty()) {
      auto* issue = new QTreeWidgetItem(group, {errors[i].isEmpty() ? "No suggestions available" : errors[i]});
      issue->setFirstColumnSpanned(true);
    } else for (const auto& suggestion : asset.tagging.suggestions) {
      const auto decision = std::ranges::find(asset.tagging.decisions, suggestion.tag, &application::AssetTagDecision::tag);
      const auto origin = decision == asset.tagging.decisions.end() ? asset.tagging.model_name : decision->model_name;
      auto* row = new QTreeWidgetItem(group, {QString::fromStdString(suggestion.tag),
          "AI · " + QString::fromStdString(origin), QString::number(suggestion.score, 'f', 3)});
      row->setData(0, Qt::UserRole, QString::fromStdString(suggestion.tag));
      row->setFlags(row->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
      row->setCheckState(0, decision != asset.tagging.decisions.end() && !decision->accepted ? Qt::Unchecked : Qt::Checked);
      row->setToolTip(2, "Model score: a 0–1 probability for calibrated models such as SigLIP2, otherwise the raw output.");
      ++count;
    }
  }
  tree->expandAll();
  layout->addWidget(tree, 1);
  auto* error = new QLabel(dialog); error->setObjectName("AssetTagReviewError"); error->setWordWrap(true);
  layout->addWidget(error);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
  for (auto* button : buttons->buttons())
    set_themed_style_sheet(*button, QStringLiteral("QPushButton{background:palette(button);color:palette(button-text);}"
        "QPushButton:hover{background:palette(mid);}QPushButton:pressed{background:palette(highlight);color:palette(highlighted-text);}"));
  auto* accept = buttons->button(QDialogButtonBox::Ok);
  accept->setText("Accept"); accept->setObjectName("AssetTagReviewAccept"); accept->setEnabled(count != 0);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, this, [this, dialog, tree, error, assets = std::move(assets)] {
    if (busy_ && busy_()) { error->setText("Wait for the current library operation to finish."); return; }
    std::vector<AssetEdits> edits;
    try {
      for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        const auto* group = tree->topLevelItem(i);
        AssetEdits edit{assets.at(group->data(0, Qt::UserRole + 1).toULongLong()), {}};
        for (int j = 0; j < group->childCount(); ++j) {
          const auto* row = group->child(j);
          const auto original = row->data(0, Qt::UserRole).toString();
          if (original.isEmpty()) continue;
          const auto name = row->text(0).trimmed().toStdString();
          if (name.empty()) throw std::invalid_argument("Tag names cannot be empty.");
          application::validate_asset_metadata({"", {name}, false}, {});
          edit.tags.push_back({original.toStdString(), name, row->checkState(0) == Qt::Checked});
        }
        if (!edit.tags.empty()) edits.push_back(std::move(edit));
      }
    } catch (const std::exception& exception) { error->setText(QString::fromUtf8(exception.what())); return; }
    edit_([edits = std::move(edits)](const auto& library, std::stop_token stop) mutable {
      // Validate the whole selection before writes; merge with the latest manual metadata.
      for (auto& edit : edits) {
        auto current = library.tagged_asset(edit.asset.id);
        if (current.tagging != edit.asset.tagging) throw std::runtime_error("Suggestions changed; generate tags again before reviewing.");
        edit.asset = std::move(current);
        for (const auto& tag : edit.tags) if (tag.accepted && tag.name != tag.original &&
            std::ranges::find(edit.asset.organization.tags, tag.name) == edit.asset.organization.tags.end())
          edit.asset.organization.tags.push_back(tag.name);
        application::validate_asset_metadata(edit.asset.organization, edit.asset.categories);
      }
      std::size_t accepted{};
      for (const auto& edit : edits) {
        if (stop.stop_requested()) return QString("Tag review cancelled");
        library.organize(edit.asset.id, edit.asset.organization);
        for (const auto& tag : edit.tags) {
          library.review_tag(edit.asset.id, tag.original, tag.accepted && tag.name == tag.original);
          if (tag.accepted) ++accepted;
        }
      }
      return QString("Accepted %1 tags across %2 assets").arg(accepted).arg(edits.size());
    });
    dialog->accept();
  });
  refresh_review_theme();
  install_title_bar(*dialog, {}, true);
  dialog->show();
}
}  // namespace vecto::ui::windows
