#include "primitive_inspector_layout.hpp"

#include "attribute_group_header.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"

#include <QtWidgets/QHBoxLayout>

#include <algorithm>
#include <array>
#include <vector>

namespace vecto::ui::windows {
namespace {

using Line = std::array<std::string_view, 2>;
struct Group {
  const char* title;
  std::vector<Line> lines;
};
struct Recipe {
  bool titled{};
  std::vector<Group> groups;
};

// Rows follow docs/plans/inspector-layout-refresh/objects-primitives.md. Every
// id is one the kind already exposes (primitive_property_kinds); none is added.
Recipe recipe(core::PrimitiveKind kind) {
  using namespace core;
  using K = PrimitiveKind;
  const auto one = [](std::vector<Line> lines) { return Recipe{false, {{"", std::move(lines)}}}; };
  constexpr Line extent{kPrimitiveWidth, kPrimitiveHeight};
  switch (kind) {
    case K::rectangle: return one({extent, {kPrimitiveCornerRadius}});
    case K::circle: return one({extent});
    case K::arc:
    case K::pie: return one({{kPrimitiveRadius}, {kPrimitiveStartAngle, kPrimitiveSweepAngle}});
    case K::star:
      return {true, {{"Star", {{kPrimitiveRadius, kPrimitiveInnerRadius}, {kPrimitivePointCount}}},
                     {"Corners", {{kPrimitiveCornerRadius, kPrimitiveInnerCornerRadius}}}}};
    case K::polygon: return one({{kPrimitiveRadius, kPrimitivePointCount}, {kPrimitiveCornerRadius}});
    case K::donut: return one({{kPrimitiveRadius, kPrimitiveInnerRadius}});
    case K::arrow:
      return {true, {{"Size", {extent}},
                     {"Arrow", {{kPrimitiveThickness, kPrimitiveHeadLength}, {kPrimitiveCornerRadius},
                                {kPrimitiveDoubleSided}}}}};
    case K::capsule: return one({extent, {kPrimitiveCornerRadius}});
    case K::cross: return one({extent, {kPrimitiveThickness, kPrimitiveCornerRadius}});
    case K::spiral: return one({{kPrimitiveRadius, kPrimitiveInnerRadius}, {kPrimitiveSweepAngle}});
    case K::gear:
      return one({{kPrimitiveRadius, kPrimitiveInnerRadius}, {kPrimitivePointCount, kPrimitiveHoleRadius},
                  {kPrimitiveCornerRadius}});
    case K::trapezoid: return one({extent, {kPrimitiveTopWidth, kPrimitiveCornerRadius}});
    case K::parallelogram:
    case K::teardrop: return one({extent, {kPrimitiveSkew, kPrimitiveCornerRadius}});
    case K::speech_bubble:
      return {true, {{"Body", {extent, {kPrimitiveCornerRadius}}},
                     {"Tail", {{kPrimitiveHeadLength, kPrimitiveTopWidth}, {kPrimitiveStartAngle, kPrimitiveSkew}}}}};
    case K::heart: return one({extent, {kPrimitiveInnerRadius, kPrimitiveCornerRadius}});
    case K::cloud:
      return {true, {{"Size", {extent}},
                     {"Lobes", {{kPrimitivePointCount, kPrimitiveInnerRadius}, {kPrimitiveCornerRadius, kPrimitiveSeed}}}}};
    case K::crescent: return one({{kPrimitiveRadius, kPrimitiveInnerRadius}, {kPrimitiveSkew}});
    case K::tetromino: return one({{kPrimitiveTetrominoShape}, {kPrimitiveSize, kPrimitiveCornerRadius}});
    case K::rose:
      return one({{kPrimitiveRadius, kPrimitiveStartAngle}, {kPrimitiveRoseNumerator, kPrimitiveRoseDenominator}});
    case K::maurer_rose:
      return one({{kPrimitiveRadius, kPrimitiveStartAngle}, {kPrimitiveMaurerRoseN, kPrimitiveMaurerRoseD}});
    case K::lissajous:
      return {true, {{"Size", {extent}},
                     {"Curve", {{kPrimitiveLissajousFrequencyX, kPrimitiveLissajousFrequencyY},
                                {kPrimitiveLissajousPhase}}}}};
    case K::hypocycloid:
      return one({{kPrimitiveRadius, kPrimitiveHypocycloidPhase},
                  {kPrimitiveHypocycloidCusps, kPrimitiveHypocycloidLevels}});
    case K::fractal_curve:
      return {true, {{"Size", {extent}},
                     {"Fractal", {{kPrimitiveFractalAlgorithm}, {kPrimitiveFractalOrder, kPrimitiveCornerRadius}}}}};
    case K::line:
    case K::pattern_grid:
    case K::qr_code:
    case K::barcode:
    case K::grid:
    case K::parametric_3d:
    case K::background:
    case K::material: break;
  }
  return {};
}

}  // namespace

void arrange_primitive_rows(QVBoxLayout* layout, QWidget* owner, core::PrimitiveKind kind,
                            const std::function<QWidget*(std::string_view)>& row_of) {
  const auto plan = recipe(kind);
  using Rows = std::array<QWidget*, 2>;
  std::vector<std::vector<Rows>> resolved;
  int anchor = layout->count();
  bool complete = true;
  for (const auto& group : plan.groups) {
    auto& lines = resolved.emplace_back();
    for (const auto& line : group.lines) {
      Rows rows{};
      for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i].empty()) continue;
        auto* row = row_of(line[i]);
        // Rows already nested in another row or missing from this schema stay as they are.
        if (!row || layout->indexOf(row) < 0) { complete = false; continue; }
        anchor = std::min(anchor, layout->indexOf(row));
        rows[i] = row;
      }
      if (rows[0] || rows[1]) lines.push_back(rows[0] ? rows : Rows{rows[1], nullptr});
    }
  }
  if (anchor == layout->count()) return;
  for (const auto& lines : resolved)
    for (const auto& rows : lines)
      for (auto* row : rows) if (row) layout->removeWidget(row);
  // Removing rows at or after the anchor leaves the anchor index in place.
  int at = anchor;
  for (std::size_t g = 0; g < plan.groups.size(); ++g) {
    if (resolved[g].empty()) continue;
    if (plan.titled && complete)
      layout->insertWidget(at++, new AttributeGroupTitle(QString::fromLatin1(plan.groups[g].title), owner));
    for (const auto& rows : resolved[g]) {
      if (!rows[1]) { layout->insertWidget(at++, rows[0]); continue; }
      auto* pair = new QHBoxLayout;
      pair->setContentsMargins(0, 0, 0, 0);
      pair->setSpacing(4);
      pair->addWidget(rows[0]);
      pair->addWidget(rows[1]);
      layout->insertLayout(at++, pair);
    }
  }
}

}  // namespace vecto::ui::windows
