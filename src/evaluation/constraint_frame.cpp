#include "constraint_frame.hpp"

#include "vecto/core/attachment.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/layout.hpp"

#include <cmath>

namespace vecto::core {

AffineTransform ConstraintFrame::local(const Uuid& id) const {
  return compose(layout_input_matrix(doc, id), attachment_local_matrix(doc, id));
}

const ArtboardIntent* ConstraintFrame::board_of(const Uuid& root) {
  const auto& boards = doc.artboards();
  if (boards.size() == 1) return &boards.front();  // every hierarchy root belongs to it
  if (root_boards_.empty())
    for (const auto& board : boards)
      for (const auto& child : board.children) root_boards_.emplace(child, &board);
  const auto found = root_boards_.find(root);
  return found == root_boards_.end() ? nullptr : found->second;
}

// Avoids Document::world_matrix's per-call root-to-artboard scan.
std::optional<AffineTransform> ConstraintFrame::world(const Uuid& id) {
  walk_.clear();
  auto cursor = id;
  for (std::size_t depth = 0;; ++depth) {
    if (depth > 4096 || !doc.transform_of(cursor)) return std::nullopt;
    walk_.push_back(local(cursor));
    const auto parent = doc.parent_of(cursor);
    if (!parent) break;
    cursor = *parent;
  }
  const auto* board = board_of(cursor);
  if (!board) return std::nullopt;
  auto result = affine_from(board->transform);
  for (auto it = walk_.rbegin(); it != walk_.rend(); ++it) result = compose(result, *it);
  return result;
}

std::optional<AffineTransform> ConstraintFrame::parent_world(const Uuid& id) {
  if (const auto parent = doc.parent_of(id)) return world(*parent);
  const auto* board = board_of(id);
  return board ? std::optional{affine_from(board->transform)} : std::nullopt;
}

const AffineTransform* ConstraintFrame::mapping(const Uuid& id) const {
  const auto found = rig.find(id);
  return found == rig.end() ? nullptr : &found->second;
}

void ConstraintFrame::set(const Uuid& id, std::optional<AffineTransform> value) {
  if (!doc.transform_of(id)) return;
  const auto identity = [](const AffineTransform& m) {
    const AffineTransform one;
    return std::abs(m.a - one.a) <= 1e-12 && std::abs(m.b - one.b) <= 1e-12 && std::abs(m.c - one.c) <= 1e-12 &&
           std::abs(m.d - one.d) <= 1e-12 && std::abs(m.tx) <= 1e-12 && std::abs(m.ty) <= 1e-12;
  };
  if (value && !identity(*value)) rig[id] = *value;
  else rig.erase(id);
}

void ConstraintFrame::prepend(const Uuid& id, const AffineTransform& m) {
  const auto* base = mapping(id);
  set(id, base ? compose(m, *base) : m);
}
}  // namespace vecto::core
