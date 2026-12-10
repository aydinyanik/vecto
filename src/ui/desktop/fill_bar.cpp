#include "../windows/inspector_refresh.hpp"
#include "fill_bar.hpp"
#include "paint_ink_color.hpp"

#include "../numeric_field.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/compact_appearance_color_control.hpp"
#include "../windows/paint_field_brush.hpp"
#include "../windows/product_canvas.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>

namespace vecto_desktop {

using namespace vecto::ui::windows;

FillBar::FillBar(DesktopShell& shell, std::function<void()> refresh_context, QWidget* parent)
    : QScrollArea(parent), editor_(shell.editor()), canvas_(&shell.canvas()),
      refresh_context_(std::move(refresh_context)) {
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setObjectName(QStringLiteral("FillContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  auto* content = new QWidget(this);
  auto* row = new QHBoxLayout(content);
  row->setContentsMargins(4, 4, 4, 4);
  row->setSpacing(6);
  setWidget(content);
  const auto combo = [&](const QString& name, const QStringList& labels, const QString& tooltip) {
    auto* box = new QComboBox(content);
    box->setObjectName(QStringLiteral("Fill") + QString(name).remove(QLatin1Char(' ')));
    box->setAccessibleName(name);
    box->setToolTip(tooltip);
    box->addItems(labels);
    box->setMinimumWidth(110);
    row->addWidget(box);
    return box;
  };
  const auto number = [&](const QString& label, double max, const QString& suffix, double fallback, const QString& tooltip) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(content);
    field->setFieldLabel(label);
    field->setAccessibleName(label);
    field->setObjectName(QStringLiteral("Fill") + QString(label).remove(QLatin1Char(' ')));
    field->setToolTip(tooltip);
    field->setRange(0, max);
    field->setDecimals(0);
    field->setSingleStep(1);
    field->setScrubStep(1);
    field->setSuffix(suffix);
    field->setDefaultValue(fallback);
    field->setFixedWidth(130);
    row->addWidget(field);
    return field;
  };
  // The fill color is the shared paint color, the Paint Brush's Ink.
  auto* color = make_paint_ink_color_control(editor_, QStringLiteral("Fill Color"), content);
  color->setObjectName(QStringLiteral("FillColor"));
  color->setAccessibleName(QStringLiteral("Fill color"));
  bind_attribute_help(color, QStringLiteral("FillColor"), {}, QStringLiteral("Fill Color"));
  row->addWidget(color);
  // Orders match FillMode, FillApply and PaintFillTarget.
  auto* mode = combo(QStringLiteral("Mode"), {"Fill", "Lasso"},
      QStringLiteral("Fill: click a region, or drag across several · Lasso: fill every area mostly inside the loop"));
  auto* apply = combo(QStringLiteral("Apply To"), {"Areas", "Lines", "Lines & Areas"},
      QStringLiteral("Areas fill regions · Lines recolor the line under the pointer (a drawing's Lines layer)"));
  auto* target = combo(QStringLiteral("Target"), {"Any", "Unpainted", "Painted"},
      QStringLiteral("Any fills everything · Unpainted keeps existing color · Painted only recolors existing color"));
  // Order matches FillSample.
  auto* sample = combo(QStringLiteral("Sample"), {"Reference Layers", "Current Layer", "All Visible"},
      QStringLiteral("What bounds the fill · Reference Layers: Fill Reference line art in this drawing and outside "
                     "Drawing Layers, else the layer itself"));
  auto* tolerance = number(QStringLiteral("Tolerance"), 100, QStringLiteral("%"), 12,
      QStringLiteral("How different a pixel may be from the clicked one and still fill"));
  tolerance->setDecimals(1);
  auto* gap = number(QStringLiteral("Gap Size"), 256, QStringLiteral(" px"), 16,
      QStringLiteral("Openings in the line art up to this width are treated as closed; hover shows the closures"));
  gap->setDecimals(2);
  // Order matches PaintFillExpand.
  auto* expand = combo(QStringLiteral("Expand"), {"To Line Center", "By Pixels"},
      QStringLiteral("How far the fill reaches under the lines, so no fringe shows at their edges"));
  auto* expand_pixels = number(QStringLiteral("Expand Amount"), 256, QStringLiteral(" px"), 2,
      QStringLiteral("Pixels the fill reaches under the lines"));
  expand_pixels->setDecimals(2);
  auto* contiguous = new QCheckBox(QStringLiteral("Contiguous"), content);
  contiguous->setObjectName(QStringLiteral("FillContiguous"));
  contiguous->setToolTip(QStringLiteral("Fill only the connected region; off fills every matching pixel"));
  row->addWidget(contiguous);
  auto* opacity = number(QStringLiteral("Opacity"), 100, QStringLiteral("%"), 100, QStringLiteral("Opacity of the fill"));
  opacity->setDecimals(1);
  auto* leftovers = new QPushButton(QStringLiteral("Fill Leftovers"), content);
  leftovers->setObjectName(QStringLiteral("FillLeftovers"));
  leftovers->setToolTip(QStringLiteral("Fill unpainted specks up to Leftover Size with the color around them"));
  row->addWidget(leftovers);
  auto* leftover_area = number(QStringLiteral("Leftover Size"), 100000, QStringLiteral(" px"), 64,
      QStringLiteral("Largest speck Fill Leftovers fills, in pixels of area"));
  auto* color_sublayer = new QPushButton(QStringLiteral("Add Color Sublayer"), content);
  color_sublayer->setObjectName(QStringLiteral("FillAddColorSublayer"));
  color_sublayer->setToolTip(QStringLiteral("Add a Color layer below each drawing's line art, which becomes Fill Reference"));
  row->addWidget(color_sublayer);
  row->addStretch();
  const auto update = [this, mode, apply, target, sample, tolerance, gap, expand, expand_pixels, contiguous, opacity, leftover_area] {
    auto options = canvas_->fill_tool_options();
    options.mode = static_cast<FillMode>(mode->currentIndex());
    options.apply = static_cast<FillApply>(apply->currentIndex());
    options.target = static_cast<vecto::core::PaintFillTarget>(target->currentIndex());
    options.leftover_area = static_cast<int>(leftover_area->value());
    options.sample = static_cast<FillSample>(sample->currentIndex());
    options.fill.tolerance = tolerance->value() / 100;
    options.fill.gap = gap->value();
    options.fill.expand = static_cast<vecto::core::PaintFillExpand>(expand->currentIndex());
    options.fill.expand_pixels = expand_pixels->value();
    options.fill.contiguous = contiguous->isChecked();
    options.opacity = opacity->value() / 100;
    canvas_->set_fill_tool_options(options);
    refresh_context_();
  };
  for (auto* box : {mode, apply, target, sample, expand}) connect(box, &QComboBox::currentIndexChanged, this, update);
  for (auto* field : {tolerance, gap, expand_pixels, opacity, leftover_area})
    connect(field, &QDoubleSpinBox::valueChanged, this, update);
  connect(leftovers, &QPushButton::clicked, this, [this, &shell] {
    canvas_->fill_leftovers();
    shell.sync_panels({});
  });
  connect(contiguous, &QCheckBox::toggled, this, update);
  connect(color_sublayer, &QPushButton::clicked, this, [this, &shell] {
    const auto result = editor_.drawing_layers.add_color_sublayers();
    if (!result.ok) shell.show_warning(QString::fromStdString(result.message));
    canvas_->submit_scene();
    shell.sync_panels({});
  });
  refresh_values_ = [this, mode, apply, target, sample, tolerance, gap, expand, expand_pixels, contiguous, opacity, leftover_area,
                     color_sublayer, color] {
    color->setColor(paint_field_brush().color);
    const auto& options = canvas_->fill_tool_options();
    const QSignalBlocker b1(sample), b2(tolerance), b3(gap), b4(expand), b5(expand_pixels), b6(contiguous), b7(opacity);
    const QSignalBlocker b8(mode), b9(apply), b10(target), b11(leftover_area);
    mode->setCurrentIndex(static_cast<int>(options.mode));
    apply->setCurrentIndex(static_cast<int>(options.apply));
    target->setCurrentIndex(static_cast<int>(options.target));
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(leftover_area, editor_)) leftover_area->setValue(options.leftover_area);
    sample->setCurrentIndex(static_cast<int>(options.sample));
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(tolerance, editor_)) tolerance->setValue(options.fill.tolerance * 100);
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(gap, editor_)) gap->setValue(options.fill.gap);
    expand->setCurrentIndex(static_cast<int>(options.fill.expand));
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(expand_pixels, editor_)) expand_pixels->setValue(options.fill.expand_pixels);
    expand_pixels->setVisible(options.fill.expand == vecto::core::PaintFillExpand::pixels);
    contiguous->setChecked(options.fill.contiguous);
    gap->setEnabled(options.fill.contiguous);
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(opacity, editor_)) opacity->setValue(options.opacity * 100);
    color_sublayer->setVisible(!editor_.drawing_layers.selected_drawing_layers().empty());
  };
  refresh_values_();
  hide();
}

}  // namespace vecto_desktop
