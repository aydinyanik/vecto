#include "barcode_segments_controls.hpp"

#include "attribute_help.hpp"
#include "property_reset.hpp"
#include "inspector_refresh.hpp"
#include "qr_payload_field.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/property_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
namespace {
constexpr auto kSegmentsProperty = "primitive.barcode.segments";
}

BarcodeSegmentsControls::BarcodeSegmentsControls(core::EditorServices& editor,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      edit_(editor_, failed_, [this](const core::ActionResult& result) {
        if (!retiring_) {
          if (!result.ok) {
            failed_(QString::fromStdString(result.message));
          }
          changed_();
        }
      }) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  mixed_ = new QLabel(QStringLiteral("The selected barcodes have different segment lists. "
      "Select one barcode to edit its segments."), this);
  mixed_->setObjectName(QStringLiteral("BarcodeSegmentsMixed"));
  mixed_->setWordWrap(true);
  mixed_->setAccessibleName(QStringLiteral("Mixed segment lists"));
  layout->addWidget(mixed_);
  rows_ = new QVBoxLayout;
  layout->addLayout(rows_);
  auto* add = new QPushButton(QStringLiteral("Add Segment"), this);
  add_ = add;
  add->setObjectName(QStringLiteral("BarcodeAddSegment"));
  bind_attribute_help(add, QStringLiteral("barcode.add_segment"));
  layout->addWidget(add);
  connect(add, &QPushButton::clicked, this, [this] {
    edit_.commit();
    if (value_.segments.size() < 255) {
      value_.segments.push_back({"", 0});
      submit(false);
    }
  });
  bind_attribute_help(this, QString::fromLatin1(kSegmentsProperty));
}

BarcodeSegmentsControls::~BarcodeSegmentsControls() {
  retiring_ = true;
  edit_.cancel({});
}

void BarcodeSegmentsControls::submit(bool stream) {
  if (refreshing_ || retiring_) {
    return;
  }
  const auto json = core::barcode_segments_json(value_);
  if (stream) {
    if (edit_.begin("Barcode Segments") && edit_.check(editor_.properties.stream_properties({{kSegmentsProperty, json}}))) {
      changed_();
    }
  } else {
    const auto result = editor_.properties.set_properties({{kSegmentsProperty, json}}, "Barcode Segments");
    if (!result.ok) {
      failed_(QString::fromStdString(result.message));
    }
    changed_();
  }
}

void BarcodeSegmentsControls::rebuild() {
  for (auto& field : fields_) {
    field.text->submitted = {};
    rows_->removeWidget(field.widget);
    field.widget->hide();
    field.widget->deleteLater();
  }
  fields_.clear();
  for (std::size_t index = 0; index < value_.segments.size(); ++index) {
    auto* row = new QWidget(this);
    auto* column = new QVBoxLayout(row);
    column->setContentsMargins(0, 0, 0, 0);
    // Content is segment 1, so additional segments are numbered from 2.
    auto* title = new QLabel(QStringLiteral("Segment %1").arg(index + 2), row);
    column->addWidget(title);
    auto* text = new QrPayloadField<QLineEdit>(row);
    title->setBuddy(text);
    text->hint = QStringLiteral("Segment text (skipped while empty)");
    text->setPlaceholderText(text->hint);
    text->setObjectName(QStringLiteral("BarcodeSegmentText_%1").arg(index));
    text->setAccessibleName(QStringLiteral("Segment %1 content").arg(index + 2));
    text->setMaxLength(17400);
    text->submitted = [this, index](std::string content) {
      if (!refreshing_ && !retiring_ && index < value_.segments.size()) {
        value_.segments[index].text = std::move(content);
        submit(false);
      }
    };
    bind_property_default(text, std::string{}, [this, index](const std::string& content) {
      if (!refreshing_ && !retiring_ && index < value_.segments.size()) {
        value_.segments[index].text = content;
        submit(false);
      }
    });
    bind_attribute_help(text, QStringLiteral("barcode.segment_text"));
    column->addWidget(text);
    auto* line = new QHBoxLayout;
    column->addLayout(line);
    auto* eci = new NumericField(QStringLiteral("ECI"), 0.0, row);
    eci->editor()->setObjectName(QStringLiteral("BarcodeSegmentEci_%1").arg(index));
    eci->editor()->setAccessibleName(QStringLiteral("Segment %1 character encoding").arg(index + 2));
    eci->editor()->setRange(0, 999999);
    eci->editor()->setDecimals(0);
    eci->editor()->setSingleStep(1);
    eci->editor()->setScrubStep(1);
    eci->editor()->setDefaultValue(0.0);
    eci->editor()->setEditingCanceledCallback([this] { edit_.cancel(); });
    eci->editor()->setStepFinishedCallback([this] { edit_.commit(); });
    connect(eci->editor(), &QDoubleSpinBox::valueChanged, this, [this, index](double number) {
      if (!refreshing_ && index < value_.segments.size()) {
        value_.segments[index].eci = static_cast<int>(number);
        submit(true);
      }
    });
    connect(eci->editor(), &QDoubleSpinBox::editingFinished, this, [this] { edit_.commit(); });
    bind_attribute_help(eci, QStringLiteral("barcode.segment_eci"));
    bind_attribute_help(eci->editor(), QStringLiteral("barcode.segment_eci"));
    line->addWidget(eci, 1);
    auto* remove = new QPushButton(QStringLiteral("Remove"), row);
    bind_attribute_help(remove, QStringLiteral("barcode.remove_segment"));
    connect(remove, &QPushButton::clicked, this, [this, index] {
      edit_.commit();
      if (index < value_.segments.size()) {
        value_.segments.erase(value_.segments.begin() + static_cast<std::ptrdiff_t>(index));
        submit(false);
      }
    });
    line->addWidget(remove);
    rows_->addWidget(row);
    fields_.push_back({row, text, eci});
  }
}

void BarcodeSegmentsControls::refresh(const core::PropertyDescriptor& descriptor) {
  refreshing_ = true;
  core::BarcodeIntent value;
  std::string error;
  bool parsed = true;
  if (descriptor.common_value && !descriptor.mixed) {
    parsed = core::set_barcode_segments(value, std::get<std::string>(*descriptor.common_value), error);
  }
  value_ = std::move(value);
  // Adding to a mixed selection would replace every barcode's list, so a
  // mixed or unreadable list is shown as such and is not editable here.
  if (!parsed) {
    mixed_->setText(QStringLiteral("The segment list cannot be read: ") + QString::fromStdString(error));
  } else if (descriptor.mixed) {
    mixed_->setText(QStringLiteral("The selected barcodes have different segment lists. "
        "Select one barcode to edit its segments."));
  }
  mixed_->setVisible(descriptor.mixed || !parsed);
  add_->setEnabled(!descriptor.mixed && parsed);
  if (fields_.size() != value_.segments.size()) {
    rebuild();
  }
  for (std::size_t index = 0; index < fields_.size(); ++index) {
    fields_[index].text->refresh(QString::fromStdString(value_.segments[index].text), false,
        InspectorRefresh::preserve_pending_input(fields_[index].text, editor_));
    const QSignalBlocker blocker(fields_[index].eci->editor());
    fields_[index].eci->editor()->setValue(value_.segments[index].eci);
  }
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
