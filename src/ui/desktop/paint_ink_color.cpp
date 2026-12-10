#include "paint_ink_color.hpp"

#include "../windows/compact_appearance_color_control.hpp"
#include "../windows/paint_color_sets.hpp"
#include "../windows/paint_field_brush.hpp"
#include "../windows/swatch_link_ui.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <memory>

namespace vecto_desktop {

using namespace vecto::ui::windows;

CompactAppearanceColorControl* make_paint_ink_color_control(vecto::core::EditorServices& editor, const QString& label,
                                                            QWidget* parent) {
  // Session ink color for Paint Layers; a tool preference, not an authored property.
  auto start = std::make_shared<vecto::core::Color>();
  AppearanceColorSampler::Callbacks ink;
  ink.begin_sampling = [start] {
    *start = paint_field_brush().color;
    return true;
  };
  // The picker edits the color in use in place: a Color Set color or the loose
  // color (docs/features/color-sets.md).
  ink.preview = [](vecto::core::Color color) {
    auto brush = paint_field_brush();
    brush.color = color;
    set_paint_field_brush_in_place(brush);
  };
  ink.commit = [] {};
  ink.cancel = [start] {
    auto brush = paint_field_brush();
    brush.color = *start;
    set_paint_field_brush_in_place(brush);
  };
  auto* control = new CompactAppearanceColorControl(label, true, std::move(ink), parent, PaintFieldBrush{}.color);
  control->setHexVisible(false);
  // A Global swatch picked here stays with the ink so fills link to it
  // (docs/features/fill.md decision 3); Plain swatches only copy their color.
  control->setSwatchHooks({
      .header = [&editor] {
        using State = ColorPickerPopover::SwatchHeader::State;
        const auto* swatch = paint_field_brush().swatch.empty()
            ? nullptr : editor.session.document().swatches.find_swatch(paint_field_brush().swatch);
        if (!swatch) return ColorPickerPopover::SwatchHeader{};
        return ColorPickerPopover::SwatchHeader{State::linked, QStringLiteral("Ink: %1").arg(swatch_display_name(*swatch)),
            QStringLiteral("Fills link to this Global swatch. Unlink to fill with a private color.")};
      },
      .swatches = [&editor] {
        std::vector<ColorPickerPopover::SwatchChoice> choices;
        const auto& document = editor.session.document();
        for (const auto& swatch : document.swatches.swatches().swatches)
          if (swatch.kind == vecto::core::SwatchKind::color)
            choices.push_back({QString::fromStdString(swatch.id.text()), swatch_display_name(swatch),
                vecto::core::sampled_swatch_color(document, swatch.id, editor.timeline.current_frame()).value_or(swatch.color),
                swatch.type != vecto::core::SwatchType::plain});
        return choices;
      },
      .apply = [&editor](const QString& id, bool copy) {
        const vecto::core::Uuid swatch_id{id.toStdString()};
        const auto& document = editor.session.document();
        const auto* swatch = document.swatches.find_swatch(swatch_id);
        if (!swatch) return;
        auto brush = paint_field_brush();
        brush.color = vecto::core::sampled_swatch_color(document, swatch_id, editor.timeline.current_frame()).value_or(swatch->color);
        brush.swatch = copy || swatch->type == vecto::core::SwatchType::plain ? vecto::core::Uuid{} : swatch_id;
        set_paint_field_brush_in_place(brush);
      },
      .unlink = [] {
        auto brush = paint_field_brush();
        brush.swatch = {};
        set_paint_field_brush_in_place(brush);
      }});
  return control;
}

}  // namespace vecto_desktop
