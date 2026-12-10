#include "kuwahara_effect_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
KuwaharaEffectControls::KuwaharaEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("KuwaharaEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  auto* mode = new QComboBox(this); mode->setObjectName("kuwahara.mode");
  mode->setAccessibleName("Kuwahara Mode"); mode->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : core::kuwahara_mode_labels)
    mode->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  mode->setToolTip("Classic selects among four square regions. Anisotropic follows image edges. "
      "Multi-scale combines coarse and fine edge-aligned filtering for broader abstraction.");
  bindings_.leading(editor_, mode, {.animatable = true, .addresses = [this] { return addresses("kuwahara.mode"); },
      .property = "kuwahara.mode"}, [this] { refresh(); changed_(); }, failed_, this);
  updates_.push_back([mode](const Entries& entries) {
    const auto first = entries.front().settings.mode;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.mode != first; });
    const QSignalBlocker blocker(mode); mode->setProperty("vectoMixed", mixed); mode->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (value >= 0) apply_mode(static_cast<core::KuwaharaMode>(value));
  });
  bind_property_default(mode, core::KuwaharaSettings{}.mode, [this](core::KuwaharaMode value) { apply_mode(value); });
  auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  auto* caption = new QLabel("Mode", row); caption->setBuddy(mode);
  row_layout->addWidget(caption); row_layout->addWidget(mode, 1); layout->addWidget(row);
  constexpr std::array tips{
      "Painterly neighborhood radius in local units. Zero preserves the source. Supports spatial Fields.",
      "Align and elongate the neighborhood along image edges. Zero uses a circular neighborhood.",
      "Favor low-variance sectors to preserve edges. Higher values give stronger sector selection.",
      "Smooth the image structure before choosing the neighborhood direction, in local units."};
  std::vector<QWidget*> rows;
  for (std::size_t i = 0; i < core::kKuwaharaParameters.size(); ++i) {
    const auto spec = core::kKuwaharaParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::KuwaharaSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Kuwahara ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = spec.scrub_step, .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
    auto* field = wrapper->editor(); field->setObjectName(QString::fromStdString(id)); field->setToolTip(tips[i]);
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,id] { return addresses(id); }, .property = id},
        [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      wrapper->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
        return core::kuwahara_parameter_applies(t.settings.mode, spec.property);
      }));
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Kuwahara",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::KuwaharaPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.kuwahara = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout->addWidget(wrapper); rows.push_back(wrapper);
  }
  pair_property_rows(layout, rows[0], rows[1]);
  hide();
}
KuwaharaEffectControls::~KuwaharaEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool KuwaharaEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void KuwaharaEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::kuwahara;
  setVisible(active_); if (active_) refresh();
}
auto KuwaharaEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::kuwahara)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::kuwahara) result.push_back({t, found->kuwahara});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> KuwaharaEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void KuwaharaEffectControls::apply_mode(core::KuwaharaMode mode) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Kuwahara Mode", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.kuwahara = core::KuwaharaPatch{.mode = mode};
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void KuwaharaEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void KuwaharaEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void KuwaharaEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
