#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/group_intent.hpp"

#include <QtCore/QString>
#include <algorithm>
#include <array>

namespace vecto::ui::windows {
// The group `id` when it is a Drawing Layer.
inline const core::GroupIntent* drawing_layer(const core::Document& document, const core::Uuid& id) {
  const auto* group = document.find_group(id);
  return group && group->drawing_sheet ? group : nullptr;
}

// Number (child position), role letter and mouth-chart phonemes of a Drawing
// Layer's drawing, shared by the Dope Sheet bars and the Xsheet cells.
inline QString drawing_cel_label(const core::GroupIntent& layer, const core::Uuid& drawing, bool role, bool phonemes) {
  const auto& children = layer.children;
  const auto index = std::ranges::find(children, drawing) - children.begin();
  auto label = std::size_t(index) < children.size() ? QString::number(index + 1) : QStringLiteral("?");
  const auto& sheet = *layer.drawing_sheet;
  static constexpr std::array<const char*, core::kDrawingRoleCount> letters{"", "K", "B", "I", "S"};
  if (role) label += QString::fromLatin1(letters[std::size_t(core::drawing_role(sheet, drawing))]);
  if (phonemes && sheet.mouth_chart)
    if (const auto names = core::mouth_labels(*sheet.mouth_chart, drawing); !names.empty())
      label += QLatin1Char(' ') + QString::fromStdString(names);
  return label;
}
}  // namespace vecto::ui::windows
