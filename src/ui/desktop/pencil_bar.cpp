#include "pencil_bar.hpp"

#include "../system_cursor.hpp"
#include "../numeric_field.hpp"
#include "../windows/compact_appearance_color_control.hpp"
#include "../windows/product_canvas.hpp"

#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto_desktop {

using namespace vecto::ui::windows;
using vecto::ui::system_cursor;

namespace {
class PencilPrimitiveButton final : public QPushButton {
 public:
  PencilPrimitiveButton(ProductCanvas* canvas, QWidget* parent)
      : QPushButton(QStringLiteral("Recognize Shapes"), parent), canvas_(canvas) {
    setObjectName(QStringLiteral("PencilRecognizeShapes"));
    setAccessibleName(QStringLiteral("Recognize selected curves as primitive shapes"));
    setToolTip(QStringLiteral("Hover to preview each selected curve as a primitive.\n"
                             "Click to replace matching curves; undo restores the drawings."));
    connect(this, &QPushButton::clicked, canvas, &ProductCanvas::apply_pencil_primitives);
  }
 protected:
  bool event(QEvent* event) override {
    if (canvas_) {
      if (event->type() == QEvent::Enter || event->type() == QEvent::FocusIn)
        canvas_->preview_pencil_primitives();
      if (event->type() == QEvent::Leave || event->type() == QEvent::FocusOut ||
          event->type() == QEvent::Hide || event->type() == QEvent::WindowDeactivate ||
          (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape))
        canvas_->cancel_pencil_cleanup_preview();
    }
    return QPushButton::event(event);
  }
 private:
  QPointer<ProductCanvas> canvas_;
};
}  // namespace

PencilBar::PencilBar(DesktopShell& shell, QWidget* parent) : QScrollArea(parent), canvas_(&shell.canvas()) {

  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setObjectName(QStringLiteral("PencilToolContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setCursor(system_cursor(Qt::ArrowCursor));
  auto* settings = new QWidget;
  auto* row = new QHBoxLayout(settings);
  row->setContentsMargins(8, 3, 8, 3);
  row->setSpacing(10);
  setWidget(settings);
  knife_width_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  knife_width_->setObjectName(QStringLiteral("KnifeNewCutWidth"));
  knife_width_->setFieldLabel(QStringLiteral("Initial Cut Width"));
  knife_width_->setAccessibleName(QStringLiteral("Initial width for a new Knife cutter"));
  knife_width_->setToolTip(QStringLiteral("Document units for a new cutter. Zero slices without a gap. Additional strokes share the existing cutter's width; edit it in Appearance or with Stroke Width."));
  knife_width_->setRange(0.0, 1000000.0);
  knife_width_->setDecimals(2);
  knife_width_->setSingleStep(1.0);
  knife_width_->setScrubStep(1.0);
  knife_width_->setDefaultValue(10.0);
  knife_width_->setValue(canvas_->knife_width());
  knife_width_->setFixedWidth(180);
  row->addWidget(knife_width_);
  connect(knife_width_, &QDoubleSpinBox::valueChanged, canvas_, &ProductCanvas::set_knife_width);
  // Blob Brush settings are tool state, never document intent.
  const auto update_blob = [this](auto change) {
    auto settings = canvas_->blob_brush_settings();
    change(settings);
    canvas_->set_blob_brush_settings(settings);
  };
  blob_size_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  blob_size_->setObjectName(QStringLiteral("BlobBrushSize"));
  blob_size_->setFieldLabel(QStringLiteral("Size"));
  blob_size_->setAccessibleName(QStringLiteral("Blob Brush size"));
  blob_size_->setToolTip(QStringLiteral("Brush diameter in document units. Alt-drag on the canvas to change it."));
  blob_size_->setRange(0.1, 10000.0);
  blob_size_->setDecimals(2);
  blob_size_->setSingleStep(1.0);
  blob_size_->setScrubStep(1.0);
  blob_size_->setDefaultValue(vecto::core::BlobBrushSettings{}.size);
  blob_size_->setValue(canvas_->blob_brush_settings().size);
  blob_size_->setFixedWidth(130);
  row->addWidget(blob_size_);
  connect(blob_size_, &QDoubleSpinBox::valueChanged, this, [update_blob](double value) {
    update_blob([value](auto& settings) { settings.size = value; });
  });
  AppearanceColorSampler::Callbacks blob_color;
  blob_color.begin_sampling = [this] { blob_color_start_ = canvas_->blob_brush_settings().color; return true; };
  blob_color.preview = [update_blob](vecto::core::Color color) {
    update_blob([color](auto& settings) { settings.color = color; });
  };
  blob_color.commit = [] {};
  blob_color.cancel = [this, update_blob] {
    update_blob([color = blob_color_start_](auto& settings) { settings.color = color; });
  };
  blob_color_ = new CompactAppearanceColorControl(QStringLiteral("Color"), true, std::move(blob_color), this,
      vecto::core::BlobBrushSettings{}.color);
  blob_color_->setObjectName(QStringLiteral("BlobBrushColor"));
  blob_color_->setAccessibleName(QStringLiteral("Blob Brush color"));
  blob_color_->setToolTip(QStringLiteral("Fill color. Strokes merge with touching shapes of this exact color; with Lock to Selection they go into the selected shape and take its fill."));
  blob_color_->setHexVisible(false);
  blob_color_->setColor(canvas_->blob_brush_settings().color);
  row->addWidget(blob_color_);
  blob_lock_selection_ = new QCheckBox(QStringLiteral("Lock to Selection"), this);
  blob_lock_selection_->setObjectName(QStringLiteral("BlobBrushLockSelection"));
  blob_lock_selection_->setToolTip(QStringLiteral(
      "Paint into and erase from the selected shapes only, whatever their color; they keep their fill. "
      "Other shapes stay unchanged."));
  blob_lock_selection_->setChecked(canvas_->blob_brush_settings().lock_to_selection);
  row->addWidget(blob_lock_selection_);
  blob_pressure_ = new QCheckBox(QStringLiteral("Pressure"), this);
  blob_pressure_->setObjectName(QStringLiteral("BlobBrushPressure"));
  blob_pressure_->setToolTip(QStringLiteral("Pen pressure scales the brush size; off paints at the full size"));
  blob_pressure_->setChecked(canvas_->blob_brush_settings().pressure);
  row->addWidget(blob_pressure_);
  connect(blob_pressure_, &QCheckBox::toggled, this, [update_blob](bool checked) {
    update_blob([checked](auto& settings) { settings.pressure = checked; });
  });
  connect(blob_lock_selection_, &QCheckBox::toggled, this, [update_blob](bool checked) {
    update_blob([checked](auto& settings) { settings.lock_to_selection = checked; });
  });
  // Twirl settings are tool state, never document intent.
  const vecto::core::TwirlSettings twirl_defaults;
  const auto twirl_field = [&](const char* name, const QString& label, const QString& tooltip, double minimum,
                               double maximum, int decimals, double step, double fallback, double value,
                               double vecto::core::TwirlSettings::*member) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(this);
    field->setObjectName(QString::fromLatin1(name));
    field->setFieldLabel(label);
    field->setAccessibleName(QStringLiteral("Twirl ") + label.toLower());
    field->setToolTip(tooltip);
    field->setRange(minimum, maximum);
    field->setDecimals(decimals);
    field->setSingleStep(step);
    field->setScrubStep(step);
    field->setDefaultValue(fallback);
    field->setValue(value);
    field->setFixedWidth(130);
    row->addWidget(field);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, member](double changed) {
      auto settings = canvas_->twirl_settings();
      settings.*member = changed;
      canvas_->set_twirl_settings(settings);
    });
    return field;
  };
  const auto& twirl = canvas_->twirl_settings();
  twirl_size_ = twirl_field("TwirlSize", QStringLiteral("Size"),
      QStringLiteral("Brush diameter in document units. Alt-drag on the canvas to change it."),
      0.1, 10000.0, 2, 1.0, twirl_defaults.size, twirl.size, &vecto::core::TwirlSettings::size);
  twirl_rate_ = twirl_field("TwirlRate", QStringLiteral("Rate"),
      QStringLiteral("Degrees per second at the brush center; points nearer the edge turn slower. "
                     "Negative values turn clockwise. Hold Ctrl to reverse while twirling."),
      -3600.0, 3600.0, 1, 10.0, twirl_defaults.rate, twirl.rate, &vecto::core::TwirlSettings::rate);
  twirl_rate_->setSuffix(QStringLiteral("°/s"));
  twirl_detail_ = twirl_field("TwirlDetail", QStringLiteral("Detail"),
      QStringLiteral("How many points the brush adds to the curves it reaches; higher keeps tight spirals smooth."),
      1.0, 10.0, 2, 1.0, twirl_defaults.detail, twirl.detail, &vecto::core::TwirlSettings::detail);
  twirl_simplify_ = twirl_field("TwirlSimplify", QStringLiteral("Simplify"),
      QStringLiteral("How closely the curves are refit on release; higher uses fewer anchors."),
      0.0, 100.0, 1, 1.0, twirl_defaults.simplify, twirl.simplify, &vecto::core::TwirlSettings::simplify);
  pencil_stabilizer_enabled_ = new QCheckBox(QStringLiteral("Stabilizer"),
                                              this);
  pencil_stabilizer_enabled_->setObjectName(
      QStringLiteral("PencilStabilizerEnabled"));
  pencil_stabilizer_enabled_->setAccessibleName(
      QStringLiteral("Enable Pencil stabilizer"));
  pencil_stabilizer_enabled_->setChecked(canvas_->pencil_stabilizer_enabled());
  pencil_lazy_radius_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  pencil_lazy_radius_->setObjectName(QStringLiteral("PencilLazyRadius"));
  pencil_lazy_radius_->setFieldLabel(QStringLiteral("Lazy Radius"));
  pencil_lazy_radius_->setSuffix(QStringLiteral(" px"));
  pencil_lazy_radius_->setAccessibleName(QStringLiteral("Pencil lazy radius"));
  pencil_lazy_radius_->setAccessibleDescription(QStringLiteral(
      "Screen-space stabilizer radius used while drawing"));
  pencil_lazy_radius_->setRange(0.0, 200.0);
  pencil_lazy_radius_->setDecimals(2);
  pencil_lazy_radius_->setSingleStep(1.0);
  pencil_lazy_radius_->setScrubStep(1.0);
  pencil_lazy_radius_->setDefaultValue(12.0);
  pencil_lazy_radius_->setValue(canvas_->pencil_lazy_radius());
  pencil_lazy_radius_->setFixedWidth(166);
  pencil_stabilizer_mode_ = new QComboBox(this);
  pencil_stabilizer_mode_->setObjectName(QStringLiteral("PencilStabilizerMode"));
  pencil_stabilizer_mode_->setAccessibleName(QStringLiteral("Pencil stabilizer mode"));
  pencil_stabilizer_mode_->addItem(QStringLiteral("Rope"), 0);
  pencil_stabilizer_mode_->addItem(QStringLiteral("Window"), 1);
  pencil_stabilizer_mode_->setCurrentIndex(
      canvas_->pencil_stabilizer_mode() ==
              ProductCanvas::PencilStabilizerMode::rope ? 0 : 1);
  pencil_stabilizer_mode_->setFixedWidth(106);
  pencil_stabilizer_mode_->setEnabled(canvas_->pencil_stabilizer_enabled());
  pencil_lazy_radius_->setEnabled(canvas_->pencil_stabilizer_enabled());
  pencil_smoothness_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  pencil_smoothness_->setObjectName(QStringLiteral("PencilSmoothness"));
  pencil_smoothness_->setFieldLabel(QStringLiteral("Smoothness"));
  pencil_smoothness_->setSuffix(QStringLiteral("%"));
  pencil_smoothness_->setAccessibleName(QStringLiteral("Pencil point density smoothness"));
  pencil_smoothness_->setAccessibleDescription(QStringLiteral(
      "Controls fitted point density independently of stabilization"));
  pencil_smoothness_->setRange(0.0, 100.0);
  pencil_smoothness_->setDecimals(1);
  pencil_smoothness_->setSingleStep(1.0);
  pencil_smoothness_->setScrubStep(1.0);
  pencil_smoothness_->setDefaultValue(50.0);
  pencil_smoothness_->setValue(canvas_->pencil_smoothness());
  pencil_smoothness_->setFixedWidth(158);
  pencil_sculpt_ = new QCheckBox(QStringLiteral("Sculpt"), this);
  pencil_sculpt_->setObjectName(QStringLiteral("PencilSculpt"));
  pencil_sculpt_->setAccessibleName(QStringLiteral("Sculpt selected path"));
  pencil_sculpt_->setChecked(canvas_->pencil_sculpt());
  pencil_close_path_ = new QCheckBox(QStringLiteral("Close Path"), this);
  pencil_close_path_->setObjectName(QStringLiteral("PencilClosePath"));
  pencil_close_path_->setAccessibleName(QStringLiteral("Close Pencil path"));
  pencil_close_path_->setChecked(canvas_->pencil_close_path());
  row->addWidget(pencil_stabilizer_enabled_);
  row->addWidget(pencil_stabilizer_mode_);
  row->addWidget(pencil_lazy_radius_);
  row->addWidget(pencil_smoothness_);
  row->addWidget(pencil_sculpt_);
  row->addWidget(pencil_close_path_);
  row->addStretch(1);
  connect(pencil_stabilizer_enabled_, &QCheckBox::toggled, this,
          [this](bool enabled) {
            canvas_->set_pencil_stabilizer_enabled(enabled);
            pencil_stabilizer_mode_->setEnabled(enabled);
            pencil_lazy_radius_->setEnabled(enabled);
          });
  connect(pencil_lazy_radius_, &QDoubleSpinBox::valueChanged, this,
          [this](double value) { canvas_->set_pencil_lazy_radius(value); });
  connect(pencil_stabilizer_mode_, &QComboBox::currentIndexChanged, this,
          [this](int index) {
            canvas_->set_pencil_stabilizer_mode(index == 0
                ? ProductCanvas::PencilStabilizerMode::rope
                : ProductCanvas::PencilStabilizerMode::window);
          });
  connect(pencil_smoothness_, &QDoubleSpinBox::valueChanged, this,
          [this](double value) { canvas_->set_pencil_smoothness(value); });
  connect(pencil_sculpt_, &QCheckBox::toggled, canvas_,
          &ProductCanvas::set_pencil_sculpt);
  connect(pencil_close_path_, &QCheckBox::toggled, this,
          [this](bool checked) { canvas_->set_pencil_close_path(checked); });
  hide();

}

void PencilBar::sync(bool pencil_active, bool knife_active, bool blob_active, bool twirl_active) {
  setVisible(pencil_active);
  for (auto* field : {twirl_size_, twirl_rate_, twirl_detail_, twirl_simplify_}) field->setVisible(twirl_active);
  knife_width_->setVisible(knife_active);
  blob_size_->setVisible(blob_active);
  blob_color_->setVisible(blob_active);
  blob_lock_selection_->setVisible(blob_active);
  blob_pressure_->setVisible(blob_active);
  pencil_sculpt_->setVisible(!knife_active && !blob_active && !twirl_active);
  // Blob Brush paints its area live from the raw input (no fitted centerline);
  // Shift-drag smooths outlines instead. Twirl reshapes existing curves.
  const bool stroke_settings = !blob_active && !twirl_active;
  pencil_stabilizer_enabled_->setVisible(stroke_settings);
  pencil_stabilizer_mode_->setVisible(stroke_settings);
  pencil_lazy_radius_->setVisible(stroke_settings);
  pencil_smoothness_->setVisible(stroke_settings);
  pencil_close_path_->setVisible(stroke_settings);
  const bool stabilizer = pencil_stabilizer_enabled_->isChecked();
  pencil_stabilizer_mode_->setEnabled(stabilizer);
  pencil_lazy_radius_->setEnabled(stabilizer);
  // Alt-drag on the canvas changes the size outside this field.
  // The color can change outside this bar (a Swatches click picks the brush color).
  if (blob_active && blob_color_->color() != canvas_->blob_brush_settings().color)
    blob_color_->setColor(canvas_->blob_brush_settings().color);
  if (blob_active && blob_size_->value() != canvas_->blob_brush_settings().size) {
    const QSignalBlocker blocker(blob_size_);
    blob_size_->setValue(canvas_->blob_brush_settings().size);
  }
  if (twirl_active && twirl_size_->value() != canvas_->twirl_settings().size) {
    const QSignalBlocker blocker(twirl_size_);
    twirl_size_->setValue(canvas_->twirl_settings().size);
  }
}

void PencilBar::follow_selected_fill(std::optional<std::pair<vecto::core::Uuid, vecto::core::Color>> fill) {
  if (fill == followed_fill_) return;
  followed_fill_ = fill;
  if (!fill || canvas_->blob_brush_settings().color == fill->second) return;
  auto settings = canvas_->blob_brush_settings();
  settings.color = fill->second;
  canvas_->set_blob_brush_settings(settings);
  blob_color_->setColor(fill->second);
}

PencilCleanupBar::PencilCleanupBar(DesktopShell& shell, QWidget* parent) : QFrame(parent), canvas_(&shell.canvas()) {
  setObjectName(QStringLiteral("PencilCleanupContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(system_cursor(Qt::ArrowCursor));
  auto* cleanup_row = new QHBoxLayout(this);
  cleanup_row->setContentsMargins(8, 2, 8, 2);
  cleanup_row->setSpacing(7);
  title_ = new QLabel(QStringLiteral("Clean Up"), this);
  cleanup_row->addWidget(title_);
  pencil_cleanup_ = new vecto::ui::ScrubbableDoubleSpinBox(
      this);
  pencil_cleanup_->setObjectName(QStringLiteral("PencilCleanup"));
  pencil_cleanup_->setFieldLabel(QStringLiteral("Amount"));
  pencil_cleanup_->setAccessibleName(QStringLiteral("Path cleanup amount"));
  pencil_cleanup_->setRange(0.0, 100.0);
  pencil_cleanup_->setDecimals(1);
  pencil_cleanup_->setSingleStep(1.0);
  pencil_cleanup_->setScrubStep(1.0);
  pencil_cleanup_->setDefaultValue(50.0);
  pencil_cleanup_->setValue(50.0);
  pencil_cleanup_->setFixedWidth(142);
  cleanup_row->addWidget(pencil_cleanup_);
  keep_corners_ = new QCheckBox(QStringLiteral("Keep Corners"), this);
  keep_corners_->setObjectName(QStringLiteral("PencilCleanupKeepCorners"));
  keep_corners_->setToolTip(QStringLiteral("Keep sharp corners sharp instead of rounding them.\n"
                                           "Measured on the curve itself, not from the anchor types."));
  cleanup_row->addWidget(keep_corners_);
  corner_angle_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  corner_angle_->setObjectName(QStringLiteral("PencilCleanupCornerAngle"));
  corner_angle_->setFieldLabel(QStringLiteral("Angle"));
  corner_angle_->setAccessibleName(QStringLiteral("Corner angle"));
  corner_angle_->setToolTip(QStringLiteral("A bend whose direction turns at least this much within\n"
                                           "about a pixel counts as a sharp corner."));
  corner_angle_->setRange(1.0, 179.0);
  corner_angle_->setDecimals(1);
  corner_angle_->setSingleStep(1.0);
  corner_angle_->setScrubStep(1.0);
  corner_angle_->setSuffix(QStringLiteral("°"));
  corner_angle_->setDefaultValue(60.0);
  corner_angle_->setValue(60.0);
  corner_angle_->setFixedWidth(112);
  corner_angle_->setEnabled(false);
  cleanup_row->addWidget(corner_angle_);
  pencil_cleanup_apply_ = new QPushButton(QStringLiteral("Apply"),
                                          this);
  pencil_cleanup_apply_->setObjectName(QStringLiteral("PencilCleanupApply"));
  pencil_cleanup_apply_->setAccessibleName(QStringLiteral("Apply path cleanup"));
  cleanup_row->addWidget(pencil_cleanup_apply_);
  recognize_shapes_ = new PencilPrimitiveButton(canvas_, this);
  cleanup_row->addWidget(recognize_shapes_);
  // Scrubbing either Amount or Angle previews the result.
  const auto preview = [this] { canvas_->preview_pencil_cleanup(pencil_cleanup_->value(), corner_angle()); };
  for (auto* field : {pencil_cleanup_, corner_angle_}) {
    connect(field, &QDoubleSpinBox::valueChanged, this, preview);
    connect(field, &QDoubleSpinBox::editingFinished, canvas_,
            &ProductCanvas::cancel_pencil_cleanup_preview);
    field->setEditingCanceledCallback([this] {
      canvas_->cancel_pencil_cleanup_preview();
    });
  }
  connect(keep_corners_, &QCheckBox::toggled, corner_angle_, &QWidget::setEnabled);
  connect(pencil_cleanup_apply_, &QPushButton::clicked, this, [this] {
    canvas_->cancel_pencil_cleanup_preview();
    canvas_->apply_pencil_cleanup(pencil_cleanup_->value(), corner_angle());
  });
  hide();
}

std::optional<double> PencilCleanupBar::corner_angle() const {
  return keep_corners_->isChecked() ? std::optional{corner_angle_->value()} : std::nullopt;
}

void PencilCleanupBar::sync(bool path_selected, bool primary_is_path, bool recognize_shapes,
                            bool points_selected) {
  recognize_shapes_->setVisible(recognize_shapes);
  title_->setText(points_selected ? QStringLiteral("Clean Up Points") : QStringLiteral("Clean Up"));
  pencil_cleanup_apply_->setAccessibleName(points_selected ? QStringLiteral("Apply cleanup to the selected points")
                                                           : QStringLiteral("Apply path cleanup"));
  setVisible(path_selected);
  pencil_cleanup_apply_->setEnabled(path_selected && primary_is_path);
}

}  // namespace vecto_desktop
