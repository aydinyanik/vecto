// SWATCH-002 Swatches panel additions: gradient swatches (New Gradient Swatch,
// the gradient swatch editor) and the chip services shared with the rail flyout.
#include "swatches_panel.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "swatch_gradient_editor.hpp"
#include "swatch_link_ui.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtWidgets/QToolButton>

#include <algorithm>

namespace vecto::ui::windows {

void SwatchesPanel::editGradientSwatch(const core::Uuid& swatch, QWidget* anchor) {
  const auto* found = editor_.session.document().swatches.find_swatch(swatch);
  if (!found || found->kind != core::SwatchKind::gradient) return;
  cancelPreview();
  if (gradient_editor_ && gradient_editor_->swatch() != swatch) gradient_editor_->close();
  if (!gradient_editor_) {
    gradient_editor_ = new GradientSwatchEditor(editor_, swatch,
        [this] { if (callbacks_.changed) callbacks_.changed(); dirty_ = true; refresh(); },
        [this](QString error) { if (callbacks_.failed) callbacks_.failed(std::move(error)); }, this);
  }
  auto* editor = gradient_editor_.data();
  editor->refresh();
  editor->adjustSize();
  QWidget& at = anchor ? *anchor : *static_cast<QWidget*>(menu_button_);
  editor->move(at.mapToGlobal(QPoint(std::max(0, at.width() - editor->width()), at.height() + 4)));
  editor->show(); editor->raise(); editor->activateWindow();
}

core::ActionResult SwatchesPanel::newGradientSwatch() {
  // The primary target's gradient (the linked swatch's stops when linked).
  std::vector<core::GradientStop> stops;
  for (const bool stroke : {callbacks_.stroke_active && callbacks_.stroke_active(),
                            !(callbacks_.stroke_active && callbacks_.stroke_active())}) {
    if (!stops.empty() || !callbacks_.targets) break;
    const auto targets = callbacks_.targets(stroke);
    if (targets.empty()) continue;
    const core::AnimationPropertyAddress field{targets.front().target.id,
                                               core::gradient_field_property(targets.front().entry, stroke)};
    if (auto linked = core::linked_gradient_value(editor_.session.document(), field, editor_.timeline.current_frame()))
      stops = std::move(*linked);
    else if (const auto* local = core::gradient_field_stops(editor_.session.displayed_document(), field))
      stops = *local;
  }
  if (stops.size() < 2) stops = core::default_gradient_stops(editor_.session.document().swatches.swatches().recent.empty()
      ? core::Color{76, 141, 255, 255} : editor_.session.document().swatches.swatches().recent.front());
  core::Uuid created;
  auto result = editor_.swatches.create_gradient_swatch("Gradient", std::move(stops), core::SwatchType::global, {}, &created);
  report(result);
  if (result.ok) {
    selected_ = {created};
    editGradientSwatch(created);
  }
  return result;
}

std::vector<SwatchChip> SwatchesPanel::recentPaletteChips() const {
  std::vector<SwatchChip> chips;
  for (const auto& color : editor_.session.document().swatches.swatches().recent)
    chips.push_back({SwatchChip::Source::recent, {}, color, QString::fromStdString(core::color_hex(color)),
                     core::SwatchType::plain});
  return chips;
}

std::vector<SwatchChip> SwatchesPanel::paletteChips() const {
  const auto& document = editor_.session.document();
  const double frame = editor_.timeline.current_frame();
  std::vector<SwatchChip> chips;
  for (const auto& id : core::sorted_swatch_ids(document, options_.sort)) {
    const auto* swatch = document.swatches.find_swatch(id);
    // Linked Colors: Global/Spot swatches currently linked by a visible use.
    if (!swatch || swatch->type == core::SwatchType::plain ||
        std::ranges::none_of(core::swatch_uses(document, id), [&](const core::AnimationPropertyAddress& use) {
          return core::swatch_use_active(document, use);
        }))
      continue;
    auto stops = swatch->kind == core::SwatchKind::gradient
        ? core::sampled_gradient_swatch_stops(document, id, frame).value_or(swatch->stops)
        : std::vector<core::GradientStop>{};
    // Identity sampling uses the authored value at the current frame, never pixels.
    const auto color = stops.empty() ? core::sampled_swatch_color(document, id, frame).value_or(swatch->color)
                                     : stops.front().color;
    chips.push_back({SwatchChip::Source::swatch, id, color, swatch_display_name(*swatch), swatch->type,
                     swatch_animated(document, id), false, false, core::swatch_use_count(document, id),
                     std::move(stops)});
  }
  return chips;
}

core::ActionResult SwatchesPanel::applyPaletteChip(const SwatchChip& chip, bool other_target) {
  cancelPreview(false);
  // While painting, or with nothing to apply to, the chip sets the brush color.
  if (inkActive() || targetAddresses(false).empty()) {
    const auto result = useAsInk(chip, true);
    report(result);
    rebuild();
    return result;
  }
  const auto result = applyChip(chip, other_target);
  if (result.ok) (void)useAsInk(chip, true);
  report(result);
  return result;
}

void SwatchesPanel::previewPaletteChip(const SwatchChip* chip) { previewChip(chip, true); }

}  // namespace vecto::ui::windows
