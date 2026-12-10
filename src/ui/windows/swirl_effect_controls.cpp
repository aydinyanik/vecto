#include "swirl_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "spline_profile_editor.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }
}
SwirlEffectControls::SwirlEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("SwirlEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* root = new QVBoxLayout(this); root->setContentsMargins(0, 0, 0, 0); root->setSpacing(5);
  const auto properties = core::swirl_properties();
  for (std::size_t i = 0; i < properties.size(); ++i) {
    auto* widget = control(properties[i]);
    if (properties[i].id == "swirl.center_x") {
      auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row);
      layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
      layout->addWidget(widget, 1); layout->addWidget(control(properties[++i]), 1); widget = row;
    }
    root->addWidget(widget);
  }
  root->addWidget(new AttributeGroupTitle(QStringLiteral("Falloff"), this));
  setup_remap(); root->addWidget(remap_);
  hide();
}
SwirlEffectControls::~SwirlEffectControls() {
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool SwirlEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void SwirlEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) gesture_.release();
  if (gesture_) return;
  active_ = effect && effect->type == core::EffectType::swirl;
  setVisible(active_); if (active_) refresh();
}
auto SwirlEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::swirl)) {
    const auto* effects = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!effects) continue;
    const auto found = std::ranges::find(*effects, target.effect, &core::EffectEntry::id);
    if (found != effects->end() && found->type == core::EffectType::swirl) result.push_back({target, *found});
  }
  return result;
}
QWidget* SwirlEffectControls::control(const core::SwirlProperty& p) {
  auto* wrapper = ui::make_numeric_field(text(p.label), p.default_value,
      {.object_name = text(p.id), .accessible_name = QStringLiteral("Swirl ") + text(p.label),
       .minimum = p.minimum, .maximum = p.maximum, .decimals = 2, .step = 1}, this);
  auto* field = wrapper->editor();
  if (p.id == "swirl.strength") field->setSuffix(QString(QChar(0x00b0)));
  const AuthoredControlBinding binding{.animatable = true, .addresses = [this, &p] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t : targets())
      result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, p.id)});
    return result;
  }};
  bindings_.leading(editor_, field, binding, [this] { refresh(); changed_(); }, failed_, this);
  updates_.push_back([field, &p](const Entries& entries) {
    const double first = entries.front().entry.swirl.*p.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.entry.swirl.*p.member != first; });
    set_numeric_mixed(*field, mixed, first);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &p](double value) { edit(p, value); });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
std::vector<core::AnimationPropertyAddress> SwirlEffectControls::point_addresses() const {
  std::vector<core::AnimationPropertyAddress> result; const auto entries = targets(); if (entries.empty()) return result;
  const auto& primary = entries.front().entry.swirl.remap;
  for (const auto& id : remap_->selected_point_ids()) {
    const auto found = std::ranges::find(primary, id, &core::SplineProfilePoint::id); if (found == primary.end()) continue;
    const auto index = std::size_t(found-primary.begin());
    for (const auto& t : entries) {
      const auto& profile = t.entry.swirl.remap;
      const auto mapped = core::corresponding_profile_index(index, primary.size(), profile.size()); if (!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if (core::profile_animation_field_used(ID,*mapped,profile.size())) result.push_back({t.selection.definition,core::effect_animation_property(t.selection.effect,core::swirl_remap_field(profile[*mapped].id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}
void SwirlEffectControls::setup_remap() {
  const auto apply = [this](const std::vector<core::SplineProfilePoint>& points, bool whole) {
    const auto entries = targets(); if (entries.empty()) return core::ActionResult{false, "No selected Swirl filter"};
    std::vector<core::EffectSelection> selection; for (const auto& t : entries) selection.push_back(t.selection);
    core::EffectProperties p; p.swirl_remap = core::SwirlRemapProperties{selection.front().effect, points, whole};
    return editor_.effects.set_effect_properties(selection, p, whole ? "Reset Swirl Remap" : "Edit Swirl Remap");
  };
  remap_ = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::effect, {}, "Distance → Strength", {}, 0, 1, {},
      [this](std::vector<core::Uuid>) { bindings_.refresh(); }, [this] { refresh(); changed_(); },
      [this] { bindings_.refresh(); previewed_(); }, failed_, this,
      [apply](const auto& points, bool) { return apply(points, false); });
  remap_->setObjectName("swirl.remap"); remap_->setDefaultValue(core::default_swirl_remap());
  remap_->setRangePresentation(false, 0, "Distance", "Strength");
  remap_->setWholeProfileApplyCallback([apply](const auto& points, bool) { return apply(points, true); });
  remap_->setGestureCallbacks({[this] { return gesture_.begin_effects("Edit Swirl Remap", [this] { return targets(); }); },
      [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }});
  bindings_.leading(editor_, remap_, {.animatable = true, .label = "Distance → Strength",
      .addresses = [this] { return point_addresses(); }, .compound = true}, [this] { refresh(); changed_(); }, failed_, remap_);
  updates_.push_back([this](const Entries& entries) {
    const auto& first = entries.front().entry.swirl.remap; remap_->setProfile(first);
    auto count = first.size(); bool endpoints_only{}, mixed{};
    for (const auto& t : entries) {
      const auto& next = t.entry.swirl.remap; count = std::min(count, next.size()); endpoints_only |= first.size() != next.size();
      mixed |= !std::ranges::equal(first, next, [](const auto& a, const auto& b) {
        return a.position == b.position && a.value == b.value && a.in_handle == b.in_handle && a.out_handle == b.out_handle;
      });
    }
    remap_->setCorrespondingPointCount(count, endpoints_only); remap_->setProperty("vectoMixed", mixed);
  });
}
void SwirlEffectControls::edit(const core::SwirlProperty& property, double value) {
  if (refreshing_) return;
  if (gesture_.stale()) gesture_.release();
  core::EffectProperties patch;
  patch.swirl.emplace().*property.patch = std::clamp(value, property.minimum, property.maximum);
  if (gesture_.begin_effects("Edit Swirl", [this] { return targets(); }) && gesture_.submit_effects(patch)) previewed_();
}
void SwirlEffectControls::finish(const core::ActionResult& result) {
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void SwirlEffectControls::refresh_values() {
  if (gesture_.stale()) gesture_.release();
  if (gesture_) return;
  const auto entries = targets(); if (entries.empty()) return;
  const QScopedValueRollback guard(refreshing_, true);
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void SwirlEffectControls::refresh() {
  if (gesture_.stale()) gesture_.release();
  if (!active_ || gesture_) return;
  const QScopedValueRollback guard(refreshing_, true);
  std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
}
} // namespace vecto::ui::windows
