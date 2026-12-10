#include "point_cloud_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"

namespace vecto::ui::windows {

void PointCloudControls::set_preview(std::function<void()> callback) { preview_ = std::move(callback); }

PointCloudControls::PointCloudControls(core::EditorServices& editor, ProductCanvas& canvas,
                   std::function<void()> changed,
                   std::function<void(QString)> failed,
                   QWidget* parent)
  : QWidget(parent), editor_(editor), canvas_(canvas),
      changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("PointCloudControls"));
  setAccessibleName(QStringLiteral("Manual Point Cloud controls"));
  auto* layout = new QVBoxLayout(this);
  layout->setSizeConstraint(QLayout::SetMinimumSize);
  layout->setContentsMargins(4, 4, 4, 4); layout->setSpacing(6);
  heading_ = new QLabel(this);
  heading_->setObjectName(QStringLiteral("PointCloudCount"));
  layout->addWidget(heading_);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Brush"), this));

  auto* modes = new QWidget(this);
  modes->setMinimumHeight(72);
  auto* mode_grid = new QGridLayout(modes);
  mode_grid->setContentsMargins(0, 0, 0, 0); mode_grid->setSpacing(3);
  mode_grid->setRowMinimumHeight(0, 34);
  mode_grid->setRowMinimumHeight(1, 34);
  static constexpr std::array<const char*, 8> labels{
      "Place", "Spray", "Draw", "Grab", "Erase", "Relax", "Orient", "Value"};
  for (std::size_t index = 0; index < mode_buttons_.size(); ++index) {
    auto* button = new QPushButton(QString::fromLatin1(labels[index]), modes);
    button->setCheckable(true);
    button->setMinimumHeight(32);
    button->setObjectName(QStringLiteral("PointCloudBrush") +
                          QString::fromLatin1(labels[index]));
    connect(button, &QPushButton::clicked, this, [this, index] {
      edit_brush_mode(static_cast<core::PointCloudBrushMode>(index));
    });
    bind_property_default(button, core::PointCloudBrushSettings{}.mode,
                          [this](auto value) { edit_brush_mode(value); });
    mode_grid->addWidget(button, static_cast<int>(index / 4),
                        static_cast<int>(index % 4));
    mode_buttons_[index] = button;
  }
  layout->addWidget(modes);

  radius_ = numeric(QStringLiteral("Radius"), 24.0, 1.0, 1000.0, 1.0,
      [](auto& value, double next) { value.radius = next; });
  density_ = numeric(QStringLiteral("Density"), 0.5, 0.0, 1000.0, 0.1,
      [](auto& value, double next) { value.density = next; });
  spacing_ = numeric(QStringLiteral("Spacing"), 12.0, 0.5, 1000.0, 0.5,
      [](auto& value, double next) { value.spacing = next; });
  strength_ = numeric(QStringLiteral("Strength %"), 100.0, 0.0, 100.0, 1.0,
      [](auto& value, double next) { value.strength = next / 100.0; });
  flow_ = numeric(QStringLiteral("Flow %"), 100.0, 0.0, 100.0, 1.0,
      [](auto& value, double next) { value.flow = next / 100.0; });
  randomness_ = numeric(QStringLiteral("Randomness %"), 0.0, 0.0, 100.0, 1.0,
      [](auto& value, double next) { value.randomness = next / 100.0; });
  rotation_ = numeric(QStringLiteral("Rotation °"), 0.0, -360.0, 360.0, 1.0,
      [](auto& value, double next) { value.rotation = next; });
  value_ = numeric(QStringLiteral("Value"), 1.0, 0.0, 1.0, 0.01,
      [](auto& value, double next) { value.value = next; });
  value_randomness_ = numeric(QStringLiteral("Randomize Value %"),
      0.0, 0.0, 100.0, 1.0,
      [](auto& value, double next) { value.value_randomness = next / 100.0; });
  // Brush rows pair by kind; each mode still shows only its applicable values.
  for (auto* field : {radius_, spacing_, density_, flow_, strength_, randomness_})
    layout->addWidget(field);
  pair_property_rows(layout, radius_, spacing_);
  pair_property_rows(layout, density_, flow_);
  pair_property_rows(layout, strength_, randomness_);
  values_title_ = new AttributeGroupTitle(QStringLiteral("Value and Orientation"), this);
  layout->addWidget(values_title_);
  for (auto* field : {rotation_, value_, value_randomness_}) layout->addWidget(field);
  pair_property_rows(layout, value_, value_randomness_);

  orient_to_stroke_ = new QCheckBox(
      QStringLiteral("Bake stroke orientation into new points"), this);
  orient_to_stroke_->setObjectName(QStringLiteral("PointCloudOrientToStroke"));
  bind_check_default(orient_to_stroke_, core::PointCloudBrushSettings{}.orient_to_stroke);
  connect(orient_to_stroke_, &QCheckBox::toggled, this, [this](bool checked) {
    if (refreshing_) return;
    auto settings = canvas_.point_cloud_brush();
    settings.orient_to_stroke = checked;
    canvas_.set_point_cloud_brush(settings);
  });
  layout->addWidget(orient_to_stroke_);
  auto* shortcuts = new QLabel(
      QStringLiteral("Hold Shift for Relax · Hold Ctrl for Erase · Alt-drag left/right to resize"),
      this);
  shortcuts->setWordWrap(true); layout->addWidget(shortcuts);

  display_ = new PointSourceDisplayControls(editor_, false, changed_, failed_, this);
  display_->set_preview([this] {
    if (preview_) preview_(); else { canvas_.submit_scene(); changed_(); }
  });
  layout->addWidget(display_);

  clear_ = new QPushButton(QStringLiteral("Clear"), this);
  clear_->setObjectName(QStringLiteral("ClearPointCloud"));
  connect(clear_, &QPushButton::clicked, this, [this] {
    // Never joins another owner's open edit; this action is its own undo step.
    if (!selected_cloud() || editor_.session.transaction_active() || !display_edit_.begin("Clear Point Cloud")) return;
    update_cloud([](auto& cloud) { cloud.points.clear(); });
    display_edit_.commit();
  });
  layout->addWidget(clear_, 0, Qt::AlignLeft);
  point_ids_ = new PointIdentityControls(editor_, changed_,
      [this] { canvas_.submit_scene(); }, failed_, this);
  layout->addWidget(point_ids_);
  layout->addStretch(1);
  refresh();
}

void PointCloudControls::refresh() {
  point_ids_->refresh(canvas_.node_tool_active());
  refreshing_ = true;
  const auto* cloud = selected_cloud();
  const bool locked = cloud && editor_.session.document().effective_lock(
      cloud->id, core::LockScope::transform);
  setEnabled(std::ranges::any_of(editor_.session.inspected_selection().ordered,
      [this](const auto& id) { return editor_.session.document().find_point_cloud(id); }));
  if (cloud) {
    heading_->setText(QStringLiteral("Manual Point Cloud · %1 points")
                          .arg(static_cast<qulonglong>(cloud->points.size())));
    clear_->setEnabled(!locked && !cloud->points.empty());
  } else {
    heading_->setText(QStringLiteral("Point Clouds"));
    clear_->setEnabled(false);
  }
  display_->refresh();
  refreshing_ = false;
  refresh_brush();
}

void PointCloudControls::refresh_brush() {
  refreshing_ = true;
  const auto* cloud = selected_cloud();
  const bool locked = cloud && editor_.session.document().effective_lock(
      cloud->id, core::LockScope::transform);
  const auto settings = canvas_.point_cloud_brush();
  if (const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
    for(auto* field:{radius_,spacing_}) field->editor()->setLengthUnit(board->settings.unit);
  for (std::size_t index = 0; index < mode_buttons_.size(); ++index) {
    mode_buttons_[index]->setChecked(static_cast<std::size_t>(settings.mode) == index &&
                                     canvas_.point_cloud_tool_active());
    mode_buttons_[index]->setEnabled(cloud && !locked);
  }
  for (auto* field : {radius_, density_, spacing_, strength_, flow_, randomness_,
                      rotation_, value_, value_randomness_})
    field->setEnabled(cloud && !locked);
  orient_to_stroke_->setEnabled(cloud && !locked);
  set_value(radius_, settings.radius); set_value(density_, settings.density);
  set_value(spacing_, settings.spacing); set_value(strength_, settings.strength * 100.0);
  set_value(flow_, settings.flow * 100.0); set_value(randomness_, settings.randomness * 100.0);
  set_value(rotation_, settings.rotation); set_value(value_, settings.value);
  set_value(value_randomness_, settings.value_randomness * 100.0);
  orient_to_stroke_->setChecked(settings.orient_to_stroke);
  const auto mode = settings.mode;
  radius_->setVisible(mode == core::PointCloudBrushMode::spray ||
      mode == core::PointCloudBrushMode::grab || mode == core::PointCloudBrushMode::erase ||
      mode == core::PointCloudBrushMode::relax || mode == core::PointCloudBrushMode::orient ||
      mode == core::PointCloudBrushMode::value);
  density_->setVisible(mode == core::PointCloudBrushMode::spray);
  spacing_->setVisible(mode == core::PointCloudBrushMode::spray ||
      mode == core::PointCloudBrushMode::draw || mode == core::PointCloudBrushMode::relax);
  strength_->setVisible(mode == core::PointCloudBrushMode::erase ||
                        mode == core::PointCloudBrushMode::orient);
  flow_->setVisible(mode == core::PointCloudBrushMode::relax ||
      mode == core::PointCloudBrushMode::orient || mode == core::PointCloudBrushMode::value);
  randomness_->setVisible(mode == core::PointCloudBrushMode::orient);
  const bool creates = mode == core::PointCloudBrushMode::place ||
      mode == core::PointCloudBrushMode::spray || mode == core::PointCloudBrushMode::draw;
  rotation_->setVisible(creates); rotation_->setEnabled(cloud && !locked &&
      (!settings.orient_to_stroke || mode == core::PointCloudBrushMode::place));
  value_->setVisible(creates || mode == core::PointCloudBrushMode::value);
  value_randomness_->setVisible(mode == core::PointCloudBrushMode::value);
  orient_to_stroke_->setVisible(mode == core::PointCloudBrushMode::spray ||
                                mode == core::PointCloudBrushMode::draw);
  values_title_->setVisible(!rotation_->isHidden() || !value_->isHidden() ||
      !value_randomness_->isHidden() || !orient_to_stroke_->isHidden());
  refreshing_ = false;
}

void PointCloudControls::edit_brush_mode(core::PointCloudBrushMode value) {
  auto settings = canvas_.point_cloud_brush(); settings.mode = value;
  canvas_.set_point_cloud_brush(settings); canvas_.activate_point_cloud_tool();
}

vecto::ui::NumericField* PointCloudControls::numeric(QString label, double initial, double minimum,
                                 double maximum, double step,
                                 BrushSetter setter) {
  auto* field = vecto::ui::make_numeric_field(label, initial, {.minimum=minimum, .maximum=maximum,
      .decimals=step < 0.1 ? 2 : 1, .step=step, .scrub=step * 0.25}, this);
  connect(field->editor(), &QDoubleSpinBox::valueChanged,
          this, [this, setter = std::move(setter)](double value) {
    if (refreshing_) return;
    auto settings = canvas_.point_cloud_brush(); setter(settings, value);
    canvas_.set_point_cloud_brush(settings);
  });
  return field;
}

void PointCloudControls::set_value(vecto::ui::NumericField* field, double value) {
  const QSignalBlocker blocker(field->editor()); field->editor()->setValue(value);
}

const core::PointCloudIntent* PointCloudControls::selected_cloud() const {
return editor_.session.inspected_selection().primary && editor_.session.inspected_selection().ordered.size() == 1
? editor_.session.document().find_point_cloud(*editor_.session.inspected_selection().primary) : nullptr;
}

}  // namespace vecto::ui::windows
