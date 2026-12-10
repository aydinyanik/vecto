#include "assets_panel.hpp"
#include "assets_panel_facets.hpp"
#include "assets_panel_filter.hpp"
#include "attribute_help.hpp"
#include "ui_icons.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QSettings>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListView>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
using namespace asset_panel_detail;
namespace {
QList<AssetFacetButton::Option> options(QStringList names) {
  names.sort(Qt::CaseInsensitive);
  QList<AssetFacetButton::Option> result;
  QString previous;
  for (const auto& name : names) {
    if (name.isEmpty() || name.toCaseFolded() == previous) continue;
    previous = name.toCaseFolded();
    result.push_back({previous, name});
  }
  return result;
}
}  // namespace

void AssetsPanel::initialize_filters(QVBoxLayout* layout) {
  auto* row = new QHBoxLayout;
  collection_ = new QComboBox(this);
  collection_->setObjectName("AssetLibraryCollection");
  collection_->setAccessibleName("Asset collection");
  collection_->addItems({"All collections", "Unfiled"});
  collection_->setMinimumContentsLength(6);
  collection_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  kind_ = new AssetFacetButton("Types", this);
  kind_->setObjectName("AssetLibraryKind");
  kind_->set_options({{"0", "Vectors"}, {"1", "Images"}, {"2", "Native Vecto"}});
  row->addWidget(collection_, 1); row->addWidget(kind_, 1);
  favorites_only_ = new QToolButton(this);
  favorites_only_->setObjectName("AssetLibraryFavoritesOnly");
  favorites_only_->setAutoRaise(true);
  set_icon_button(favorites_only_, u"star", "Show favorites only", {18, 18});
  favorites_only_->setCheckable(true);
  row->addWidget(favorites_only_);
  layout->addLayout(row);
  auto* facets = new QHBoxLayout;
  category_ = new AssetFacetButton("Categories", this);
  category_->setObjectName("AssetLibraryCategories");
  bind_attribute_help(category_, QStringLiteral("library.setup_preset.kind_filter"));
  tags_ = new AssetFacetButton("Tags", this);
  tags_->setObjectName("AssetLibraryTags");
  facets->addWidget(category_); facets->addWidget(tags_);
  layout->addLayout(facets);
  variant_ = new AssetFacetButton("Styles and sizes", this);
  variant_->setObjectName("AssetLibraryVariant");
  variant_->hide();
  layout->addWidget(variant_);
  for (auto* facet : {kind_, category_, tags_, variant_}) facet->changed = [this] { update_filters(); };
}

void AssetsPanel::initialize_results(QVBoxLayout* layout) {
  auto* row = new QHBoxLayout;
  result_count_ = new QLabel(this);
  result_count_->setObjectName("AssetLibraryResultCount");
  row->addWidget(result_count_, 1);
  sort_ = new QComboBox(this);
  sort_->setObjectName("AssetLibrarySort");
  sort_->setAccessibleName("Sort assets");
  sort_->addItems({"Relevance", "Name"});
  row->addWidget(sort_);
  clear_filters_ = new QToolButton(this);
  clear_filters_->setObjectName("AssetLibraryClearFilters");
  clear_filters_->setText("Clear");
  clear_filters_->setToolTip("Clear the query and all active filters");
  row->addWidget(clear_filters_);
  layout->addLayout(row);
  active_filters_ = new QScrollArea(this);
  active_filters_->setObjectName("AssetLibraryActiveFilters");
  active_filters_->setFrameShape(QFrame::NoFrame);
  active_filters_->setWidgetResizable(true);
  active_filters_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  active_filters_->setFixedHeight(50);
  auto* chips = new QWidget(active_filters_);
  filter_chips_ = new QHBoxLayout(chips);
  filter_chips_->setContentsMargins(0, 0, 0, 0);
  filter_chips_->setSpacing(4);
  filter_chips_->setSizeConstraint(QLayout::SetMinAndMaxSize);
  active_filters_->setWidget(chips);
  layout->addWidget(active_filters_);
  empty_results_ = new QLabel(this);
  empty_results_->setObjectName("AssetLibraryEmptyResults");
  empty_results_->setWordWrap(true);
  layout->addWidget(empty_results_);
  connect(clear_filters_, &QToolButton::clicked, this, [this] { clear_filters(); });
  connect(sort_, &QComboBox::currentIndexChanged, this, [this] { update_filters(); });
}

void AssetsPanel::refresh_facets() {
  QStringList categories, tags, variants;
  for (const auto& asset : assets_) {
    if (!asset.pack_id.empty()) categories.push_back("Icons");
    for (const auto& category : asset.categories) {
      auto path = QString::fromStdString(category);
      while (!path.isEmpty()) {
        categories.push_back(path);
        const auto slash = path.lastIndexOf('/');
        if (slash < 0) break;
        path.truncate(slash);
      }
    }
    for (const auto& tag : asset.organization.tags) tags.push_back(QString::fromStdString(tag));
    for (const auto& tag : application::accepted_asset_tags(asset.tagging)) tags.push_back(QString::fromStdString(tag));
    if (!asset.variant.empty()) variants.push_back(QString::fromStdString(asset.variant));
  }
  category_->set_options(options(categories));
  tags_->set_options(options(tags));
  variant_->set_options(options(variants));
  variant_->setVisible(!variants.isEmpty() || !variant_->values().isEmpty());
}

void AssetsPanel::update_filters() {
  search_debounce_.stop();  // This pass reads the current search text.
  if (!filter_ || !list_) return;
  application::AssetQuery query;
  const auto search = search_->text().simplified();
  query.text = folded(search);
  query.terms = folded(search.split(' ', Qt::SkipEmptyParts));
  for (const auto& source : source_->values()) query.libraries.push_back(source.toStdString());
  for (const auto& kind : kind_->values()) query.types.push_back(kind.toInt());
  query.categories = folded(category_->values());
  query.tags = folded(tags_->values());
  query.styles = folded(variant_->values());
  query.collection = collection_->currentIndex() > 1 ? folded(collection_->currentText()) : std::string{};
  query.unfiled = collection_->currentIndex() == 1;
  query.favorites = favorites_only_->isChecked();
  query.color = color_filter();
  static_cast<AssetFilter*>(filter_)->configure(std::move(query), sort_->currentIndex() == 0);
  update_filter_summary();
  update_actions();
}

void AssetsPanel::clear_filters() {
  // One rebuild after all controls change; local text undo remains owned by the editor.
  const QSignalBlocker a(search_), b(collection_), c(favorites_only_);
  for (auto* facet : {source_, kind_, category_, tags_, variant_}) {
    auto callback = std::move(facet->changed);
    facet->set_values({});
    facet->changed = std::move(callback);
  }
  search_->clear(); collection_->setCurrentIndex(0); favorites_only_->setChecked(false);
  clear_color_filters();
  QSettings().setValue("assets/sources", QStringList{});
  update_filters();
}

void AssetsPanel::update_filter_summary() {
  if (!result_count_) return;
  while (auto* item = filter_chips_->takeAt(0)) {
    if (auto* widget = item->widget()) widget->deleteLater();
    delete item;
  }
  const auto chip = [this](const QString& label, std::function<void()> remove) {
    auto* button = new QToolButton(active_filters_->widget());
    button->setObjectName("AssetLibraryFilterChip");
    button->setText(label + " ×");
    button->setAccessibleName("Remove filter: " + label);
    button->setToolTip(button->accessibleName());
    connect(button, &QToolButton::clicked, this, [remove = std::move(remove)] { remove(); });
    filter_chips_->addWidget(button);
  };
  if (!search_->text().isEmpty()) chip("Search: " + search_->text(), [this] { search_->clear(); });
  for (auto* facet : {source_, kind_, category_, tags_, variant_}) {
    for (const auto& value : facet->values()) {
      chip(facet->label(value), [facet, value] {
        auto values = facet->values(); values.removeAll(value); facet->set_values(values);
      });
    }
  }
  if (collection_->currentIndex() > 0) chip(collection_->currentText(), [this] { collection_->setCurrentIndex(0); });
  if (favorites_only_->isChecked()) chip("Favorites", [this] { favorites_only_->setChecked(false); });
  append_color_chips();
  const bool filtered = filter_chips_->count() > 0;
  clear_filters_->setEnabled(filtered);
  active_filters_->setVisible(filtered);
  const auto count = filter_->rowCount();
  result_count_->setText(QString("%1 result%2").arg(count).arg(count == 1 ? "" : "s"));
  empty_results_->setVisible(count == 0);
  empty_results_->setText(assets_.empty() ? "Add Folder, Import Assets or Download Libraries to get started." :
      "No assets match these filters. Clear filters to see the library.");
}
}  // namespace vecto::ui::windows
