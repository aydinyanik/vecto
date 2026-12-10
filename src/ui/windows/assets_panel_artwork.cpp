#include "assets_panel.hpp"
#include "window_header.hpp"
#include <QtCore/QFileInfo>
#include "assets_panel_facets.hpp"
#include "assets_panel_filter.hpp"
#include "color_picker_widgets.hpp"
#include "file_thumbnails.hpp"
#include "menu_button.hpp"
#include "reference_preview.hpp"
#include "ui_theme.hpp"
#include <QtCore/QDateTime>
#include <QtCore/QPersistentModelIndex>
#include <QtCore/QUrl>
#include <QtGui/QActionGroup>
#include <QtGui/QStandardItemModel>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListView>
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSlider>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::ui::windows {
using namespace asset_panel_detail;
namespace {
QString path_text(const std::filesystem::path& path) {
  const auto bytes = path.u8string();
  return QString::fromUtf8(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
}
QString revision(const QFileInfo& file, const QString& resources) {
  return file.absoluteFilePath() + '|' + QString::number(file.lastModified().toMSecsSinceEpoch()) + '|' +
      QString::number(file.size()) + '|' + resources;
}
QColor swatch_color(core::Color color) {
  color = core::color_in_space(color, core::ColorSpace::srgb);
  return QColor::fromRgbF(std::clamp(color.red, 0.0, 1.0), std::clamp(color.green, 0.0, 1.0), std::clamp(color.blue, 0.0, 1.0));
}
QIcon swatch_icon(core::Color color) {
  QPixmap pixels(20, 20); pixels.fill(swatch_color(color)); return QIcon(pixels);
}
QString joined(const std::vector<std::string>& values) {
  QStringList result;
  for (const auto& value : values) result << QString::fromStdString(value);
  return result.join(", ");
}
QString link(const QString& url, const QString& text) {
  return "<a href=\"" + url.toHtmlEscaped() + "\">" + text.toHtmlEscaped() + "</a>";
}
}
struct AssetsPanel::ArtworkControls {
  application::AssetColorFilter filter;
  core::Color pending_color{230, 80, 65, 255};
  QToolButton *preview{}, *details{}, *add_color{};
  QComboBox* background{};
  QLabel* progress{};
  QDialog* detail_dialog{};
  QLabel* detail_text{};
  QHBoxLayout* palette_row{};
  ColorPickerPopover* picker{};
  ReferencePreview* popup{};
  QTimer *pump{}, *refilter{};
  QSet<QString> pending;
  int cursor{};
};

void AssetsPanel::initialize_artwork(QVBoxLayout* layout) {
  artwork_ = std::make_shared<ArtworkControls>();
  auto& controls = *artwork_;
  auto* row = new QHBoxLayout;
  const auto button = [this](QHBoxLayout* target, const char* name, const QString& text) {
    auto* value = new QToolButton(this); value->setObjectName(name); value->setText(text);
    value->setAccessibleName(text); target->addWidget(value); return value;
  };
  controls.preview = button(row, "AssetLibraryPreview", "Preview");
  controls.preview->setToolTip("Preview selected artwork (Space) · Pan/zoom · Esc to close");
  controls.details = button(row, "AssetLibraryDetails", "Details");
  controls.background = new QComboBox(this);
  controls.background->setObjectName("AssetLibraryBackground");
  controls.background->setAccessibleName("Thumbnail and preview background");
  controls.background->addItems({"Auto contrast", "Light", "Dark", "Checkerboard"});
  controls.background->setToolTip("Preview background only; never changes artwork or its palette");
  row->addWidget(controls.background, 1); layout->addLayout(row);
  row = new QHBoxLayout;
  controls.add_color = button(row, "AssetLibraryAddColor", "Filter color…");
  controls.add_color->setToolTip("Choose or sample up to eight colors using the shared color picker");
  auto* options = new MenuButton(this); options->setObjectName("AssetLibraryColorOptions");
  options->setText("Color options"); options->setAccessibleName(options->text()); row->addWidget(options);
  auto* menu = new QMenu(options); options->setMenu(menu);
  auto* mode = new QActionGroup(menu);
  for (const auto& text : {QString("Contains color"), QString("Dominant color")}) {
    auto* action = menu->addAction(text); action->setCheckable(true); mode->addAction(action);
    action->setChecked(text.startsWith("Contains"));
    connect(action, &QAction::triggered, this, [this, text] { artwork_->filter.dominant = text.startsWith("Dominant"); update_filters(); });
  }
  menu->addSeparator();
  auto* matching = new QActionGroup(menu);
  for (const auto& text : {QString("Any selected color"), QString("All selected colors")}) {
    auto* action = menu->addAction(text); action->setCheckable(true); matching->addAction(action);
    action->setChecked(text.startsWith("Any"));
    connect(action, &QAction::triggered, this, [this, text] { artwork_->filter.all = text.startsWith("All"); update_filters(); });
  }
  menu->addSeparator();
  auto* recolorable = menu->addAction("Include Recolorable / Any Color");
  recolorable->setObjectName("AssetLibraryIncludeRecolorable"); recolorable->setCheckable(true); recolorable->setChecked(true);
  connect(recolorable, &QAction::toggled, this, [this](bool value) { artwork_->filter.include_recolorable = value; update_filters(); });
  auto* tolerance = new QWidget(menu); auto* tolerance_row = new QHBoxLayout(tolerance);
  auto* label = new QLabel("Tolerance: 18 ΔE", tolerance); tolerance_row->addWidget(label);
  auto* slider = new QSlider(Qt::Horizontal, tolerance); slider->setObjectName("AssetLibraryColorTolerance");
  slider->setAccessibleName("Perceptual color tolerance, Delta E 76, Lab D50"); slider->setRange(0, 100); slider->setValue(18); slider->setMinimumWidth(90);
  tolerance_row->addWidget(slider);
  auto* control = new QWidgetAction(menu); control->setDefaultWidget(tolerance); menu->addAction(control);
  connect(slider, &QSlider::valueChanged, this, [this, label](int value) {
    artwork_->filter.tolerance = value; label->setText(QString("Tolerance: %1 ΔE").arg(value)); update_filters();
  });
  row->addStretch(); layout->addLayout(row);
  controls.progress = new QLabel(this); controls.progress->setObjectName("AssetLibraryPaletteProgress");
  controls.progress->setWordWrap(true); controls.progress->hide(); layout->addWidget(controls.progress);
  controls.popup = new ReferencePreview(this);
  controls.pump = new QTimer(this); controls.pump->setInterval(30);
  controls.refilter = new QTimer(this); controls.refilter->setSingleShot(true); controls.refilter->setInterval(80);
  connect(controls.refilter, &QTimer::timeout, this, [this] { update_filters(); });
  connect(controls.pump, &QTimer::timeout, this, [this] { pump_artwork(); });
  connect(model_, &QAbstractItemModel::modelReset, this, [this] { artwork_->cursor = 0; });
  connect(controls.preview, &QToolButton::clicked, this, [this] { open_preview(); });
  connect(controls.details, &QToolButton::clicked, this, [this] { show_details(); });
  connect(controls.background, &QComboBox::currentIndexChanged, this, [this](int index) {
    constexpr FileThumbnails::Background backgrounds[]{FileThumbnails::Background::automatic_checkerboard,
        FileThumbnails::Background::light, FileThumbnails::Background::dark, FileThumbnails::Background::checkerboard};
    thumbnails_->set_background(backgrounds[std::clamp(index, 0, 3)]); list_->viewport()->update();
    if (artwork_->popup->isVisible()) open_preview();
  });
  connect(controls.add_color, &QToolButton::clicked, this, [this] {
    if (!artwork_->picker) artwork_->picker = new ColorPickerPopover({}, this);
    ColorPickerPopover::Callbacks callbacks;
    callbacks.begin = [] { return true; };
    callbacks.preview = [this](core::Color value) { artwork_->pending_color = value; };
    callbacks.commit = [this] { add_color_filter(artwork_->pending_color); };
    artwork_->picker->showBelow(*artwork_->add_color, artwork_->pending_color, std::move(callbacks), "Asset filter color", true);
  });
}

application::AssetColorFilter AssetsPanel::color_filter() const { return artwork_ ? artwork_->filter : application::AssetColorFilter{}; }
void AssetsPanel::clear_color_filters() { if (artwork_) artwork_->filter.colors.clear(); }
void AssetsPanel::add_color_filter(core::Color color) {
  if (!artwork_ || artwork_->filter.colors.size() >= 8) return;
  color = core::color_in_space(color, core::ColorSpace::srgb); color.alpha = 1;
  if (std::ranges::any_of(artwork_->filter.colors, [&](const auto& existing) { return swatch_color(existing) == swatch_color(color); })) return;
  artwork_->filter.colors.push_back(color); artwork_->cursor = 0; update_filters();
}
void AssetsPanel::append_color_chips() {
  if (!artwork_) return;
  for (std::size_t i = 0; i < artwork_->filter.colors.size(); ++i) {
    const auto color = artwork_->filter.colors[i];
    auto* chip = new QToolButton(active_filters_->widget()); chip->setObjectName("AssetLibraryColorChip");
    chip->setIcon(swatch_icon(color)); chip->setText(swatch_color(color).name() + " ×");
    chip->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    chip->setAccessibleName("Remove color filter " + swatch_color(color).name());
    chip->setToolTip(QString("%1 · %2 · tolerance %3 ΔE · Recolorable %4")
        .arg(artwork_->filter.dominant ? "Dominant color" : "Contains color", artwork_->filter.all ? "All colors" : "Any color")
        .arg(artwork_->filter.tolerance).arg(artwork_->filter.include_recolorable ? "included" : "excluded"));
    connect(chip, &QToolButton::clicked, this, [this, color] {
      std::erase_if(artwork_->filter.colors, [&](const auto& value) { return swatch_color(value) == swatch_color(color); }); update_filters();
    });
    filter_chips_->addWidget(chip);
  }
}

void AssetsPanel::request_artwork(int row) {
  if (!artwork_ || row < 0 || row >= model_->rowCount() || artwork_->pending.size() >= 4) return;
  const QPersistentModelIndex index(model_->index(row, 0));
  if (index.data(InspectionRole).isValid()) return;
  const QFileInfo file(index.data(FileRole).toString());
  const auto resources = index.data(ResourceRole).toString();
  const auto key = revision(file, resources);
  if (artwork_->pending.contains(key)) return;
  const bool provider = index.data(ProviderRole).toBool();
  if (!thumbnails_->inspect(file, resources, provider, [this, index, key, file, resources](FilePreview result) {
        artwork_->pending.remove(key);
        if (index.isValid()) model_->setData(index, false, InspectionPendingRole);
        if (index.isValid() && revision(QFileInfo(file.absoluteFilePath()), resources) == key) {
          model_->setData(index, QVariant::fromValue(result), InspectionRole);
          if (!artwork_->filter.colors.empty() && !artwork_->refilter->isActive()) artwork_->refilter->start();
        } else if (index.isValid()) artwork_->cursor = std::min(artwork_->cursor, index.row());
        list_->viewport()->update(); update_artwork();
      })) return;
  artwork_->pending.insert(key); model_->setData(index, true, InspectionPendingRole);
}
void AssetsPanel::pump_artwork() {
  if (!artwork_ || artwork_->filter.colors.empty()) { if (artwork_) artwork_->pump->stop(); return; }
  int visited{};
  while (artwork_->cursor < model_->rowCount() && artwork_->pending.size() < 4 && visited++ < 128) {
    const int row = artwork_->cursor++;
    request_artwork(row);
    // The thumbnail queue can be temporarily full. Retry this row, never skip it.
    const auto index = model_->index(row, 0);
    if (!index.data(InspectionRole).isValid() && !index.data(InspectionPendingRole).toBool()) { --artwork_->cursor; break; }
  }
  const bool working = artwork_->cursor < model_->rowCount() || !artwork_->pending.empty();
  artwork_->progress->setVisible(working);
  artwork_->progress->setText(QString("Indexing palettes… %1 of %2 checked. Results update as previews become ready.")
      .arg(std::max(0, artwork_->cursor - static_cast<int>(artwork_->pending.size()))).arg(model_->rowCount()));
  if (!working) artwork_->pump->stop();
}

void AssetsPanel::update_artwork() {
  if (!artwork_) return;
  const bool single = list_->selectionModel()->selectedRows().size() == 1;
  const auto* asset = single ? selected() : nullptr;
  artwork_->details->setEnabled(asset != nullptr);
  artwork_->preview->setEnabled(asset && asset->available && (!asset->is_template() || asset->is_native_selection()));
  if (asset) request_artwork(filter_->mapToSource(list_->currentIndex()).row());
  if (artwork_->detail_dialog && artwork_->detail_dialog->isVisible()) show_details();
  if (!artwork_->filter.colors.empty()) {
    if (!artwork_->pump->isActive()) artwork_->pump->start();
  } else { artwork_->pump->stop(); artwork_->progress->hide(); }
}
void AssetsPanel::open_preview() {
  if (!artwork_ || list_->selectionModel()->selectedRows().size() != 1) return;
  const auto* asset = selected(); if (!asset || !asset->available) return;
  const QFileInfo file(path_text(asset->file)); const auto resources = path_text(asset->resource_directory);
  constexpr FileThumbnails::Background backgrounds[]{FileThumbnails::Background::automatic_checkerboard,
      FileThumbnails::Background::light, FileThumbnails::Background::dark, FileThumbnails::Background::checkerboard};
  const auto background = backgrounds[std::clamp(artwork_->background->currentIndex(), 0, 3)];
  artwork_->popup->open([file, resources, background, provider = asset->is_provider_icon()](std::stop_token stop) {
    auto decoded = FileThumbnails::load_preview(file, 1536, resources, provider, stop);
    if (!decoded.error.isEmpty()) throw std::runtime_error(decoded.error.toStdString());
    ReferencePreviewData preview;
    preview.kind = core::ReferenceKind::image;
    preview.poster = FileThumbnails::with_background(decoded.image, background);
    return preview;
  }, QString::fromStdString(asset->name), artwork_->preview->mapToGlobal(QPoint(0, -260)));
}

void AssetsPanel::show_details() {
  if (!artwork_) return;
  auto& controls = *artwork_;
  if (!controls.detail_dialog) {
    controls.detail_dialog = new QDialog(this, Qt::Tool); controls.detail_dialog->setObjectName("AssetLibraryDetailPanel");
    controls.detail_dialog->setWindowTitle("Asset details"); controls.detail_dialog->resize(460, 420);
    auto* layout = new QVBoxLayout(controls.detail_dialog);
    auto* scroll = new QScrollArea(controls.detail_dialog); scroll->setWidgetResizable(true);
    scroll->setStyleSheet(standard_scrollbar_theme()); layout->addWidget(scroll, 1);
    controls.detail_text = new QLabel(scroll); controls.detail_text->setObjectName("AssetLibraryDetailText");
    controls.detail_text->setWordWrap(true); controls.detail_text->setTextFormat(Qt::RichText);
    controls.detail_text->setTextInteractionFlags(Qt::TextBrowserInteraction); controls.detail_text->setOpenExternalLinks(true);
    controls.detail_text->setAlignment(Qt::AlignTop); controls.detail_text->setMargin(8); scroll->setWidget(controls.detail_text);
    install_title_bar(*controls.detail_dialog, {}, true);
    controls.palette_row = new QHBoxLayout; layout->addLayout(controls.palette_row);
  }
  while (auto* item = controls.palette_row->takeAt(0)) { if (auto* widget = item->widget()) widget->deleteLater(); delete item; }
  const auto* asset = list_->selectionModel()->selectedRows().size() == 1 ? selected() : nullptr;
  if (!asset) { controls.detail_text->setText("Select one asset to inspect its details."); return; }
  const auto index = list_->currentIndex();
  QString text = "<h3>" + QString::fromStdString(asset->name).toHtmlEscaped() + "</h3>";
  const auto field = [&](const QString& name, const QString& value) { text += "<p><b>" + name + ":</b> " + value.toHtmlEscaped() + "</p>"; };
  field("Type", index.data(KindRole).toInt() == 0 ? "Vector SVG" : index.data(KindRole).toInt() == 1 ? "Image" :
      asset->is_native_selection() ? "Editable native selection" : "Native Vecto template");
  field("Collection", QString::fromStdString(asset->organization.collection));
  field("Categories", index.data(CategoryRole).toStringList().join(", "));
  field("User tags", joined(asset->organization.tags));
  const auto library = asset->pack_id.empty() ? QString::fromStdString(asset->folder_id) : "pack:" + QString::fromStdString(asset->pack_id);
  field("Library", source_->label(library));
  field("Variant", QString::fromStdString(asset->variant));
  field("Variants", QString::number(index.data(VariantCountRole).toInt()));
  text += "<p><b>Source:</b> " + link(QUrl::fromLocalFile(path_text(asset->file)).toString(), path_text(asset->file)) + "</p>";
  for (const auto& pack : packs_) if (pack.release.id == asset->pack_id) {
    text += "<p>" + link(QString::fromStdString(pack.release.website), QString::fromStdString(pack.release.name)) + " · " +
        link(QUrl::fromLocalFile(path_text(pack.directory / "LICENSE")).toString(), QString::fromStdString(pack.release.license_id)) + "</p>";
  }
  if (asset->attribution) {
    const auto& attribution = *asset->attribution;
    text += "<p>" + link(QString::fromStdString(attribution.release.website), QString::fromStdString(attribution.release.name)) + " · " +
        link(QUrl::fromLocalFile(path_text(asset->file.parent_path() / "LICENSE")).toString(), QString::fromStdString(attribution.release.license_id)) + "</p>";
    field("Provider version", QString::fromStdString(attribution.release.version));
    field("Source revision", QString::fromStdString(attribution.release.revision));
    field("Retrieved", QString::fromStdString(attribution.retrieved_at));
    field("Source SHA-256", QString::fromStdString(attribution.source_sha256));
  }
  const auto inspected = index.data(InspectionRole);
  if (!inspected.isValid()) field("State", "Indexing preview and palette…");
  else {
    const auto result = inspected.value<FilePreview>();
    field("State", result.error.isEmpty() ? "Ready" : result.error);
    if (result.dimensions.isValid()) field("Dimensions", QString("%1 × %2 %3").arg(result.dimensions.width()).arg(result.dimensions.height())
        .arg(index.data(KindRole).toInt() == 0 ? "SVG units" : "px"));
    if (result.native_preview_frame) field("Representative frame", QString::number(*result.native_preview_frame));
    if (result.palette.recolorable) field("Color", "Recolorable / Any Color (included in color filters unless excluded)");
    field("Palette", result.palette.colors.empty() ? "Not applicable / no meaningful visible colors" : "sRGB preview · Lab D50 matching · Click a swatch to filter");
    for (const auto& sample : result.palette.colors) {
      auto* swatch = new QToolButton(controls.detail_dialog); swatch->setObjectName("AssetLibraryPaletteSwatch");
      swatch->setIcon(swatch_icon(sample.color)); swatch->setIconSize({20, 20});
      swatch->setToolTip(QString("%1 · %2% coverage").arg(swatch_color(sample.color).name()).arg(sample.weight * 100, 0, 'f', 1));
      swatch->setAccessibleName("Filter by " + swatch_color(sample.color).name());
      connect(swatch, &QToolButton::clicked, this, [this, color = sample.color] { add_color_filter(color); });
      controls.palette_row->addWidget(swatch);
    }
  }
  controls.palette_row->addStretch(); controls.detail_text->setText(text);
  if (!controls.detail_dialog->isVisible()) controls.detail_dialog->show();
}
}  // namespace vecto::ui::windows
