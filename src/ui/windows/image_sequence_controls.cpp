#include "image_sequence_controls.hpp"

#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/application/image_sequence.hpp"
#include "../numeric_field_factory.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {
void collect_sequences(const core::Document& document, const core::Uuid& node, std::vector<core::Uuid>& seen,
                       std::vector<core::ImageIntent>& images) {
  if (std::ranges::find(seen, node) != seen.end()) return;
  seen.push_back(node);
  if (const auto* image = document.raster.find_image(node)) {
    if (application::is_image_sequence(*image)) images.push_back(*image);
    return;
  }
  if (!document.find_group(node)) return;
  if (const auto* children = document.children_of(node))
    for (const auto& child : *children) collect_sequences(document, child, seen, images);
}

QString frame_list(const std::vector<std::int64_t>& frames) {
  constexpr std::size_t kShown = 6;
  QStringList names;
  for (std::size_t n = 0; n < std::min(frames.size(), kShown); ++n) names << QString::number(frames[n]);
  auto text = names.join(QStringLiteral(", "));
  if (frames.size() > kShown) text += QStringLiteral(", …");
  return text;
}
}  // namespace

std::vector<core::ImageIntent> selected_sequence_images(const core::Document& document,
                                                        const std::vector<core::Uuid>& selection) {
  std::vector<core::Uuid> seen;
  std::vector<core::ImageIntent> images;
  for (const auto& id : selection) collect_sequences(document, id, seen, images);
  return images;
}

QString image_sequence_status(const core::ImageIntent& image) {
  const auto& s = *image.video->editorial->sequence;
  const auto report = image.video_source ? image.video_source->sequence_report() : std::nullopt;
  if (!report) return QStringLiteral("Image sequence");
  const auto last = std::int64_t(s.start_frame) + (std::int64_t(report->frames) - 1) * s.frame_step;
  auto text = QStringLiteral("%1 frames · %2–%3").arg(report->frames).arg(s.start_frame).arg(last);
  if (!report->missing.empty())
    text += QStringLiteral("\n%1 missing: %2").arg(report->missing.size()).arg(frame_list(report->missing));
  if (report->beyond)
    text += QStringLiteral("\n%1 newer on disk; Update Frames adds them").arg(report->beyond);
  return text;
}

ImageSequenceControls::ImageSequenceControls(Actions actions, QWidget* parent)
    : QWidget(parent), actions_(std::move(actions)) {
  setObjectName(QStringLiteral("ImageSequenceControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Image Sequence"), this));

  auto* rate = make_numeric_field(QStringLiteral("Frame Rate"), 24,
      {.object_name = QStringLiteral("ImageSequenceRate"), .minimum = 1, .maximum = 240, .decimals = 3, .step = 1,
       .keyboard_tracking = false}, this);
  rate_ = rate->editor();
  layout->addWidget(rate);
  connect(rate_, &QDoubleSpinBox::editingFinished, this, [this] { commit_rate(); });

  auto* row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  auto* label = new QLabel(QStringLiteral("Missing Frames"), this);
  row->addWidget(label);
  missing_ = new QComboBox(this);
  missing_->setObjectName(QStringLiteral("ImageSequenceMissing"));
  missing_->setAccessibleName(QStringLiteral("Missing Frames"));
  missing_->addItems({QStringLiteral("Hold Previous Frame"), QStringLiteral("Transparent"), QStringLiteral("Stop with Error")});
  label->setBuddy(missing_);
  row->addWidget(missing_, 1);
  layout->addLayout(row);
  connect(missing_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    if (index < 0 || refreshing_) return;
    auto images = actions_.images();
    const auto mode = static_cast<core::ImageSequenceMissing>(index);
    for (auto& image : images) image.video->editorial->sequence->missing = mode;
    actions_.edit(std::move(images), "Sequence Missing Frames");
  });

  status_ = new QLabel(this);
  status_->setObjectName(QStringLiteral("ImageSequenceStatus"));
  status_->setWordWrap(true);
  layout->addWidget(status_);

  auto* buttons = new QHBoxLayout;
  buttons->setContentsMargins(0, 0, 0, 0);
  update_ = new QPushButton(QStringLiteral("Update Frames"), this);
  update_->setObjectName(QStringLiteral("ImageSequenceUpdate"));
  connect(update_, &QPushButton::clicked, this, [this] { actions_.update(); });
  buttons->addWidget(update_);
  single_ = new QPushButton(QStringLiteral("Single Frame"), this);
  single_->setObjectName(QStringLiteral("ImageSequenceSingleFrame"));
  connect(single_, &QPushButton::clicked, this, [this] { actions_.single_frame(); });
  buttons->addWidget(single_);
  buttons->addStretch(1);
  layout->addLayout(buttons);
}

void ImageSequenceControls::commit_rate() {
  if (refreshing_) return;
  const auto rate = rate_->value();
  auto images = actions_.images();
  std::erase_if(images, [rate](const core::ImageIntent& image) {
    return std::abs(image.video->editorial->sequence->rate - rate) < 1e-6;
  });
  if (images.empty()) return;
  for (auto& image : images) application::set_image_sequence_rate(image, rate);
  actions_.edit(std::move(images), "Sequence Frame Rate");
}

void ImageSequenceControls::refresh() {
  const auto images = actions_.images();
  setVisible(!images.empty());
  if (images.empty()) return;
  refreshing_ = true;
  const bool busy = actions_.busy();
  const auto& first = *images.front().video->editorial->sequence;
  const bool mixed_rate = std::ranges::any_of(images, [&](const core::ImageIntent& image) {
    return image.video->editorial->sequence->rate != first.rate;
  });
  const bool mixed_missing = std::ranges::any_of(images, [&](const core::ImageIntent& image) {
    return image.video->editorial->sequence->missing != first.missing;
  });
  if (!rate_->hasFocus()) set_numeric_mixed(*rate_, mixed_rate, mixed_rate ? std::nullopt : std::optional{first.rate});
  missing_->setCurrentIndex(mixed_missing ? -1 : static_cast<int>(first.missing));
  missing_->setPlaceholderText(QStringLiteral("—"));
  // The passes of one render report alike; a mixed selection names how many sequences it spans.
  status_->setText(image_sequence_status(images.front()));
  rate_->setEnabled(!busy);
  missing_->setEnabled(!busy);
  update_->setEnabled(!busy);
  single_->setEnabled(!busy);
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
