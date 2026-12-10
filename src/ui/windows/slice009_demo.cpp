#include "slice009_demo.hpp"
#include "vecto/core/document_intents.hpp"

#include <QtWidgets/QApplication>

namespace vecto::ui::windows {

core::Document slice009_demo_document() {
  auto document = core::Document::make_new();
  if (!QApplication::arguments().contains(QStringLiteral("--slice009-demo")))
    return document;
  const auto board = document.artboard().id;
  const auto add_case = [&](std::string name, std::array<double, 6> affine) {
    core::TransformIntent transform;
    transform.affine = affine;
    const auto object = document.create_rectangle(
        {board, std::nullopt, document.artboard().children.size()}, transform);
    auto rectangle = *document.find_primitive(object);
    rectangle.name = std::move(name);
    rectangle.width = 420.0;
    rectangle.height = 280.0;
    (void)document.replace_primitive(object, std::move(rectangle));
    const core::AppearanceTarget target{core::AppearanceOwnerKind::base, object};
    const auto stroke = document.appearance.add_appearance_entry(
        target, core::AppearanceEntryKind::stroke);
    const core::AppearanceEntrySelection selection{target, stroke};
    core::AppearanceProperties properties;
    properties.stroke_width = 120.0;
    properties.stroke_join = core::StrokeJoin::miter;
    properties.miter_limit = 4.0;
    (void)document.appearance.set_appearance_properties({selection}, properties);
    (void)document.appearance.set_path_gradient_mode(
        {selection}, core::PathGradientMode::along_curve, true);
    const auto* appearance = document.appearance.appearance_of(object);
    if (!appearance) return;
    const auto entry = std::ranges::find(
        appearance->base_entries, stroke, &core::AppearanceEntry::id);
    if (entry == appearance->base_entries.end() || !entry->path_length_material)
      return;
    const auto& stops = entry->path_length_material->stops;
    if (stops.size() < 2U) return;
    (void)document.appearance.set_path_gradient_stop_colors(
        {{selection, stops.front().id}}, {255, 0, 0, 255});
    (void)document.appearance.set_path_gradient_stop_colors(
        {{selection, stops.back().id}}, {18, 18, 18, 255});
  };
  add_case("Path Gradient — Square", {1.0, 0.0, 0.0, 1.0, 560.0, 540.0});
  add_case("Path Gradient — Skewed", {1.0, 0.0, 0.55, 1.0, 1320.0, 540.0});
  return document;
}

}  // namespace vecto::ui::windows
