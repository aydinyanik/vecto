#include "speed_lines_effect_controls.hpp"
#include "menu_button.hpp"
#include "object_reference_picker.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
}
SpeedLinesEffectControls::SpeedLinesEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("SpeedLinesEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  // Collapsible groups from the shared table; related values share a row.
  for (const auto& section : speed_lines_inspector_sections) {
    auto* outer = layout_;
    QWidget* content = nullptr;
    if (!section.title.empty()) {
      content = new QWidget(this); layout_ = new QVBoxLayout(content);
      layout_->setContentsMargins(0, 2, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
    }
    for (const auto& row : section.rows) {
      auto* first = field(row.first);
      auto* second = row.second.empty() ? nullptr : field(row.second);
      if (first && second) pair_property_rows(layout_, first, second);
    }
    if (!content) continue;
    layout_ = outer;
    auto* fold = new CollapsibleAttributeSection(text(section.title), content, this);
    fold->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum); add(fold);
  }
  hide();
}
SpeedLinesEffectControls::~SpeedLinesEffectControls() {
  destroying_ = true; for (const auto& c : colors_) c.control->cancelEditing();
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool SpeedLinesEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void SpeedLinesEffectControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture(); if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::speed_lines; setVisible(active_); if (active_) refresh();
}
auto SpeedLinesEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::speed_lines)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect); if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::speed_lines)
      result.push_back({t, found->speed_lines, found->speed_lines_center, found->speed_lines_path});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> SpeedLinesEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_) for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}
void SpeedLinesEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] { refresh(); changed_(); }, failed_, this);
}
core::EffectProperties SpeedLinesEffectControls::patch(const P& value) { core::EffectProperties p; p.speed_lines = value; return p; }
void SpeedLinesEffectControls::add(QWidget* widget, std::string_view applies) {
  layout_->addWidget(widget); if (!applies.empty()) visibility_.push_back({widget, std::string(applies)});
}
QWidget* SpeedLinesEffectControls::field(std::string_view id) {
  QWidget* widget = nullptr;
  if (id == "speed_lines.preset") widget = presets();
  else if (id == "speed_lines.layout")
    widget = combo("Layout", "speed_lines.layout", &S::layout, &P::layout, core::speed_lines_layout_labels);
  else if (id == "speed_lines.style")
    widget = combo("Style", "speed_lines.style", &S::style, &P::style, core::speed_lines_style_labels);
  else if (id == "speed_lines.placement")
    widget = combo("Placement", "speed_lines.placement", &S::placement, &P::placement, core::speed_lines_placement_labels);
  else if (id == "speed_lines.frame")
    widget = combo("Frame", "speed_lines.frame", &S::frame, &P::frame, core::speed_lines_frame_labels);
  else if (id == "speed_lines.grow_from")
    widget = combo("Grow From", "speed_lines.grow_from", &S::grow_from, &P::grow_from, core::speed_lines_grow_from_labels);
  else if (id == "speed_lines.path_object" || id == "speed_lines.center_object") widget = picker(id == "speed_lines.path_object");
  else if (id == "speed_lines.sample_input_color") widget = sample_input();
  else if (core::find_speed_lines_property(id)) widget = number(id);
  else if (core::find_speed_lines_integer(id)) widget = integer(id);
  else for (const auto& slot : core::speed_lines_color_slots()) if (slot.id == id) widget = color(slot);
  if (widget) add(widget, id);
  return widget;
}
QWidget* SpeedLinesEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this); auto* layout = new QHBoxLayout(widget); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* caption = new QLabel(label, widget); caption->setBuddy(field); layout->addWidget(caption); layout->addWidget(field, 1); return widget;
}
QWidget* SpeedLinesEffectControls::number(std::string_view id) {
  const auto& spec = *core::find_speed_lines_property(id);
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value * spec.display_scale,
      {.accessible_name = QStringLiteral("Speed Lines ") + label, .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale, .decimals = 2, .step = spec.display_scale == 1. && spec.maximum <= 4. ? .05 : 1.,
       .suffix = text(spec.suffix)}, this);
  auto* field = wrapper->editor(); bind(field, std::string(spec.id));
  updates_.push_back([field, &spec](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
        first * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return; P p; p.*spec.patch = std::clamp(value / spec.display_scale, spec.minimum, spec.maximum); stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
QWidget* SpeedLinesEffectControls::integer(std::string_view id) {
  const auto& spec = *core::find_speed_lines_integer(id);
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, spec.default_value, {.accessible_name = QStringLiteral("Speed Lines ") + label,
      .minimum = double(spec.minimum), .maximum = double(spec.maximum), .decimals = 0, .step = 1}, this);
  auto* field = wrapper->editor(); bind(field, std::string(spec.id));
  updates_.push_back([field, &spec](const Entries& entries) {
    const auto first = entries.front().settings.*spec.member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }), first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec](double value) {
    if (refreshing_) return; P p;
    p.*spec.patch = std::clamp<std::int32_t>(std::int32_t(std::lround(value)), spec.minimum, spec.maximum); stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
QWidget* SpeedLinesEffectControls::sample_input() {
  auto* field = new MixedStateCheckBox("Sample Input Color", this, false); field->setAccessibleName("Speed Lines Sample Input Color");
  bind(field, "speed_lines.sample_input_color");
  updates_.push_back([field](const Entries& entries) {
    const bool first = entries.front().settings.sample_input_color;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.sample_input_color != first; });
    const QSignalBlocker blocker(field); field->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(field, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return; P p; p.sample_input_color = value == Qt::Checked; apply(patch(p));
  });
  return field;
}
QWidget* SpeedLinesEffectControls::picker(bool path) {
  const auto id = path ? std::string("speed_lines.path_object") : std::string("speed_lines.center_object");
  const auto label = path ? QStringLiteral("Guide Path") : QStringLiteral("Center Object");
  auto* field = make_object_reference_picker(editor_, this, QString::fromStdString(id), label,
      [this, path](std::optional<core::Uuid> value) {
        core::EffectProperties p; if (path) p.speed_lines_path.emplace(value); else p.speed_lines_center.emplace(value); apply(p);
      });
  bind(field, id);
  updates_.push_back([field, path](const Entries& entries) {
    const auto first = path ? entries.front().path : entries.front().center;
    field->setReference(first);
    field->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return (path ? t.path : t.center) != first; }));
  });
  return row(label, field);
}
QWidget* SpeedLinesEffectControls::presets() {
  // A preset is one undoable edit of the line shape; Center, clear zone, Seed and colors stay.
  auto* button = new MenuButton(this);
  button->setObjectName("SpeedLinesPresets"); button->setText("Choose Preset"); button->setAccessibleName("Speed Lines Presets");
  auto* menu = new QMenu(button);
  for (std::size_t i = 0; i < core::speed_lines_preset_labels.size(); ++i)
    connect(menu->addAction(text(core::speed_lines_preset_labels[i])), &QAction::triggered, this,
            [this, i] { apply(patch(core::speed_lines_preset(core::SpeedLinesPreset(i)))); });
  button->setMenu(menu);
  return row("Preset", button);
}
CompactAppearanceColorControl* SpeedLinesEffectControls::color(const core::SpeedLinesColorSlot& slot) {
  auto* control = new CompactAppearanceColorControl(text(slot.label), false,
      {[this] { return begin(); }, [this, &slot](core::Color value) { preview_color(slot, value); },
       [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}, {}}, this, S{}.*slot.member, true);
  control->setObjectName(text(slot.id)); control->setStableSamplingSource(true);
  control->configureAnimation(editor_, [this, &slot] { return addresses(slot.id); }, [this] { refresh(); changed_(); }, failed_);
  control->setPickerSamplingCallbacks([this, &slot] { picker_sample_.begin(editor_, addresses(slot.id)); }, [this] {
    const auto result = picker_sample_.preview(editor_, 0.0); picker_sample_.clear();
    if (!gesture_.check(result)) return; refresh_values(); previewed_();
  });
  control->setSamplePreview([this, &slot](core::Color value) { preview_color(slot, value, true); });
  colors_.push_back({control, &slot});
  return control;
}
void SpeedLinesEffectControls::preview_color(const core::SpeedLinesColorSlot& slot, core::Color value, bool rgb_only) {
  if (!begin()) return;
  std::vector<core::AnimationSample> values;
  for (const auto& t : targets()) {
    if (rgb_only) value.alpha = (t.settings.*slot.member).alpha;
    values.push_back({{}, t.selection.definition, core::effect_animation_property(t.selection.effect, slot.id), value});
  }
  if (!gesture_.check(editor_.colors.edit_color_values(values, "Edit Speed Lines Color"))) return;
  refresh_values(); previewed_();
}
void SpeedLinesEffectControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release(); gesture_start_.clear(); picker_sample_.clear(); for (const auto& c : colors_) c.control->cancelEditing();
}
bool SpeedLinesEffectControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Speed Lines", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool SpeedLinesEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p))) return false;
  previewed_(); return true;
}
void SpeedLinesEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return; if (gesture_) gesture_.commit(); if (stream(p)) gesture_.commit();
}
void SpeedLinesEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return; refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void SpeedLinesEffectControls::refresh_values() {
  const auto entries = targets(); if (entries.empty()) return;
  const bool previous = refreshing_; refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  for (const auto& c : colors_) {
    const auto first = entries.front().settings.*c.slot->member; c.control->setColor(first);
    c.control->setMixedColor(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*c.slot->member != first; }));
  }
  for (const auto& [widget, property] : visibility_)
    widget->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
      return core::speed_lines_property_applies(t.settings, property, true);
    }));
  bindings_.refresh(); refreshing_ = previous;
}
void SpeedLinesEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { if (!gestureActive()) refresh_values(); });
}
} // namespace vecto::ui::windows
