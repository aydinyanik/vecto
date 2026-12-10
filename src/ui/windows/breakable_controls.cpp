#include "breakable_controls.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtWidgets/QHBoxLayout>

namespace vecto::ui::windows {
namespace {
constexpr std::array<const char*, 3> kPatternLabels{"Voronoi", "Radial (glass)", "Splinter (grain)"};
constexpr std::array<core::FracturePattern, 3> kPatterns{
    core::FracturePattern::voronoi, core::FracturePattern::radial, core::FracturePattern::splinter};
}

BreakableControls::BreakableControls(core::EditorServices& editor, std::function<void()> changed,
                                     std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("BreakableControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0); outer->setSpacing(0); outer->setAlignment(Qt::AlignTop);
  const auto group = add_attribute_group(outer, QStringLiteral("Breakable"), this);
  section_ = group.section; section_->setDefaultExpanded(false);
  auto* layout = group.column;
  enabled_ = new MixedStateCheckBox(QStringLiteral("Enabled"), section_);
  enabled_->setObjectName(QString::fromUtf8(core::kFractureEnabled.data(), qsizetype(core::kFractureEnabled.size())));
  enabled_->setAccessibleName(QStringLiteral("Breakable"));
  bind_check_default(enabled_, core::FractureSettings{}.enabled);
  enabled_key_ = authored_property_key(editor_, std::string(core::kFractureEnabled), changed_, failed_, enabled_, this);
  section_->setHeaderWidget(enabled_);
  connect(enabled_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    // Switching breaking on reveals its settings; folding stays view state.
    if (value) section_->setExpanded(true);
    report(editor_.physics.edit_fracture_property(core::kFractureEnabled, value));
  });

  pattern_row_ = new QWidget(this);
  auto* pattern_layout = new QHBoxLayout(pattern_row_); pattern_layout->setContentsMargins(0, 0, 0, 0);
  auto* pattern_label = new QLabel(QStringLiteral("Pattern"), pattern_row_);
  pattern_ = new QComboBox(pattern_row_);
  for (const auto* label : kPatternLabels) pattern_->addItem(QString::fromUtf8(label));
  pattern_->setObjectName(QString::fromUtf8(core::kFracturePattern.data(), qsizetype(core::kFracturePattern.size())));
  pattern_->setAccessibleName(QStringLiteral("Break pattern"));
  bind_combo_default(pattern_, 0);
  pattern_label->setBuddy(pattern_);
  pattern_key_ = authored_property_key(editor_, std::string(core::kFracturePattern), changed_, failed_, pattern_, pattern_row_);
  pattern_layout->addWidget(pattern_key_); pattern_layout->addWidget(pattern_label); pattern_layout->addWidget(pattern_, 1);
  layout->addWidget(pattern_row_);
  connect(pattern_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || index < 0 || index >= int(kPatterns.size())) return;
    report(editor_.physics.edit_fracture_property(core::kFracturePattern,
        std::string(core::fracture_pattern_name(kPatterns[std::size_t(index)]))));
  });

  const core::FractureSettings defaults;
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const auto& spec = core::kFractureNumbers[i];
    const auto units = QString::fromUtf8(spec.units.data(), qsizetype(spec.units.size()));
    auto* row = ui::make_numeric_field(QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())), defaults.*spec.member,
        {.object_name = QString::fromUtf8(spec.id.data(), qsizetype(spec.id.size())),
         .accessible_name = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())) +
             (units.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(units)),
         .minimum = spec.minimum, .maximum = spec.maximum, .decimals = spec.integral ? 0 : 2, .step = spec.step,
         .keyboard_tracking = false},
        this);
    rows_[i] = row; layout->addWidget(row);
    auto* field = row->editor();
    keys_[i] = authored_property_key(editor_, std::string(spec.id), changed_, failed_, field, row);
    row->setLeadingWidget(keys_[i]);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
      if (refreshing_ || !begin()) return;
      const auto& number = core::kFractureNumbers[i];
      const core::AnimationValue typed = number.integral ? core::AnimationValue{std::int64_t(std::llround(value))} : core::AnimationValue{value};
      if (gesture_.check(editor_.physics.edit_fracture_property(number.id, typed))) changed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  }
  const auto row_of = [&](double core::FractureSettings::*member) {
    return rows_[std::size_t(std::ranges::find(core::kFractureNumbers, member, &core::FractureNumber::member) -
                             core::kFractureNumbers.begin())];
  };
  using F = core::FractureSettings;
  pair_property_rows(layout, row_of(&F::threshold), row_of(&F::radius));
  pair_property_rows(layout, row_of(&F::pieces), row_of(&F::generations));
  pair_property_rows(layout, row_of(&F::focus), row_of(&F::grain_angle));
  pair_property_rows(layout, row_of(&F::min_size), row_of(&F::scatter));
  note_ = new QLabel(this); note_->setWordWrap(true); note_->setObjectName(QStringLiteral("physics.fracture.note"));
  layout->addWidget(note_);
}

core::AnimationValue BreakableControls::displayed(const core::RigidBodyIntent& body, std::string_view property) const {
  const auto& document = editor_.session.document();
  if (const auto* track = document.find_base_animation_track(body.owner, property); track && track->enabled)
    if (auto value = core::sample_track(*track, editor_.timeline.current_frame(), core::animation_sampling_rules(property)))
      if (auto settings = body.fracture; core::set_fracture_value(settings, property, *value))
        return *core::fracture_value(settings, property);
  return *core::fracture_value(body.fracture, property);
}

void BreakableControls::refresh() {
  if (gesture_) return;
  const auto& document = editor_.session.document();
  std::vector<const core::RigidBodyIntent*> bodies;
  bool particles = false, soft = false;
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* body = document.physics.rigid_body(id)) {
      particles = particles || core::particle_physics_owner(document, id);
      soft = soft || body->collision_shape == core::CollisionShapeMode::soft_body;
      bodies.push_back(body);
    }
  setVisible(!bodies.empty() && !particles);
  if (bodies.empty() || particles) return;
  refreshing_ = true;
  const QString reason = soft ? QStringLiteral("Soft Bodies deform instead of breaking") : QString{};
  const bool available = reason.isEmpty();
  const auto mixed = [&](std::string_view property) {
    return std::ranges::any_of(bodies, [&](const auto* body) { return displayed(*body, property) != displayed(*bodies.front(), property); });
  };
  {
    const QSignalBlocker blocker(enabled_);
    const bool on = std::get<bool>(displayed(*bodies.front(), core::kFractureEnabled));
    enabled_->setCheckState(mixed(core::kFractureEnabled) ? Qt::PartiallyChecked : on ? Qt::Checked : Qt::Unchecked);
    enabled_->setEnabled(available);
  }
  {
    const QSignalBlocker blocker(pattern_);
    const auto name = std::get<std::string>(displayed(*bodies.front(), core::kFracturePattern));
    const auto pattern = core::parse_fracture_pattern(name).value_or(core::FracturePattern::voronoi);
    set_combo_mixed(*pattern_, mixed(core::kFracturePattern), int(pattern));
    pattern_->setEnabled(available);
  }
  bool splinter = false;
  for (const auto* body : bodies) splinter = splinter || std::get<std::string>(displayed(*body, core::kFracturePattern)) == "splinter";
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const auto& spec = core::kFractureNumbers[i];
    const auto number = [&](const core::RigidBodyIntent& body) {
      const auto value = displayed(body, spec.id);
      if (const auto* integer = std::get_if<std::int64_t>(&value)) return double(*integer);
      return std::get<double>(value);
    };
    set_numeric_mixed(*rows_[i]->editor(), mixed(spec.id), std::optional{number(*bodies.front())});
    rows_[i]->setEnabled(available);
    if (spec.member == &core::FractureSettings::grain_angle) rows_[i]->setVisible(splinter);
    keys_[i]->refresh();
  }
  enabled_key_->refresh(); pattern_key_->refresh();
  note_->setText(available ? QStringLiteral("Breaks at impact time; fragments exist only in the simulation. "
      "Harder hits add up to twice the pieces.") : reason);
  refreshing_ = false;
}

bool BreakableControls::begin() { return gesture_.begin("Edit Breakable"); }

void BreakableControls::report(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_(); refresh();
}

}  // namespace vecto::ui::windows
