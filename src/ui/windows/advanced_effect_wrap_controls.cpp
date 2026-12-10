#include "advanced_effect_controls.hpp"
#include "pattern_membership.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/effect_wrap.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

namespace {

const core::EffectEntry* find_effect(const core::Document& document, const core::EffectSelection& selection) {
  const auto* entries = document.effects.effect_entries(selection.definition);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
  return found == entries->end() ? nullptr : &*found;
}

}  // namespace

std::vector<core::EffectSelection> AdvancedEffectControls::wrap_edges_targets() const {
  auto targets = selected_(core::EffectType::unknown);
  const auto& document = editor_.session.displayed_document();
  std::erase_if(targets, [&](const auto& selection) {
    const auto* effect = find_effect(document, selection);
    return !effect || !core::effect_wraps_tile_edges(effect->type);
  });
  return targets;
}

void AdvancedEffectControls::setup_wrap_edges(QVBoxLayout* layout) {
  wrap_edges_ = new QComboBox(this);
  wrap_edges_->setObjectName(QStringLiteral("EffectWrapEdges"));
  wrap_edges_->setAccessibleName(QStringLiteral("Wrap edges inside a Pattern"));
  // Item order follows core::EffectWrapEdges.
  wrap_edges_->addItems({QStringLiteral("Both"), QStringLiteral("Horizontal"), QStringLiteral("Vertical"),
                         QStringLiteral("Off")});
  initialize_property(wrap_edges_, 0);
  wrap_edges_row_ = keyed(wrap_edges_, "wrap_edges", QStringLiteral("Wrap edges"));
  layout->addWidget(wrap_edges_row_);
  bind_default(wrap_edges_, &core::EffectProperties::wrap_edges, core::EffectEntry{}.wrap_edges);
  connect(wrap_edges_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    apply_once({.wrap_edges = static_cast<core::EffectWrapEdges>(index)}, "Set FX Wrap Edges");
  });
}

void AdvancedEffectControls::refresh_wrap_edges() {
  if (!wrap_edges_row_) return;
  const auto targets = effect_ && core::effect_wraps_tile_edges(effect_->type)
      ? wrap_edges_targets() : std::vector<core::EffectSelection>{};
  const auto& document = editor_.session.displayed_document();
  const bool shown = std::ranges::any_of(targets, [&](const auto& selection) {
    // Wrap Edges only acts on FX of objects inside a Pattern (not on the Pattern's own FX)
    // or on a seamless artboard.
    return appearance_owner_wraps(document, selection.definition);
  });
  wrap_edges_row_->setVisible(shown);
  if (!shown) return;
  std::optional<core::EffectWrapEdges> first;
  bool mixed = false;
  for (const auto& selection : targets) {
    const auto* effect = find_effect(document, selection);
    if (!effect) continue;
    if (!first) first = effect->wrap_edges;
    mixed |= effect->wrap_edges != *first;
  }
  const QSignalBlocker blocker(wrap_edges_);
  wrap_edges_->setCurrentIndex(mixed || !first ? -1 : static_cast<int>(*first));
  wrap_edges_->setPlaceholderText(QString(QChar(0x2014)));
  wrap_edges_->setProperty("vectoMixed", wrap_edges_->currentIndex() < 0);
}

bool AdvancedEffectControls::selection_inside_pattern(core::EffectType type) const {
  const auto& document = editor_.session.displayed_document();
  return std::ranges::any_of(selected_(type), [&](const auto& selection) {
    return appearance_owner_wraps(document, selection.definition);
  });
}

void AdvancedEffectControls::refresh_grain_seamless() {
  if (!grain_seamless_row_) return;
  const bool shown = effect_ && effect_->type == core::EffectType::film_grain &&
                     selection_inside_pattern(core::EffectType::film_grain);
  grain_seamless_row_->setVisible(shown);
  // Seamless grain follows the Pattern tile or seamless artboard, so Mapping has no effect then.
  grain_mapping_->setEnabled(!shown || grain_seamless_->checkState() == Qt::Unchecked);
}

}  // namespace vecto::ui::windows
