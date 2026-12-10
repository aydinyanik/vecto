#include "vecto/core/perspective.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
std::string_view perspective_role_name(PerspectiveRole role) noexcept {
  switch (role) {
    case PerspectiveRole::grid: return "Perspective Grid";
    case PerspectiveRole::plane: return "Perspective Plane";
    case PerspectiveRole::assembly: return "Linked Face Group";
  }
  return {};
}

bool initialize_perspective_group(Document& document, const Uuid& id, PerspectiveIntent intent) {
  const auto* group = document.find_group(id);
  const auto* board = document.owning_artboard(id);
  if (!group || !board) return false;
  if (intent.role != PerspectiveRole::grid && !perspective_ancestor(document, id, PerspectiveRole::grid)) return false;
  auto replacement = *group;
  replacement.perspective = intent;
  if (!document.replace_group(id, std::move(replacement))) return false;
  if (intent.role == PerspectiveRole::plane) return true;
  const auto add = [&](std::string name, PerspectiveOrientation orientation, PerspectiveFace face) {
    const auto plane = document.create_group({board->id, id, document.children_of(id)->size()}, {}, std::move(name));
    if (plane.text().empty()) return false;
    PerspectiveIntent value;
    value.role = PerspectiveRole::plane; value.orientation = orientation; value.face = face;
    return initialize_perspective_group(document, plane, value);
  };
  if (intent.role == PerspectiveRole::grid)
    return add("Left · XY", PerspectiveOrientation::xy, PerspectiveFace::none) &&
           add("Right · ZY", PerspectiveOrientation::zy, PerspectiveFace::none) &&
           add("Ground · XZ", PerspectiveOrientation::xz, PerspectiveFace::none);
  return add("Front", PerspectiveOrientation::xy, PerspectiveFace::front) &&
         add("Left side", PerspectiveOrientation::zy, PerspectiveFace::left) &&
         add("Right side", PerspectiveOrientation::zy, PerspectiveFace::right) &&
         add("Bottom", PerspectiveOrientation::xz, PerspectiveFace::bottom) &&
         add("Top", PerspectiveOrientation::xz, PerspectiveFace::top);
}
} // namespace vecto::core
