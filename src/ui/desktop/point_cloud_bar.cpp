#include "point_cloud_bar.hpp"

#include "../system_cursor.hpp"
#include "../numeric_field.hpp"
#include "../windows/product_canvas.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>

#include <array>

namespace vecto_desktop {

using vecto::ui::system_cursor;

PointCloudBar::PointCloudBar(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), canvas_(&shell.canvas()) {
  setObjectName(QStringLiteral("PointCloudToolContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(system_cursor(Qt::ArrowCursor));
  hide();
  auto* point_cloud_row = new QHBoxLayout(this);
  point_cloud_row->setContentsMargins(8, 2, 8, 2);
  point_cloud_row->setSpacing(7);
  point_cloud_row->addWidget(new QLabel(QStringLiteral("Manual Point Cloud"),
                                         this));
  point_cloud_brush_mode_ = new QComboBox(this);
  point_cloud_brush_mode_->setObjectName(QStringLiteral("PointCloudQuickBrushMode"));
  point_cloud_brush_mode_->setAccessibleName(QStringLiteral("Point Cloud brush type"));
  static constexpr std::array<const char*, 8> point_cloud_mode_labels{
      "Place", "Spray", "Draw", "Grab", "Erase", "Relax", "Orient", "Value"};
  for (std::size_t index = 0; index < point_cloud_mode_labels.size(); ++index)
    point_cloud_brush_mode_->addItem(
        QString::fromLatin1(point_cloud_mode_labels[index]), static_cast<int>(index));
  point_cloud_brush_mode_->setMinimumWidth(104);
  point_cloud_brush_mode_->setMaximumWidth(128);
  point_cloud_row->addWidget(point_cloud_brush_mode_);

  const auto point_cloud_quick_field = [this, point_cloud_row](
      QString name, QString label, double minimum, double maximum,
      double value, double step) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(this);
    field->setObjectName(std::move(name));
    field->setAccessibleName(QStringLiteral("Point Cloud ") + label.toLower());
    field->setFieldLabel(std::move(label));
    field->setRange(minimum, maximum);
    field->setValue(value);
    field->setDefaultValue(value);
    field->setSingleStep(step);
    field->setScrubStep(step * 0.25);
    field->setDecimals(step < 0.1 ? 2 : 1);
    field->setMinimumWidth(104);
    field->setEditingCanceledCallback([this] {
      if (!point_cloud_quick_edit_start_) return;
      const auto baseline = *point_cloud_quick_edit_start_;
      point_cloud_quick_edit_start_.reset();
      canvas_->set_point_cloud_brush(baseline);
    });
    point_cloud_row->addWidget(field);
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] {
      point_cloud_quick_edit_start_.reset();
    });
    return field;
  };
  point_cloud_strength_ = point_cloud_quick_field(
      QStringLiteral("PointCloudQuickStrength"), QStringLiteral("Strength"),
      0.0, 100.0, 100.0, 1.0);
  point_cloud_strength_->setSuffix(QStringLiteral("%"));
  point_cloud_flow_ = point_cloud_quick_field(
      QStringLiteral("PointCloudQuickFlow"), QStringLiteral("Flow"),
      0.0, 100.0, 100.0, 1.0);
  point_cloud_flow_->setSuffix(QStringLiteral("%"));
  point_cloud_value_randomness_ = point_cloud_quick_field(
      QStringLiteral("PointCloudQuickValueRandomness"),
      QStringLiteral("Randomize Value"), 0.0, 100.0, 0.0, 1.0);
  point_cloud_value_randomness_->setSuffix(QStringLiteral("%"));
  point_cloud_spacing_group_ = new QWidget(this);
  auto* point_cloud_spacing_layout = new QHBoxLayout(point_cloud_spacing_group_);
  point_cloud_spacing_layout->setContentsMargins(0, 0, 0, 0);
  point_cloud_spacing_layout->setSpacing(0);
  point_cloud_spacing_ = new vecto::ui::ScrubbableDoubleSpinBox(
      point_cloud_spacing_group_);
  point_cloud_spacing_->setObjectName(QStringLiteral("PointCloudQuickSpacing"));
  point_cloud_spacing_->setAccessibleName(QStringLiteral("Point Cloud spacing"));
  point_cloud_spacing_->setFieldLabel(QStringLiteral("Spacing"));
  point_cloud_spacing_->setRange(0.5, 1000.0);
  point_cloud_spacing_->setValue(12.0);
  point_cloud_spacing_->setDefaultValue(12.0);
  point_cloud_spacing_->setSingleStep(0.5);
  point_cloud_spacing_->setScrubStep(0.125);
  point_cloud_spacing_->setDecimals(1);
  point_cloud_spacing_->setMinimumWidth(104);
  point_cloud_spacing_->setEditingCanceledCallback([this] {
    if (!point_cloud_quick_edit_start_) return;
    const auto baseline = *point_cloud_quick_edit_start_;
    point_cloud_quick_edit_start_.reset();
    canvas_->set_point_cloud_brush(baseline);
  });
  point_cloud_spacing_layout->addWidget(point_cloud_spacing_);
  point_cloud_row->addWidget(point_cloud_spacing_group_);
  connect(point_cloud_spacing_, &QDoubleSpinBox::editingFinished, this, [this] {
    point_cloud_quick_edit_start_.reset();
  });

  connect(point_cloud_brush_mode_, &QComboBox::activated, this, [this](int index) {
    auto settings = canvas_->point_cloud_brush();
    settings.mode = static_cast<vecto::core::PointCloudBrushMode>(
        point_cloud_brush_mode_->itemData(index).toInt());
    canvas_->set_point_cloud_brush(settings);
    canvas_->activate_point_cloud_tool();
  });
  connect(point_cloud_strength_, &QDoubleSpinBox::valueChanged,
          this, [this](double value) {
    if (shell_.syncing()) return;
    if (!point_cloud_quick_edit_start_)
      point_cloud_quick_edit_start_ = canvas_->point_cloud_brush();
    auto settings = canvas_->point_cloud_brush();
    settings.strength = value / 100.0;
    canvas_->set_point_cloud_brush(settings);
  });
  connect(point_cloud_flow_, &QDoubleSpinBox::valueChanged,
          this, [this](double value) {
    if (shell_.syncing()) return;
    if (!point_cloud_quick_edit_start_)
      point_cloud_quick_edit_start_ = canvas_->point_cloud_brush();
    auto settings = canvas_->point_cloud_brush();
    settings.flow = value / 100.0;
    canvas_->set_point_cloud_brush(settings);
  });
  connect(point_cloud_value_randomness_, &QDoubleSpinBox::valueChanged,
          this, [this](double value) {
    if (shell_.syncing()) return;
    if (!point_cloud_quick_edit_start_)
      point_cloud_quick_edit_start_ = canvas_->point_cloud_brush();
    auto settings = canvas_->point_cloud_brush();
    settings.value_randomness = value / 100.0;
    canvas_->set_point_cloud_brush(settings);
  });
  connect(point_cloud_spacing_, &QDoubleSpinBox::valueChanged,
          this, [this](double value) {
    if (shell_.syncing()) return;
    if (!point_cloud_quick_edit_start_)
      point_cloud_quick_edit_start_ = canvas_->point_cloud_brush();
    auto settings = canvas_->point_cloud_brush();
    settings.spacing = value;
    canvas_->set_point_cloud_brush(settings);
  });
}

bool PointCloudBar::refresh() {
  const bool mode_changed = point_cloud_brush_mode_->currentData().toInt() !=
      static_cast<int>(canvas_->point_cloud_brush().mode);
  const auto settings = canvas_->point_cloud_brush();
  const QSignalBlocker mode_blocker(point_cloud_brush_mode_);
  const QSignalBlocker strength_blocker(point_cloud_strength_);
  const QSignalBlocker flow_blocker(point_cloud_flow_);
  const QSignalBlocker value_randomness_blocker(point_cloud_value_randomness_);
  const QSignalBlocker spacing_blocker(point_cloud_spacing_);
  point_cloud_brush_mode_->setCurrentIndex(point_cloud_brush_mode_->findData(
      static_cast<int>(settings.mode)));
  point_cloud_strength_->setValue(settings.strength * 100.0);
  point_cloud_flow_->setValue(settings.flow * 100.0);
  point_cloud_value_randomness_->setValue(settings.value_randomness * 100.0);
  point_cloud_value_randomness_->setVisible(
      settings.mode == vecto::core::PointCloudBrushMode::value);
  point_cloud_spacing_->setValue(settings.spacing);
  point_cloud_spacing_group_->setVisible(
      settings.mode == vecto::core::PointCloudBrushMode::spray ||
      settings.mode == vecto::core::PointCloudBrushMode::draw ||
      settings.mode == vecto::core::PointCloudBrushMode::relax);
  return mode_changed;
}

}  // namespace vecto_desktop
