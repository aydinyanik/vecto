#include "rig_bone_geometry.hpp"

#include "vecto/core/action_result.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rig_mirror.hpp"
#include "rig_symmetry_sync.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core::bone_geometry {

Uuid root_bone(const Document& doc, const Uuid& id) {
  Uuid root = id;
  for (auto node = doc.parent_of(id); node; node = doc.parent_of(*node))
    if (bone_of(doc, *node)) root = *node;
  return root;
}

std::optional<BoneSegment> segment_of(const Document& doc, const Uuid& id) {
  const auto* bone = bone_of(doc, id);
  const auto world = doc.world_matrix(id);
  if (!bone || !world) return std::nullopt;
  return BoneSegment{transform_point(*world, {}), transform_point(*world, {bone->length * bone->stretch, 0})};
}

double line_distance(const BoneSegment& line, Point p) noexcept {
  const double dx = line.tip.x - line.base.x, dy = line.tip.y - line.base.y, length = std::hypot(dx, dy);
  if (!(length > 0)) return std::hypot(p.x - line.base.x, p.y - line.base.y);
  return std::abs(dx * (p.y - line.base.y) - dy * (p.x - line.base.x)) / length;
}

Point project(const BoneSegment& line, Point p) noexcept {
  const double dx = line.tip.x - line.base.x, dy = line.tip.y - line.base.y, length2 = dx * dx + dy * dy;
  if (!(length2 > 0)) return line.base;
  const double t = ((p.x - line.base.x) * dx + (p.y - line.base.y) * dy) / length2;
  return {line.base.x + t * dx, line.base.y + t * dy};
}

std::optional<BoneSegment> mirror_line(const Document& doc, const Uuid& id, const RigMirrorSettings& settings) {
  const auto* board = doc.owning_artboard(id);
  const auto root = segment_of(doc, root_bone(doc, id));
  if (!board || !root) return std::nullopt;
  const Point centre = settings.center == RigMirrorSettings::Center::root
      ? root->base
      : transform_point(affine_from(board->transform), {board->width / 2, board->height / 2});
  const Point direction = settings.axis == RigMirrorSettings::Axis::vertical ? Point{0, 1} : Point{1, 0};
  return BoneSegment{centre, {centre.x + direction.x, centre.y + direction.y}};
}

bool on_line(const Document& doc, const Uuid& id, const BoneSegment& line, const BoneSegment& segment) {
  const auto root = segment_of(doc, root_bone(doc, id));
  const double tolerance = std::max(0.5, 0.005 * (root ? std::hypot(root->tip.x - root->base.x, root->tip.y - root->base.y) : 0.0));
  return line_distance(line, segment.base) <= tolerance && line_distance(line, segment.tip) <= tolerance;
}

std::optional<Uuid> make_partner(Document& doc, const DrawingLayerCommands& rig, const Uuid& id, const BoneSegment& line,
                                 const RigMirrorSettings& settings, bool adopt) {
  const auto parent = doc.parent_of(id);
  const auto* board = doc.owning_artboard(id);
  const auto drawn = segment_of(doc, id);
  if (!board || !drawn) return std::nullopt;
  const auto paired_parent = parent ? doc.rig_symmetry.partner_of(*parent) : std::nullopt;
  RigReflection reflection = kRigChildReflection;
  if (!paired_parent) {
    const auto space = parent ? doc.world_matrix(*parent) : std::optional{affine_from(board->transform)};
    const auto back = space ? inverse(*space) : std::nullopt;
    if (!back) return std::nullopt;
    const auto a = transform_point(*back, line.base), b = transform_point(*back, line.tip);
    reflection = {a, std::atan2(b.y - a.y, b.x - a.x) * 180 / std::numbers::pi};
  }
  const auto host = paired_parent ? paired_parent : parent;
  const auto* siblings = host ? doc.children_of(*host) : &board->children;
  std::optional<Uuid> adopted;
  if (adopt && siblings) {
    const auto mirrored = [&](Point p) {
      const auto q = project(line, p);
      return Point{2 * q.x - p.x, 2 * q.y - p.y};
    };
    const BoneSegment image{mirrored(drawn->base), mirrored(drawn->tip)};
    const double tolerance = std::max(2.0, 0.25 * std::hypot(drawn->tip.x - drawn->base.x, drawn->tip.y - drawn->base.y));
    double best = tolerance;
    for (const auto& sibling : *siblings) {
      const auto other = sibling == id || doc.rig_symmetry.pair_of(sibling) ? std::nullopt : segment_of(doc, sibling);
      if (!other) continue;
      const double off = std::max(std::hypot(other->base.x - image.base.x, other->base.y - image.base.y),
                                  std::hypot(other->tip.x - image.tip.x, other->tip.y - image.tip.y));
      if (off <= best) best = off, adopted = sibling;
    }
  }
  const auto partner = adopted ? *adopted : doc.create_group({board->id, host, siblings ? siblings->size() : 0});
  if (partner.text().empty() || (!adopted && !rig.initialize_bones(doc, {partner}).ok)) return std::nullopt;
  // Sides: the viewer's left of a vertical line (the top of a horizontal one) is "L".
  const bool left = settings.axis == RigMirrorSettings::Axis::vertical ? drawn->tip.x < line.base.x : drawn->tip.y < line.base.y;
  for (const auto& [node, on_left] : {std::pair{id, left}, std::pair{partner, !left}}) {
    auto value = *doc.find_group(node);
    if (!has_side_name(value.name)) {
      const std::string side = on_left ? "L" : "R";
      switch (settings.naming) {
        case RigMirrorSettings::Naming::suffix_space: value.name += " " + side; break;
        case RigMirrorSettings::Naming::suffix_dot: value.name += "." + side; break;
        case RigMirrorSettings::Naming::suffix_underscore: value.name += "_" + side; break;
        case RigMirrorSettings::Naming::prefix_space: value.name = side + " " + value.name; break;
        case RigMirrorSettings::Naming::none: break;
      }
    }
    (void)doc.replace_group(node, std::move(value));
  }
  if (!doc.rig_symmetry.pair({id, partner, RigSymmetryKind::mirror, reflection})) {
    if (!adopted) (void)doc.erase_nodes({partner});
    return std::nullopt;
  }
  if (const auto* pair = doc.rig_symmetry.pair_of(id)) (void)mirror_rig_pair(doc, *pair, id);
  return partner;
}

std::optional<AffineTransform> parent_world(const Document& doc, const Uuid& id) {
  if (const auto parent = doc.parent_of(id)) return doc.world_matrix(*parent);
  const auto* board = doc.owning_artboard(id);
  return board ? std::optional{affine_from(board->transform)} : std::nullopt;
}

std::optional<RigReflection> bisector_reflection(const Document& doc, const Uuid& a, const Uuid& b) {
  const auto first = segment_of(doc, a), second = segment_of(doc, b);
  const auto space = parent_world(doc, a);
  const auto back = space ? inverse(*space) : std::nullopt;
  if (!first || !second || !back) return std::nullopt;
  Point across{first->tip.x - second->tip.x, first->tip.y - second->tip.y};
  if (std::hypot(across.x, across.y) < 1e-9) across = {first->base.x - second->base.x, first->base.y - second->base.y};
  if (std::hypot(across.x, across.y) < 1e-9) return std::nullopt;
  const Point middle{(first->base.x + second->base.x) / 2, (first->base.y + second->base.y) / 2};
  const auto centre = transform_point(*back, middle);
  const auto along = transform_point(*back, {middle.x - across.y, middle.y + across.x});
  return RigReflection{centre, std::atan2(along.y - centre.y, along.x - centre.x) * 180 / std::numbers::pi};
}

}  // namespace vecto::core::bone_geometry
