#include "deflicker_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <algorithm>
#include <map>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
QString tooltip(std::string_view property) { return attribute_tooltip(QStringLiteral("effect.item.") + text(property)); }
}
DeflickerEffectControls::DeflickerEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("DeflickerEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  std::map<std::string, QWidget*, std::less<>> rows;
  for (const auto& spec : core::kDeflickerParameters) {
    const auto label = text(spec.label);
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::DeflickerSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Deflicker ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : spec.length ? QStringLiteral(" px") : QString{}}, this);
    auto* field = wrapper->editor();
    field->setToolTip(tooltip(id));
    bind(field, id);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !begin()) return;
      core::DeflickerPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.deflicker = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    rows[id] = wrapper;
  }
  const auto pair = [&](const char* first, const char* second) {
    auto* a = rows.at(first); auto* b = rows.at(second);
    layout_->addWidget(a); layout_->addWidget(b); pair_property_rows(layout_, a, b);
  };
  pair("deflicker.strength", "deflicker.window");
  auto* lighting = new AttributeGroupTitle(QStringLiteral("Lighting"), this);
  lighting->setObjectName("deflicker.lightingSection"); layout_->addWidget(lighting);
  pair("deflicker.lighting", "deflicker.color");
  pair("deflicker.region", "deflicker.tolerance");
  auto* detail = new AttributeGroupTitle(QStringLiteral("Detail"), this);
  detail->setObjectName("deflicker.detailSection"); layout_->addWidget(detail);
  layout_->addWidget(rows.at("deflicker.detail"));
  layout_->addWidget(motion());
  hide();
}
DeflickerEffectControls::~DeflickerEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
QWidget* DeflickerEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this); auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5);
  field->setParent(widget);
  auto* caption = new QLabel(label, widget); caption->setBuddy(field);
  layout->addWidget(caption); layout->addWidget(field, 1);
  return widget;
}
QWidget* DeflickerEffectControls::motion() {
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Deflicker Motion From")); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : core::deflicker_motion_labels) combo->addItem(text(label));
  combo->setToolTip(tooltip("deflicker.motion")); bind(combo, "deflicker.motion");
  updates_.push_back([combo](const Entries& entries) {
    const auto first = entries.front().settings.motion;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.motion != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto submit = [this](core::DeflickerMotion value) { core::DeflickerPatch patch; patch.motion = value; apply_discrete(patch); };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<core::DeflickerMotion>(value));
  });
  bind_property_default(combo, core::DeflickerSettings{}.motion, submit);
  return row(QStringLiteral("Motion From"), combo);
}
bool DeflickerEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void DeflickerEffectControls::setEffect(const core::EffectEntry* effect) {
  release_stale_gesture(); if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::deflicker;
  setVisible(active_); if (active_) refresh();
}
auto DeflickerEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::deflicker)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::deflicker) result.push_back({t, found->deflicker});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> DeflickerEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void DeflickerEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void DeflickerEffectControls::release_stale_gesture() {
  if (!gesture_.stale()) return;
  gesture_.release(); gesture_start_.clear();
}
bool DeflickerEffectControls::begin() {
  release_stale_gesture();
  return gesture_.begin_effects("Edit Deflicker", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
void DeflickerEffectControls::apply_discrete(const core::DeflickerPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!begin()) return;
  core::EffectProperties properties; properties.deflicker = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void DeflickerEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void DeflickerEffectControls::refresh_values() {
  const auto entries = targets(); if (entries.empty()) return;
  const bool previous = refreshing_; refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh(); refreshing_ = previous;
}
void DeflickerEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { if (!gestureActive()) refresh_values(); });
}
} // namespace vecto::ui::windows
