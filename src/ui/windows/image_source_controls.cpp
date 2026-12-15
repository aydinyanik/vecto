// Image Source by Data Source and Image Fit (docs/features/data-sources.md 6.4).
#include "image_source_controls.hpp"

#include "animation_key_button.hpp"
#include "attribute_help.hpp"
#include "component_animation_controls.hpp"
#include "data_link_picker.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/data_image_files.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/image_source_target.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QFileInfo>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace vecto::ui::windows {

ImageSourceControls::ImageSourceControls(core::EditorServices& editor, std::function<void()> changed,
                                         std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)) {
  setObjectName(QStringLiteral("imageSourceControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);

  auto* link_row = new QHBoxLayout;
  link_row->setContentsMargins(0, 0, 0, 0);
  link_ = new QPushButton(QStringLiteral("Link to Data Source…"), this);
  link_->setObjectName(QString::fromUtf8(core::kImageSource.data(), qsizetype(core::kImageSource.size())));
  bind_attribute_help(link_, link_->objectName());
  connect(link_, &QPushButton::clicked, this, [this, failed] {
    std::vector<core::DataLinkRequest> requests;
    for (const auto& image : targets()) requests.push_back({image, std::string(core::kImageSource)});
    show_data_link_picker(editor_, std::move(requests), *link_, changed_, failed, {});
  });
  link_row->addWidget(link_);
  link_row->addStretch(1);
  layout->addLayout(link_row);

  shown_ = new QLabel(this);
  shown_->setObjectName(QStringLiteral("imageSourceShown"));
  shown_->setTextFormat(Qt::PlainText);
  shown_->setWordWrap(true);
  shown_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(shown_);

  fit_row_ = new QWidget(this);
  auto* fit_row = new QHBoxLayout(fit_row_);
  fit_row->setContentsMargins(0, 0, 0, 0);
  auto* label = new QLabel(QStringLiteral("Image Fit"), fit_row_);
  fit_row->addWidget(label);
  const auto id = std::string(core::kImageFit);
  fit_ = new QComboBox(fit_row_);
  fit_->setObjectName(QString::fromStdString(id));
  fit_->setAccessibleName(QStringLiteral("Image Fit"));
  label->setBuddy(fit_);
  for (std::size_t i = 0; i < core::kImageFitNames.size(); ++i)
    fit_->addItem(QString::fromUtf8(core::kImageFitLabels[i].data(), qsizetype(core::kImageFitLabels[i].size())),
                  QString::fromUtf8(core::kImageFitNames[i].data(), qsizetype(core::kImageFitNames[i].size())));
  bind_attribute_help(fit_, QString::fromStdString(id));
  bind_combo_default(fit_, 0);
  fit_row->addWidget(fit_, 1);
  fit_key_ = authored_property_key(editor_, id, [this] { refresh(); if (changed_) changed_(); }, failed, fit_, fit_);
  if (fit_key_) fit_key_->hide();  // The field itself shows and edits the key.
  layout->addWidget(fit_row_);
  connect(fit_, &QComboBox::activated, this, [this, id, failed](int index) {
    if (index < 0) return;
    const auto result = editor_.properties.set_properties({{id, fit_->itemData(index).toString().toStdString()}}, "Image Fit");
    if (!result.ok) failed(QString::fromStdString(result.message));
    refresh();
    if (result.ok && changed_) changed_();
  });
}

std::vector<core::Uuid> ImageSourceControls::targets() const {
  std::vector<core::Uuid> result;
  const auto& document = editor_.session.document();
  for (const auto& owner : editor_.session.inspected_selection().ordered)
    if (const auto* image = document.raster.find_image(owner); image && core::image_source_target(*image))
      result.push_back(owner);
  return result;
}

QString ImageSourceControls::shown_file(const core::Uuid& id) const {
  const auto* image = editor_.session.document().raster.find_image(id);
  if (!image) return {};
  const auto layers = core::field_layers_for_target(image->field_assignments, core::kImageSource);
  const bool per_clone = std::ranges::any_of(layers, [](const auto& layer) { return layer.enabled; });
  if (per_clone) return QStringLiteral("Each clone shows its row's file (Fields tab).");
  // A fixed link writes the file while the frame is evaluated; no document keeps it.
  std::string file;
  for (const auto& write : editor_.node_graphs.graph_evaluation().writes)
    if (write.owner == id && write.property == core::kImageSource)
      if (const auto* text = std::get_if<std::string>(&write.value)) file = *text;
  if (file.empty()) return {};
  auto line = QStringLiteral("Shows ") + QFileInfo(QString::fromStdString(file)).fileName() +
      QStringLiteral(" from a Data Source.");
  const auto images = editor_.data_sources.store().images().images();
  const auto found = images->find(core::data_image_key(file));
  if (found == images->end()) return line + QStringLiteral(" Loading…");
  if (found->second->status != core::DataImageStatus::ready)
    line += QLatin1Char(' ') + QString::fromStdString(found->second->message);
  return line;
}

void ImageSourceControls::refresh() {
  const auto images = targets();
  setVisible(!images.empty());
  if (images.empty()) return;
  const auto line = shown_file(images.front());
  shown_->setText(line);
  shown_->setVisible(!line.isEmpty());
  const auto uses = core::data_image_uses(editor_.session.document());
  fit_row_->setVisible(std::ranges::any_of(uses, [&](const auto& use) {
    return std::ranges::find(images, use.image) != images.end();
  }));
  std::optional<std::string> common;
  bool mixed{};
  const auto& document = editor_.session.displayed_document();
  for (const auto& owner : images) {
    const auto value = core::animation_base_value(document, owner, core::kImageFit);
    const auto* text = value ? std::get_if<std::string>(&*value) : nullptr;
    if (!text) continue;
    if (common && *common != *text) mixed = true;
    common = *text;
  }
  const QSignalBlocker blocker(*fit_);
  set_combo_mixed(*fit_, mixed || !common, common ? fit_->findData(QString::fromStdString(*common)) : -1,
                  QStringLiteral("Mixed"));
  if (fit_key_) fit_key_->refresh();
}

}  // namespace vecto::ui::windows
