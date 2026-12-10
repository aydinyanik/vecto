#include "rain_drops_effect_controls.hpp"

#include "attribute_help.hpp"
#include "collapsible_attribute_section.hpp"
#include "menu_button.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), qsizetype(value.size()));
}

// Related values share a row; the untitled first section stays unfolded.
struct Row final {
  std::string_view first, second{};
};
struct Section final {
  std::string_view title;
  std::span<const Row> rows;
};
constexpr Row kRain[]{
    {"rain_drops.amount"},
    {"rain_drops.drop_size", "rain_drops.size_variation"},
    {"rain_drops.max_size", "rain_drops.splatter"},
    {"rain_drops.mist", "rain_drops.mist_size"}};
constexpr Row kCondensation[]{
    {"rain_drops.condensation", "rain_drops.fog_blur"},
    {"rain_drops.condensation_size", "rain_drops.regrow"}};
constexpr Row kForces[]{
    {"rain_drops.gravity", "rain_drops.gravity_angle"},
    {"rain_drops.wind_strength", "rain_drops.wind_direction"},
    {"rain_drops.gust", "rain_drops.gust_speed"}};
constexpr Row kMotion[]{
    {"rain_drops.slide_speed", "rain_drops.heavy_speed"},
    {"rain_drops.split", "rain_drops.trail_merge"},
    {"rain_drops.stickiness", "rain_drops.stutter"},
    {"rain_drops.wander", "rain_drops.wander_scale"}};
constexpr Row kMerging[]{
    {"rain_drops.attraction", "rain_drops.attraction_range"},
    {"rain_drops.neck", "rain_drops.jiggle"}};
constexpr Row kTrails[]{
    {"rain_drops.trail_width", "rain_drops.trail_time"},
    {"rain_drops.thinning", "rain_drops.trail_beads"},
    {"rain_drops.bead_spacing", "rain_drops.bead_size"},
    {"rain_drops.film", "rain_drops.film_width"},
    {"rain_drops.film_fade", "rain_drops.evaporation"}};
constexpr Row kShape[]{
    {"rain_drops.stretch", "rain_drops.irregularity"}};
constexpr Row kHeight[]{
    {"rain_drops.height"},
    {"rain_drops.flatten", "rain_drops.roundness"}};
constexpr Row kSimulation[]{
    {"rain_drops.pre_roll"},
    {"rain_drops.max_drops", "rain_drops.seed"}};
constexpr Row kGeneral[]{{"rain_drops.preset"}};
constexpr std::array<Section, 10> kSections{{
    {"", kGeneral},
    {"Rain", kRain},
    {"Condensation", kCondensation},
    {"Forces", kForces},
    {"Motion", kMotion},
    {"Merging", kMerging},
    {"Trails", kTrails},
    {"Shape", kShape},
    {"Height", kHeight},
    {"Simulation", kSimulation}}};
} // namespace

RainDropsEffectControls::RainDropsEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("RainDropsEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  for (const auto& section : kSections) {
    auto* outer = layout_;
    QWidget* content = nullptr;
    if (!section.title.empty()) {
      content = new QWidget(this);
      layout_ = new QVBoxLayout(content);
      layout_->setContentsMargins(0, 2, 0, 0);
      layout_->setSpacing(5);
      layout_->setAlignment(Qt::AlignTop);
    }
    for (const auto& row : section.rows) {
      auto* first = field(row.first);
      layout_->addWidget(first);
      if (row.second.empty()) continue;
      auto* second = field(row.second);
      layout_->addWidget(second);
      pair_property_rows(layout_, first, second);
    }
    if (!content) continue;
    layout_ = outer;
    auto* fold = new CollapsibleAttributeSection(text(section.title), content, this);
    fold->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    layout_->addWidget(fold);
  }
  hide();
}

RainDropsEffectControls::~RainDropsEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool RainDropsEffectControls::gestureActive() const {
  return static_cast<bool>(gesture_);
}

void RainDropsEffectControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture();
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::rain_drops;
  setVisible(active_);
  if (active_) refresh();
}

auto RainDropsEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::rain_drops)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == target; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::rain_drops) {
      result.push_back({target, found->rain_drops});
    }
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> RainDropsEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (!active_) return result;
  for (const auto& target : targets()) {
    result.push_back({target.selection.definition, core::effect_animation_property(target.selection.effect, name)});
  }
  return result;
}

void RainDropsEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field,
      {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] {
        refresh();
        changed_();
      },
      failed_, this);
}

core::EffectProperties RainDropsEffectControls::patch(const P& value) {
  core::EffectProperties properties;
  properties.rain_drops = value;
  return properties;
}

QWidget* RainDropsEffectControls::field(std::string_view id) {
  if (id == "rain_drops.preset") return presets();
  if (const auto* property = core::find_rain_drops_property(id)) return number(*property);
  return integer(*core::find_rain_drops_integer(id));
}

QWidget* RainDropsEffectControls::number(const core::RainDropsProperty& spec) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value * spec.display_scale,
      {.accessible_name = QStringLiteral("Rain Drops ") + label,
       .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale,
       .decimals = spec.step < 1. ? 2 : 1,
       .step = spec.step,
       .suffix = text(spec.suffix)},
      this);
  auto* field = wrapper->editor();
  bind(field, std::string(spec.id));
  updates_.push_back([field, &spec](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& target) {
      return target.settings.*spec.member != first;
    });
    set_numeric_mixed(*field, mixed, first * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return;
    P edit;
    edit.*spec.patch = std::clamp(value / spec.display_scale, spec.minimum, spec.maximum);
    stream(patch(edit));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}

QWidget* RainDropsEffectControls::integer(const core::RainDropsInteger& spec) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value,
      {.accessible_name = QStringLiteral("Rain Drops ") + label,
       .minimum = double(spec.minimum),
       .maximum = double(spec.maximum),
       .decimals = 0,
       .step = 1},
      this);
  auto* field = wrapper->editor();
  bind(field, std::string(spec.id));
  updates_.push_back([field, &spec](const Entries& entries) {
    const auto first = entries.front().settings.*spec.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& target) {
      return target.settings.*spec.member != first;
    });
    set_numeric_mixed(*field, mixed, first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return;
    P edit;
    edit.*spec.patch = std::clamp<std::int32_t>(std::int32_t(std::lround(value)), spec.minimum, spec.maximum);
    stream(patch(edit));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}

QWidget* RainDropsEffectControls::presets() {
  auto* button = new MenuButton(this);
  button->setObjectName("RainDropsPresets");
  button->setText("Choose Preset");
  button->setAccessibleName("Rain Drops Presets");
  bind_attribute_help(button, QStringLiteral("RainDropsPresets"));
  auto* menu = new QMenu(button);
  for (std::size_t index = 0; index < core::rain_drops_preset_labels.size(); ++index) {
    connect(menu->addAction(text(core::rain_drops_preset_labels[index])), &QAction::triggered, this, [this, index] {
      apply(patch(core::rain_drops_preset(core::RainDropsPreset(index))));
    });
  }
  button->setMenu(menu);
  auto* widget = new QWidget(this);
  auto* row = new QHBoxLayout(widget);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(5);
  auto* caption = new QLabel("Preset", widget);
  caption->setBuddy(button);
  row->addWidget(caption);
  row->addWidget(button, 1);
  return widget;
}

void RainDropsEffectControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release();
  gesture_start_.clear();
}

bool RainDropsEffectControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Rain Drops", [this]() -> const Entries& {
    return gesture_start_ = targets();
  });
}

bool RainDropsEffectControls::stream(const core::EffectProperties& properties) {
  if (refreshing_ || !begin()) return false;
  if (!gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) return false;
  previewed_();
  return true;
}

void RainDropsEffectControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(properties)) gesture_.commit();
}

void RainDropsEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
  } else {
    changed_();
  }
}

void RainDropsEffectControls::refresh_values() {
  const auto entries = targets();
  if (entries.empty()) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
  refreshing_ = previous;
}

void RainDropsEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& target : targets()) {
    structure.push_back(target.selection.definition.text());
    structure.push_back(target.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) {
    refresh_.bind_sampled([this] {
      if (!gestureActive()) refresh_values();
    });
  }
}
} // namespace vecto::ui::windows
