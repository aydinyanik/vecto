#include "artboard_physics_controls.hpp"
#include "attribute_group_header.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/physics.hpp"

namespace vecto::ui::windows {

ArtboardPhysicsControls::ArtboardPhysicsControls(core::EditorServices& editor, std::function<void()> changed,
                        std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("artboardPhysicsControls"));
  // These are the active artboard's settings: their gestures need no selection.
  numeric_edit_.set_artboard_scope(true);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
  layout->setAlignment(Qt::AlignTop); layout->setSizeConstraint(QLayout::SetMinimumSize);
  layout->addWidget(group(QStringLiteral("World")));
  const std::array world_fields{
    std::tuple{"gravity_x", "Gravity X", "m/s²", -100., 100., 0., .1, &core::PhysicsWorldIntent::gravity_x},
    std::tuple{"gravity_y", "Gravity Y", "m/s²", -100., 100., 9.81, .1, &core::PhysicsWorldIntent::gravity_y},
    std::tuple{"units_per_meter", "Units per meter", "units/m", 1., 100000., 100., 1., &core::PhysicsWorldIntent::units_per_meter}};
  for (const auto& [id, label, units, low, high, initial, step, member] : world_fields) {
    auto* control = number(QStringLiteral("physics.world.") + QString::fromUtf8(id),
        QString::fromUtf8(label), QString::fromUtf8(units), low, high, initial, step, 3, layout);
    worlds_.push_back({control, member});
    connect(control, &QDoubleSpinBox::valueChanged, this, [this, member](double value) {
      if (!start_number()) return;
      if (const auto world = editor_.physics.physics_world_or_default(editor_.session.active_artboard_id())) {
        if (member == &core::PhysicsWorldIntent::gravity_x || member == &core::PhysicsWorldIntent::gravity_y)
          preview(editor_.physics.edit_physics_number(member == &core::PhysicsWorldIntent::gravity_x ?
              "physics.world.gravity_x" : "physics.world.gravity_y", value));
        else { auto copy = *world; copy.*member = value; preview(editor_.physics.edit_physics_world(copy)); }
      }
    });
  }
  pair_property_rows(layout, worlds_[0].first->parentWidget(), worlds_[1].first->parentWidget());
  layout->addWidget(group(QStringLiteral("Simulation")));
  start_ = number(QStringLiteral("physics.world.start_frame"), QStringLiteral("Simulation start"),
                  QStringLiteral("frame"), -1e9, 1e9, 0, 1, 0, layout);
  start_->setScrubModifierSteps(1, 10);
  connect(start_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (!start_number()) return;
    if (const auto world = editor_.physics.physics_world_or_default(editor_.session.active_artboard_id())) {
      auto copy = *world; copy.start_frame = static_cast<std::int32_t>(std::round(value));
      preview(editor_.physics.edit_physics_world(copy));
    }
  });
  rate_ = new QComboBox(this); rate_->addItems({"60 Hz", "120 Hz"});
  rate_->setObjectName(QStringLiteral("physics.world.tick_rate"));
  rate_->setAccessibleName(QStringLiteral("Physics tick rate"));
  substeps_ = new QComboBox(this); substeps_->addItems({"1 substep", "2 substeps", "4 substeps", "8 substeps"});
  substeps_->setObjectName(QStringLiteral("physics.world.substeps"));
  substeps_->setAccessibleName(QStringLiteral("Physics solver substeps"));
  bind_combo_default(rate_, 0); bind_combo_default(substeps_, 2);
  { auto* row = new QHBoxLayout; row->setContentsMargins(0, 0, 0, 0); row->setSpacing(4);
    row->addWidget(rate_); row->addWidget(substeps_); layout->addLayout(row); }
  for (auto* combo : {rate_, substeps_}) connect(combo, &QComboBox::currentIndexChanged, this, [this](int) {
    if (refreshing_) return;
    if (const auto world = editor_.physics.physics_world_or_default(editor_.session.active_artboard_id())) {
      auto copy = *world; copy.tick_rate = rate_->currentIndex() == 0 ? 60 : 120;
      copy.substeps = 1u << substeps_->currentIndex(); finish(editor_.physics.edit_physics_world(copy));
    }
  });
  multithreading_ = new PhysicsMultithreadingControl(editor_, changed_, failed_, false, this);
  layout->addWidget(multithreading_);
  auto* reset = new QPushButton(QStringLiteral("Reset Simulation"), this);
  reset->setObjectName(QStringLiteral("physics.world.reset"));
  reset->setAccessibleName(reset->text()); layout->addWidget(reset);
  connect(reset, &QPushButton::clicked, this, [this] { finish(editor_.physics.reset_simulation()); });
  layout->addWidget(group(QStringLiteral("Walls")));
  const std::array<QString, 4> wall_labels{QStringLiteral("Left"), QStringLiteral("Top"),
                                           QStringLiteral("Right"), QStringLiteral("Bottom")};
  const core::PhysicsWorldIntent defaults;
  std::array<QWidget*, 4> wall_rows{};
  for (std::size_t i = 0; i < walls_.size(); ++i) {
    auto* wall = new MixedStateCheckBox(wall_labels[i], this, defaults.walls[i]); walls_[i] = wall;
    const auto property = core::kPhysicsWalls[i];
    wall->setObjectName(QString::fromUtf8(property.data(), int(property.size())));
    wall->setAccessibleName(wall_labels[i] + QStringLiteral(" wall")); bind_check_default(wall, defaults.walls[i]);
    auto* key = authored_property_key(editor_, std::string(property), changed_, failed_, wall, this);
    keys_.push_back(key);
    wall_rows[i] = new ComponentKeyRow(wall, key, this); layout->addWidget(wall_rows[i]);
    connect(wall, &QCheckBox::clicked, this, [this, i](bool on) {
      if (!refreshing_) finish(editor_.physics.edit_physics_wall(i, on));
    });
  }
  pair_property_rows(layout, wall_rows[0], wall_rows[2]);
  pair_property_rows(layout, wall_rows[1], wall_rows[3]);
  constrain_property_content(this);
  refresh();
}

void ArtboardPhysicsControls::refresh() {
  if (numeric_edit_) return;
  refreshing_ = true;
  const auto world = editor_.physics.physics_world_or_default(editor_.session.active_artboard_id());
  multithreading_->refresh();
  for (const auto& [control, member] : worlds_) {
    const QSignalBlocker blocker(control); control->setEnabled(world.has_value());
    if (world) {
      double value = (*world).*member;
      if (const auto* track = editor_.session.document().find_base_animation_track(world->artboard, control->objectName().toStdString()))
        if (const auto sample = core::sample_track(*track, editor_.timeline.current_frame()))
          if (const auto* number = std::get_if<double>(&*sample)) value = *number;
      control->setValue(value);
    }
  }
  { const QSignalBlocker blocker(start_); start_->setEnabled(world.has_value());
    start_->setRange(editor_.timeline.active_timeline().playback_start, editor_.timeline.active_timeline().playback_end);
    if (world) start_->setValue(world->start_frame); }
  rate_->setEnabled(world.has_value()); substeps_->setEnabled(world.has_value());
  for (std::size_t i = 0; i < walls_.size(); ++i) {
    const QSignalBlocker blocker(walls_[i]); walls_[i]->setEnabled(world.has_value());
    if (!world) continue;
    bool on = world->walls[i];
    const auto* track = editor_.session.document().find_base_animation_track(world->artboard, std::string(core::kPhysicsWalls[i]));
    if (track && track->enabled)
      if (const auto sample = core::sample_track(*track, editor_.timeline.current_frame()))
        if (const auto* value = std::get_if<bool>(&*sample)) on = *value;
    walls_[i]->setChecked(on);
  }
  if (world) { rate_->setCurrentIndex(world->tick_rate == 60 ? 0 : 1);
    substeps_->setCurrentIndex(world->substeps == 1 ? 0 : world->substeps == 2 ? 1 : world->substeps == 4 ? 2 : 3); }
  for (auto* key : keys_) key->refresh();
  refreshing_ = false;
}

ui::ScrubbableDoubleSpinBox* ArtboardPhysicsControls::number(QString id, QString label, QString units, double low,
    double high, double initial, double step, int decimals, QVBoxLayout* layout) {
  auto* row = new ui::NumericField(label, initial, this); layout->addWidget(row);
  auto* field = row->editor();
  if (id == "physics.world.gravity_x" || id == "physics.world.gravity_y") {
    auto* key = authored_property_key(editor_, id.toStdString(), changed_, failed_, field, row);
    row->setLeadingWidget(key); keys_.push_back(key);
  }
  field->setObjectName(id); field->setAccessibleName(label + " (" + units + ")");
  field->setRange(low, high); field->setDecimals(decimals); field->setSingleStep(step); field->setScrubStep(step);
  field->setKeyboardTracking(false); field->setValue(initial);
  field->setEditingCanceledCallback([this] { numeric_edit_.cancel(); });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { numeric_edit_.commit(); });
  return field;
}

QLabel* ArtboardPhysicsControls::group(QString title) {
  auto* label = new AttributeGroupTitle(title, this);
  label->setObjectName(QStringLiteral("artboardPhysicsCategory"));
  return label;
}

bool ArtboardPhysicsControls::start_number() {
  return !refreshing_ && numeric_edit_.begin("Artboard Physics");
}

void ArtboardPhysicsControls::preview(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

void ArtboardPhysicsControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_(); refresh();
}

}  // namespace vecto::ui::windows
