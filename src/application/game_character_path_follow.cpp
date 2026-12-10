// GAME-022: a Path Follow tag compiled for the runtime (include/vecto/application/
// game_character_controls.hpp). Live when every target is a plain path inside the character
// that does not deform and whose Group moves rigidly: the path is sampled from Vecto's own
// arc-length table (the curve the constraint pass follows) into a polyline with normalized
// lengths and tangents in its Group's frame, fine enough that the runtime's interpolation stays
// below the conformance tolerance.
#include "vecto/application/game_character_controls.hpp"

#include "vecto/application/game_character_export.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/controls_format.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

namespace vecto::application {
namespace {
using core::Document;
using core::Point;
using core::Uuid;
namespace runtime = vecto_runtime;

std::string in_quotes(std::string_view name) { return "‘" + std::string(name) + "’"; }

constexpr std::size_t kMaximumPoints = 65536;

struct Sample final {
  double u{};
  Point point;
  Point tangent;  // unit
};

class PathSampler final {
 public:
  PathSampler(const geometry::ArcLengthTable& table, double tolerance) : table_(table), tolerance_(tolerance) {}

  // Vecto's path_frame at `u`: the point and the unit tangent.
  std::optional<Sample> at(double u) const {
    const auto coordinate = geometry::path_coordinate_at(table_, 0, u);
    if (coordinate.degenerate) return std::nullopt;
    const auto tangent = geometry::path_tangent_at(table_, coordinate);
    const double length = std::hypot(tangent.x, tangent.y);
    if (!(length > 1e-12)) return std::nullopt;
    return Sample{u, coordinate.point, {tangent.x / length, tangent.y / length}};
  }

  // Samples [0, 1]: 64 even intervals, each halved until its middle lies on the chord and the
  // tangent turns linearly within the tolerance.
  bool run(std::vector<Sample>& out) const {
    constexpr int kStart = 64;
    auto previous = at(0);
    if (!previous) return false;
    out.push_back(*previous);
    for (int index = 1; index <= kStart; ++index) {
      const auto next = at(double(index) / kStart);
      if (!next || !refine(*previous, *next, out)) return false;
      previous = next;
    }
    return out.size() <= kMaximumPoints;
  }

 private:
  bool refine(const Sample& a, const Sample& b, std::vector<Sample>& out) const {
    if (out.size() > kMaximumPoints) return false;
    const double middle_u = (a.u + b.u) / 2;
    if (b.u - a.u > 4e-6) {
      const auto middle = at(middle_u);
      if (!middle) return false;
      const Point chord{(a.point.x + b.point.x) / 2, (a.point.y + b.point.y) / 2};
      const Point turn{(a.tangent.x + b.tangent.x) / 2, (a.tangent.y + b.tangent.y) / 2};
      const double off = std::hypot(middle->point.x - chord.x, middle->point.y - chord.y);
      const double angle = std::abs(std::remainder(std::atan2(middle->tangent.y, middle->tangent.x) -
                                                       std::atan2(turn.y, turn.x),
                                                   2 * std::numbers::pi));
      // The interpolated tangent's turn stays within half the stated turn tolerance.
      if (off > tolerance_ || angle > runtime::kPathTurnTolerance / 2) return refine(a, *middle, out) && refine(*middle, b, out);
    }
    out.push_back(b);
    return true;
  }

  const geometry::ArcLengthTable& table_;
  double tolerance_;
};

bool keyed(const Document& doc, const Uuid& id, bool scale_only) {
  const auto touches = [&](const core::AnimationTrack& track) {
    if (track.owner != id) return false;
    if (!scale_only) return true;
    return track.property == core::kTransformScaleX || track.property == core::kTransformScaleY ||
           track.property == "bone.stretch";
  };
  for (const auto& source : doc.animation_sources())
    if (std::ranges::any_of(source.tracks, touches)) return true;
  return std::ranges::any_of(doc.base_animation_tracks(), touches);
}

}  // namespace

std::string compile_game_character_path_follow(const Document& doc, const core::ConstraintTag& tag, std::size_t owner,
                                               GameCharacterPlan& plan, GameCharacterConstraint& entry) {
  const auto& settings = tag.settings;
  entry.kind = runtime::kConstraintKindPathFollow;
  entry.owner = owner;
  const auto channels = core::constraint_written_channels(tag);
  entry.flags = (channels.position_x ? runtime::kConstraintPositionX : 0u) |
                (channels.position_y ? runtime::kConstraintPositionY : 0u) |
                (channels.rotation ? runtime::kConstraintRotation : 0u);
  entry.axis = static_cast<std::uint32_t>(settings.axis);
  entry.params[runtime::path_follow_param::progress] = settings.progress;
  entry.params[runtime::path_follow_param::align] = settings.align ? 1 : 0;
  entry.params[runtime::path_follow_param::follow_stretch] = settings.follow_stretch ? 1 : 0;
  std::vector<GameCharacterPath> paths;
  for (std::size_t index = 0; index < tag.targets.size(); ++index) {
    const auto& target = tag.targets[index];
    const auto* path = target.object.empty() ? nullptr : doc.find_path(target.object);
    if (!path) return "Path Follow exports along a plain path. Pick a path as the target.";
    const auto path_name = in_quotes(doc.name_of(target.object));
    // The path's Group: its nearest ancestor that is a node of this character.
    std::optional<std::size_t> node;
    for (auto cursor = doc.parent_of(target.object); cursor && !node; cursor = doc.parent_of(*cursor))
      for (std::size_t n = 0; n < plan.nodes.size(); ++n)
        if (plan.nodes[n].id == *cursor && plan.nodes[n].kind != GameCharacterNodeKind::external_target) node = n;
    if (!node)
      return "The path " + path_name + " is outside this Game Character. Move it into the character to follow it in "
             "a game.";
    const auto* children = doc.children_of(target.object);
    const auto* object = doc.object_of(target.object);
    if ((children && !children->empty()) || (object && !object->node_graphs.empty()) || keyed(doc, target.object, false))
      return "The path " + path_name + " changes shape or moves (keys, deformers or node graphs). Path Follow is Live "
             "only along a path that does not deform; it bakes in a later version.";
    for (std::optional<std::size_t> at = node; at; at = plan.nodes[*at].parent) {
      const auto& id = plan.nodes[*at].id;
      if (keyed(doc, id, true))
        return in_quotes(plan.nodes[*at].name) + " scales or stretches in an Action and carries the path " + path_name +
               ". Path Follow is Live only along a path that moves rigidly.";
      if (const auto* stack = doc.object_constraints.find(id))
        for (const auto& other : stack->tags)
          if (other.enabled && other.kind != core::ObjectConstraintKind::poses)
            return "A constraint moves " + in_quotes(plan.nodes[*at].name) + ", which carries the path " + path_name +
                   ". Path Follow on a constrained path exports in a later version.";
    }
    // Vecto's curve: the path's evaluated geometry in artboard space, its first contour.
    const auto world = doc.world_matrix(target.object);
    const auto node_world = doc.world_matrix(plan.nodes[*node].id);
    if (!world || !node_world) return "The path " + path_name + " has no place on the artboard.";
    const auto curve = core::transform_canonical_path(
        std::make_shared<const core::CanonicalPath>(core::evaluate_live_path_corners(*path)), *world);
    const auto table = geometry::build_arc_length_table(*curve, core::EvaluationQuality::final);
    if (table.contours.empty() || !(table.contours.front().length > 1e-9))
      return "The path " + path_name + " has no length.";
    // The path attachment's stated flattening tolerance (character units, spec section 18.2).
    std::vector<Sample> samples;
    if (!PathSampler(table, runtime::kPathFlatteningTolerance).run(samples))
      return "The path " + path_name + " is too detailed or has a cusp. Simplify it.";
    // Into the frame of the path's Group: its pivot is the runtime node's origin.
    const auto* group_transform = doc.transform_of(plan.nodes[*node].id);
    const auto frame = core::compose(*node_world, {1, 0, 0, 1, group_transform->origin.x, group_transform->origin.y});
    const auto inverse = core::inverse(frame);
    if (!inverse) return "The Group carrying the path " + path_name + " is scaled to zero.";
    GameCharacterPath out;
    out.id = "path:" + target.object.text() + ":" + tag.id.text() + ":" + std::to_string(index);
    out.name = std::string(doc.name_of(target.object)) + " · " + (tag.name.empty() ? "Path Follow" : tag.name);
    out.node_id = plan.nodes[*node].id.text();
    out.constraint_id = tag.id.text();
    out.target = index;
    out.closed = table.contours.front().closed;
    float previous = -1;
    for (const auto& sample : samples) {
      // 32-bit lengths increase strictly; a sample that would repeat one is dropped.
      const float length = sample.u >= 1 ? 1.0f : static_cast<float>(sample.u);
      if (!(length > previous)) continue;
      if (length == 1.0f && sample.u < 1) continue;
      previous = length;
      const auto local = core::transform_point(*inverse, sample.point);
      const auto& m = *inverse;
      Point along{m.a * sample.tangent.x + m.c * sample.tangent.y, m.b * sample.tangent.x + m.d * sample.tangent.y};
      const double size = std::hypot(along.x, along.y);
      out.points.push_back({local.x, local.y, double(length), along.x / size, along.y / size});
    }
    if (out.points.size() < 2 || out.points.back()[2] != 1.0) return "The path " + path_name + " is too short.";
    entry.targets.push_back({*node, target.weight, target.offset_position.x, target.offset_position.y,
                             target.offset_rotation, target.offset_scale.x, target.offset_scale.y});
    paths.push_back(std::move(out));
  }
  if (tag.targets.empty()) return "Pick a path as the target.";
  for (auto& path : paths) plan.controls.paths.push_back(std::move(path));
  return {};
}

}  // namespace vecto::application
