#include "mosaic_effect_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "attribute_help.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
MosaicEffectControls::MosaicEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("MosaicEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  auto* mode = new QComboBox(row); mode->setObjectName("mosaic.mode");
  mode->setAccessibleName("Mosaic Mode"); mode->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto text : core::mosaic_mode_labels)
    mode->addItem(QString::fromUtf8(text.data(), qsizetype(text.size())));
  bindings_.leading(editor_, mode, {.animatable = true,
      .addresses = [this] { return addresses("mosaic.mode"); }, .property = "mosaic.mode"},
      [this] { refresh(); changed_(); }, failed_, this);
  updates_.push_back([mode](const Entries& entries) {
    const auto first = entries.front().settings.mode;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.mode != first; });
    const QSignalBlocker blocker(mode); mode->setProperty("vectoMixed", mixed);
    mode->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto edit_mode = [this](core::MosaicMode value) {
    core::MosaicPatch patch; patch.mode = value; apply(patch, true);
  };
  connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), this,
      [edit_mode](int value) { if (value >= 0) edit_mode(static_cast<core::MosaicMode>(value)); });
  bind_property_default(mode, core::MosaicSettings{}.mode, edit_mode);
  auto* caption = new QLabel("Mode", row); caption->setBuddy(mode);
  row_layout->addWidget(caption); row_layout->addWidget(mode, 1); layout->addWidget(row);
  QVBoxLayout* placement_rows{};
  auto* placement = new CollapsibleAttributeSection(QStringLiteral("Grid Placement"), [&](QWidget* parent) {
    auto* body = new QWidget(parent); placement_rows = new QVBoxLayout(body);
    placement_rows->setContentsMargins(0,0,0,0); placement_rows->setSpacing(5); return body;
  }, this);
  placement->setDefaultExpanded(false);
  bind_attribute_help(placement, "MosaicGridPlacement");
  for (auto* toggle : placement->findChildren<QToolButton*>()) bind_attribute_help(toggle, "MosaicGridPlacement");
  for (const auto spec : core::kMosaicParameters) {
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::MosaicSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Mosaic ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = 1, .suffix = QString::fromUtf8(spec.suffix.data(), qsizetype(spec.suffix.size()))}, this);
    auto* field = wrapper->editor(); field->setObjectName(QString::fromStdString(id));
    field->setToolTip(QString::fromUtf8(spec.tooltip.data(), qsizetype(spec.tooltip.size())));
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,id] { return addresses(id); }, .property = id},
        [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      wrapper->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
        return core::mosaic_parameter_applies(t.settings, spec.property);
      }));
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      core::MosaicPatch patch; patch.*spec.patch = value / spec.display_scale; apply(patch, false);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    if (id == "mosaic.rotation" || id == "mosaic.offset_x" || id == "mosaic.offset_y")
      placement_rows->addWidget(wrapper);
    else layout->addWidget(wrapper);
  }
  auto* clamp = new MixedStateCheckBox(QStringLiteral("Clamp Edge Samples"), this, core::MosaicSettings{}.clamp_edges);
  clamp->setObjectName("mosaic.clamp_edges"); clamp->setAccessibleName("Clamp Edge Samples");
  bindings_.leading(editor_, clamp, {.animatable = true,
      .addresses = [this] { return addresses("mosaic.clamp_edges"); }, .property = "mosaic.clamp_edges"},
      [this] { refresh(); changed_(); }, failed_, this);
  updates_.push_back([clamp](const Entries& entries) {
    const bool first = entries.front().settings.clamp_edges;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.clamp_edges != first; });
    const QSignalBlocker blocker(clamp);
    clamp->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto edit_clamp = [this](bool value) { core::MosaicPatch patch; patch.clamp_edges = value; apply(patch,true); };
  connect(clamp, &QCheckBox::clicked, this, edit_clamp);
  bind_property_default(clamp, core::MosaicSettings{}.clamp_edges, edit_clamp);
  layout->addWidget(clamp); layout->addWidget(placement);
  hide();
}
MosaicEffectControls::~MosaicEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool MosaicEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void MosaicEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) gesture_.release();
  if (gestureActive()) return;
  active_ = effect && effect->type == core::EffectType::mosaic;
  setVisible(active_); if (active_) refresh();
}
auto MosaicEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::mosaic)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::mosaic) result.push_back({t, found->mosaic});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> MosaicEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void MosaicEffectControls::apply(core::MosaicPatch patch, bool commit) {
  if (refreshing_) return;
  if (commit && gesture_) gesture_.commit();
  if (gesture_.stale()) gesture_.release();
  if (!gesture_.begin_effects("Edit Mosaic", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.mosaic = patch;
  if (!gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) return;
  if (commit) gesture_.commit(); else previewed_();
}
void MosaicEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void MosaicEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void MosaicEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
