#include "round_corners_effect_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <map>

namespace vecto::ui::windows {
RoundCornersEffectControls::RoundCornersEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("RoundCornersEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  constexpr std::array tips{
      "Radius that rounds convex corners (tips) of the silhouette, in local units. Parts thinner than twice "
      "the radius vanish unless Keep Thin Parts is on. Zero leaves tips sharp. Supports spatial Fields.",
      "Radius that rounds concave corners (valleys) of the silhouette, in local units. Gaps narrower than twice "
      "the radius fill unless Keep Thin Parts is on. Zero leaves valleys sharp. Supports spatial Fields."};
  static_assert(tips.size() == core::kRoundCornersParameters.size());
  std::vector<QWidget*> rows;
  for (std::size_t i = 0; i < core::kRoundCornersParameters.size(); ++i) {
    const auto spec = core::kRoundCornersParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::RoundCornersSettings{}.*spec.member,
        {.accessible_name = QStringLiteral("Round Corners ") + label,
         .minimum = spec.minimum, .maximum = spec.maximum, .decimals = 1, .step = 1}, this);
    auto* field = wrapper->editor();
    field->setToolTip(tips[i]);
    bind(field, id);
    updates_.push_back([field, spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field,
          std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }), first);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Round Corners",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::RoundCornersPatch patch;
      patch.*spec.patch = value;
      core::EffectProperties properties;
      properties.round_corners = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout_->addWidget(wrapper);
    rows.push_back(wrapper);
  }
  pair_property_rows(layout_, rows[0], rows[1]);
  auto* thin = new MixedStateCheckBox("Keep Thin Parts", this, core::RoundCornersSettings{}.keep_thin_parts);
  thin->setAccessibleName("Round Corners Keep Thin Parts");
  thin->setToolTip("Keeps parts thinner than the radius: strokes and serifs stay instead of vanishing, and gaps at "
      "least half Concave Radius wide stay open, while their ends still round. Spikes and wedge-shaped valleys "
      "still round. Off rounds with the full radius everywhere. Steps when animated.");
  bind(thin, "round_corners.keep_thin_parts");
  updates_.push_back([thin](const Entries& entries) {
    const bool first = entries.front().settings.keep_thin_parts;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.keep_thin_parts != first; });
    const QSignalBlocker blocker(thin);
    thin->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  connect(thin, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return;
    apply_discrete(core::RoundCornersPatch{.keep_thin_parts = value == Qt::Checked});
  });
  layout_->addWidget(thin);
  hide();
}
RoundCornersEffectControls::~RoundCornersEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool RoundCornersEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void RoundCornersEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::round_corners;
  setVisible(active_);
  if (active_) refresh();
}
auto RoundCornersEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::round_corners)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::round_corners)
      result.push_back({t, found->round_corners});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> RoundCornersEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void RoundCornersEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void RoundCornersEffectControls::apply_discrete(const core::RoundCornersPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Round Corners", [this]() -> const Entries& { return gesture_start_ = targets(); }))
    return;
  core::EffectProperties properties;
  properties.round_corners = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void RoundCornersEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}
void RoundCornersEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void RoundCornersEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
