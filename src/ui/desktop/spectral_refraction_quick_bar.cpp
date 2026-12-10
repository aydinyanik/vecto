#include "spectral_refraction_quick_bar.hpp"
#include "../windows/spectral_refraction_controls.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QHBoxLayout>
#include <algorithm>

namespace vecto_desktop {
namespace core = vecto::core;
SpectralRefractionQuickBar::SpectralRefractionQuickBar(core::EditorServices& editor,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent,
    SelectionProvider selected)
    : QScrollArea(parent), editor_(editor) {
  setObjectName("SpectralRefractionQuickContext"); setFrameShape(QFrame::NoFrame);
  setAttribute(Qt::WA_StyledBackground, true); setAttribute(Qt::WA_NoMousePropagation, true);
  setCursor(vecto::ui::system_cursor(Qt::ArrowCursor)); setFixedHeight(56);
  setWidgetResizable(true); setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* body = new QWidget(this); auto* layout = new QHBoxLayout(body);
  layout->setContentsMargins(8, 3, 8, 3); layout->setSpacing(10);
  layout->setSizeConstraint(QLayout::SetMinimumSize);
  controls_ = new vecto::ui::windows::SpectralRefractionControls(editor_, [this, selected = std::move(selected)](core::EffectType type) {
    const auto primary = editor_.session.selected_effect();
    auto targets = selected ? selected(type) : std::vector<core::EffectSelection>{};
    if (primary && std::ranges::find(targets, *primary) != targets.end()) return targets;
    return primary ? std::vector{*primary} : std::vector<core::EffectSelection>{};
  }, std::move(changed), std::move(previewed), std::move(failed), body, true);
  layout->addWidget(controls_); setWidget(body); hide();
}
QSize SpectralRefractionQuickBar::sizeHint() const {
  return {(widget() ? widget()->minimumSizeHint().width() : 0) + 2 * frameWidth(), 56};
}
void SpectralRefractionQuickBar::sync() {
  const core::EffectEntry* effect = nullptr;
  if (const auto selected = editor_.session.selected_effect())
    if (const auto* entries = editor_.session.displayed_document().effects.effect_entries(selected->definition, selected->effect)) {
      const auto found = std::ranges::find(*entries, selected->effect, &core::EffectEntry::id);
      if (found != entries->end() && found->type == core::EffectType::spectral_refraction) effect = &*found;
    }
  controls_->setEffect(effect); setVisible(effect != nullptr);
  if (effect) widget()->layout()->activate();
}
}
