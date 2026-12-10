#include "semantic_selection_catalog.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <QtWidgets/QMenu>
#include <map>

namespace vecto_desktop {
using namespace vecto::core;
namespace {
QString title(std::string_view value) {
  auto text = QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())).replace('_', ' ');
  bool initial = true;
  for (auto& ch : text) { if (initial) ch = ch.toUpper(); initial = ch == ' '; }
  return text;
}
}
std::vector<SemanticSelectionChoice> semantic_selection_choices() {
  std::vector<SemanticSelectionChoice> result;
  const auto similar = [&](const char* group, const char* label, SimilarProperty property) {
    SemanticCondition c; c.property = property;
    result.push_back({QStringLiteral("Select Similar/") + group, QString::fromUtf8(label), c});
  };
  similar("Paint", "Fill Color", SimilarProperty::fill_color);
  similar("Paint", "Stroke Color", SimilarProperty::stroke_color);
  similar("Paint", "Fill & Stroke Color", SimilarProperty::fill_stroke_color);
  similar("Paint", "Fill Paint", SimilarProperty::fill_paint);
  similar("Paint", "Stroke Paint", SimilarProperty::stroke_paint);
  similar("Stroke", "Stroke Width", SimilarProperty::stroke_width);
  similar("Stroke", "Stroke Style", SimilarProperty::stroke_style);
  similar("Appearance", "Opacity", SimilarProperty::opacity);
  similar("Appearance", "Blend Mode", SimilarProperty::blend_mode);
  similar("Appearance", "Style Tags", SimilarProperty::style_tags);
  similar("Appearance", "Effects", SimilarProperty::effects);
  similar("Appearance", "Entire Appearance", SimilarProperty::appearance);
  similar("Object", "Object Type", SimilarProperty::object_type);
  similar("Object", "Width", SimilarProperty::width);
  similar("Object", "Height", SimilarProperty::height);
  similar("Object", "Size", SimilarProperty::size);
  similar("Object", "Aspect Ratio", SimilarProperty::aspect_ratio);
  similar("Object", "Rotation", SimilarProperty::rotation);
  similar("Text", "Font Family", SimilarProperty::font_family);
  similar("Text", "Font Style", SimilarProperty::font_style);
  similar("Text", "Font Size", SimilarProperty::font_size);
  similar("Text", "Text Formatting", SimilarProperty::text_formatting);
  const auto type = [&](const char* group, QString label, std::string value) {
    SemanticCondition c; c.kind = SemanticConditionKind::type; c.value = std::move(value);
    result.push_back({QStringLiteral("Select by Type/") + group, std::move(label), c});
  };
  const auto node = [&](const char* group, const char* label, NodeKind kind) {
    type(group, QString::fromUtf8(label), "node:" + std::to_string(static_cast<int>(kind)));
  };
  type("Shapes", "All Shapes", "shapes");
  // Matches object_type(): "shape:" + the kind's label.
  for (const auto& shape : kPrimitiveTypes) type("Shapes", title(shape.label), "shape:" + std::string(shape.label));
  type("Curves & Points", "All Curves", "curves");
  type("Curves & Points", "Open Curves", "curves-open");
  type("Curves & Points", "Closed Curves", "curves-closed");
  type("Curves & Points", "Mixed Open/Closed Curves", "curves-mixed");
  node("Curves & Points", "Point Clouds", NodeKind::point_cloud);
  node("Text", "All Text", NodeKind::text);
  type("Text", "Point Text", "text-point");
  type("Text", "Area Text", "text-area");
  type("Text", "Path Text", "text-path");
  node("Hierarchy", "Groups", NodeKind::group);
  node("Hierarchy", "Instances", NodeKind::instance);
  type("Hierarchy", "Artboard Instances", "artboard-instance");
  type("Hierarchy", "Artboards", "artboard");
  node("Hierarchy", "Layout Objects", NodeKind::layout);
  node("Procedural", "Live Booleans", NodeKind::boolean_compound);
  node("Generators", "All Generators", NodeKind::generate_modifier);
  for (int i = 0; i <= static_cast<int>(GenerateModifierKind::transform); ++i) {
    const auto name = generate_modifier_kind_name(static_cast<GenerateModifierKind>(i));
    type("Generators", title(name), "generator:" + std::string(name));
  }
  node("Procedural", "Point Generators", NodeKind::point_generator);
  node("Procedural", "Blends", NodeKind::blend);
  node("Procedural", "Deformers", NodeKind::bend);
  node("Procedural", "Fields", NodeKind::field);
  node("Procedural", "Effectors", NodeKind::effector);
  type("Media", "Images", "image");
  type("Media", "Video", "video");
  node("Media", "Paint Layers", NodeKind::paint_layer);
  node("Media", "Masks", NodeKind::mask);
  for (const auto paint : {FillMaterialType::solid, FillMaterialType::linear_gradient,
      FillMaterialType::radial_gradient, FillMaterialType::conic_gradient, FillMaterialType::diamond_gradient,
      FillMaterialType::sdf_gradient, FillMaterialType::index_gradient, FillMaterialType::freeform_gradient,
      FillMaterialType::data_gradient, FillMaterialType::curvature, FillMaterialType::thickness, FillMaterialType::noise, FillMaterialType::pattern}) {
    const auto name = fill_material_type_name(paint);
    type("Paint", title(name), "paint:" + std::string(name));
  }
  type("Paint", "Any Gradient", "paint:gradient");
  type("Paint", "Path-length Gradient", "paint:path-length");
  for (const auto& [label, value] : {
      std::pair{"With Fill", "with-fill"}, {"Without Fill", "without-fill"},
      {"With Stroke", "with-stroke"}, {"Without Stroke", "without-stroke"},
      {"Dashed Strokes", "dashed"}, {"Variable-width Strokes", "variable-width"}, {"Brush Strokes", "brush"},
      {"With Style Tags", "styles"}, {"With Linked Styles", "linked-styles"}, {"With Effects…", "effects"},
      {"Reduced Opacity", "reduced-opacity"}, {"Full Opacity", "full-opacity"}})
    type("Appearance", label, value);
  type("Animation & Constraints", "Animated Objects", "animated");
  type("Animation & Constraints", "Constrained Objects", "constrained");
  for (const auto& [label, kind] : {
      std::pair{"Swatch…", SemanticConditionKind::using_swatch}, {"Style…", SemanticConditionKind::using_style},
      {"Pattern…", SemanticConditionKind::using_pattern}, {"Instance Source…", SemanticConditionKind::using_instance}}) {
    SemanticCondition c; c.kind = kind; result.push_back({"Select Using", label, c});
  }
  SemanticCondition contains; contains.kind = SemanticConditionKind::name_contains;
  result.push_back({"Select by Name", "Name Contains…", contains});
  contains.kind = SemanticConditionKind::name_prefix;
  result.push_back({"Select by Name", "Name Starts With…", contains});
  return result;
}
void semantic_selection_menu(QMenu& menu, QObject* owner, const std::function<void(SemanticCondition)>& invoke) {
  std::map<QString, QMenu*> groups;
  for (const auto& choice : semantic_selection_choices()) {
    auto* parent = &menu;
    QString key;
    for (const auto& part : choice.group.split('/')) {
      key += '/' + part;
      auto& group = groups[key];
      if (!group) group = parent->addMenu(part);
      parent = group;
    }
    auto* action = parent->addAction(choice.label);
    QObject::connect(action, &QAction::triggered, owner, [invoke, c = choice.condition] { invoke(c); });
  }
}
QString semantic_selection_label(const SemanticCondition& c) {
  for (const auto& choice : semantic_selection_choices()) {
    const auto& candidate = choice.condition;
    if (c.kind == candidate.kind && (c.kind != SemanticConditionKind::similar || c.property == candidate.property) &&
        (c.kind != SemanticConditionKind::type || c.value == candidate.value)) return choice.label;
  }
  return QStringLiteral("With Effects");
}
} // namespace vecto_desktop
