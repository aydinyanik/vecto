#include "pixel_refine_section.hpp"

#include "../numeric_field.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/product_canvas.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>

#include <vector>

namespace vecto_desktop {

using namespace vecto::ui::windows;
using vecto::core::RefineEdgeOutput;
using vecto::core::RefineEdgeSettings;

PixelRefineSection::PixelRefineSection(vecto::ui::windows::ProductCanvas& canvas, QWidget* parent)
    : QWidget(parent), canvas_(canvas) {
  setObjectName(QStringLiteral("PixelSelectionRefineSection"));
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(6);

  // Each numeric field edits one setting through `member`, scaled for display.
  struct Number final {
    vecto::ui::ScrubbableDoubleSpinBox* field;
    double RefineEdgeSettings::*member;
    double scale;
  };
  std::vector<Number> numbers;
  const auto number = [&](const QString& label, const char* help, double minimum, double maximum, const QString& suffix,
                          double RefineEdgeSettings::*member, double scale) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(this);
    field->setFieldLabel(label);
    field->setAccessibleName(label);
    field->setObjectName(QString::fromLatin1(help));
    field->setRange(minimum, maximum);
    field->setDecimals(1);
    field->setSingleStep(1);
    field->setScrubStep(1);
    field->setSuffix(suffix);
    field->setFixedWidth(140);
    field->setDefaultValue(RefineEdgeSettings{8, false, 0, 0, 0, 0, 0}.*member * scale);
    bind_attribute_help(field, QString::fromLatin1(help));
    row->addWidget(field);
    numbers.push_back({field, member, scale});
    return field;
  };
  const QString px = QStringLiteral(" px"), percent = QStringLiteral("%");
  number(QStringLiteral("Edge Radius"), "PixelSelectionRefineRadius", 0, vecto::core::kRefineEdgeMaximumRadius, px,
         &RefineEdgeSettings::radius, 1);
  auto* smart = new QCheckBox(QStringLiteral("Smart Radius"), this);
  smart->setObjectName(QStringLiteral("PixelSelectionRefineSmartRadius"));
  bind_attribute_help(smart, QStringLiteral("PixelSelectionRefineSmartRadius"));
  row->addWidget(smart);
  number(QStringLiteral("Smooth"), "PixelSelectionRefineSmooth", 0, vecto::core::kRefineEdgeMaximumSmooth, px,
         &RefineEdgeSettings::smooth, 1);
  number(QStringLiteral("Feather"), "PixelSelectionRefineFeather", 0, vecto::core::kRefineEdgeMaximumFeather, px,
         &RefineEdgeSettings::feather, 1);
  number(QStringLiteral("Contrast"), "PixelSelectionRefineContrast", 0, 100, percent, &RefineEdgeSettings::contrast, 100);
  number(QStringLiteral("Shift Edge"), "PixelSelectionRefineShiftEdge", -100, 100, percent, &RefineEdgeSettings::shift_edge, 100);
  auto* decontaminate = number(QStringLiteral("Decontaminate"), "PixelSelectionRefineDecontaminate", 0, 100, percent,
                               &RefineEdgeSettings::decontaminate, 100);

  auto* output = new QComboBox(this);
  output->setObjectName(QStringLiteral("PixelSelectionRefineOutput"));
  output->setAccessibleName(QStringLiteral("Output To"));
  // Order matches vecto::core::RefineEdgeOutput.
  output->addItems({QStringLiteral("Output: Selection"), QStringLiteral("Output: New Paint Layer"),
                    QStringLiteral("Output: Mask"), QStringLiteral("Output: Paint Field")});
  bind_attribute_help(output, QStringLiteral("PixelSelectionRefineOutput"));
  row->addWidget(output);
  const auto button = [&](const QString& label, const char* name) {
    auto* control = new QPushButton(label, this);
    control->setObjectName(QString::fromLatin1(name));
    bind_attribute_help(control, QString::fromLatin1(name));
    row->addWidget(control);
    return control;
  };
  auto* apply = button(QStringLiteral("Apply"), "PixelSelectionRefineApply");
  auto* cancel = button(QStringLiteral("Cancel"), "PixelSelectionRefineCancel");

  const auto update = [this, numbers, smart] {
    auto settings = canvas_.refine_edge_settings();
    for (const auto& [field, member, scale] : numbers) settings.*member = field->value() / scale;
    settings.smart_radius = smart->isChecked();
    canvas_.set_refine_edge_settings(settings);
  };
  for (const auto& entry : numbers) connect(entry.field, &QDoubleSpinBox::valueChanged, this, update);
  connect(smart, &QCheckBox::toggled, this, update);
  connect(output, &QComboBox::currentIndexChanged, this, [this, decontaminate](int index) {
    canvas_.set_refine_edge_output(static_cast<RefineEdgeOutput>(index));
    // Decontaminated colors need pixels to land on: only New Paint Layer keeps them.
    decontaminate->setEnabled(static_cast<RefineEdgeOutput>(index) == RefineEdgeOutput::paint_layer);
  });
  connect(apply, &QPushButton::clicked, this, [this] { canvas_.end_refine_edge(true); });
  connect(cancel, &QPushButton::clicked, this, [this] { canvas_.end_refine_edge(false); });

  refresh_ = [this, numbers, smart, output, decontaminate, apply] {
    const auto& settings = canvas_.refine_edge_settings();
    for (const auto& [field, member, scale] : numbers) {
      const QSignalBlocker blocker(field);
      field->setValue(settings.*member * scale);
    }
    const QSignalBlocker smart_blocker(smart), output_blocker(output);
    smart->setChecked(settings.smart_radius);
    output->setCurrentIndex(static_cast<int>(canvas_.refine_edge_output()));
    decontaminate->setEnabled(canvas_.refine_edge_output() == RefineEdgeOutput::paint_layer);
    apply->setEnabled(canvas_.refine_edge_active());
  };
  refresh_();
}

}  // namespace vecto_desktop
