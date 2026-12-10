// Solved Camera Sample graph node (TRACK-003 T3a-1, T3b scene alignment and shutter taps; motion-tracking.md 6.3, 11.3, 12.1, 12.3): the
// native camera values of a Motion Tracker's accepted camera solve on the frame the footage shows,
// for the camera that owns the graph (solved_camera.hpp). One computation per pass serves every socket.
#include "node_graph_pass.hpp"
#include "node_graph_program.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/solved_camera_frame.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/track_constraint.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core::graph_engine {
namespace {
// The camera's own sampled values (pre-graph): what the Write publishes without a solved camera.
SolvedCameraOutput incoming(const Document& doc, const Uuid& owner, const CameraIntent& lens) {
  SolvedCameraOutput out;
  if (const auto* t = doc.transform_of(owner)) {
    out.pose.position_x = t->position.x; out.pose.position_y = t->position.y; out.pose.position_z = t->spatial.position_z;
    out.pose.rotation_x = t->spatial.rotation_x; out.pose.rotation_y = t->spatial.rotation_y; out.pose.rotation_z = t->rotation;
  }
  out.pose.focal_length = lens.focal_length; out.pose.shift_x = lens.horizontal_film_offset; out.pose.shift_y = lens.vertical_film_offset;
  out.pose.lens_model = lens.lens_model;
  out.pose.k1 = lens.distortion_k1; out.pose.k2 = lens.distortion_k2; out.pose.k3 = lens.distortion_k3;
  out.pose.p1 = lens.distortion_p1; out.pose.p2 = lens.distortion_p2;
  return out;
}
std::pair<std::optional<SolvedCameraOutput>, std::string> compute(GraphPass& pass, const Context& ctx) {
  const auto& node = *ctx.node;
  const auto& doc = pass.document;
  const auto& owner = ctx.graph().owner;
  const auto hold = pass_input(pass, ctx, 0);
  const auto* held = hold ? std::get_if<bool>(&*hold) : nullptr;
  if (!held) return {std::nullopt, "Hold requires a Boolean value."};
  std::string error;
  const auto tracker_id = resolve_graph_reference(doc, owner, node.reference, &error);
  if (!tracker_id) return {std::nullopt, error.empty() ? "Pick the Motion Tracker whose camera solve drives this camera" : error};
  const auto* tracker = doc.motion_tracking.find(*tracker_id);
  if (!tracker) return {std::nullopt, "The Solved Camera Sample reads a Motion Tracker; this object is none"};
  const auto* lens = camera_of(doc, owner);
  if (!lens) return {std::nullopt, "A Solved Camera Sample drives a camera: place its graph on a camera"};
  // No accepted solve, or an outcome that publishes no camera: pending, not a failure.
  if (!tracker->solve || !camera_solve_published(tracker->solve->outcome) || !tracker->frames) return {incoming(doc, owner, *lens), {}};
  if (!pass.tracks) pass.tracks.emplace(pass.document, pass.frame, pass.authored, pass.geometry_context.quality == EvaluationQuality::final,
                                        pass.outer ? pass.outer->shutter_center : std::nullopt);
  auto& lookup = pass.tracks->lookup();
  const auto frame = lookup.frame_of(*tracker_id);
  if (!frame.problem.empty()) return {std::nullopt, frame.problem};
  // The frame-identity camera, or a shutter tap's along the solved path (spec 12.3; solved_camera_frame.hpp).
  const auto camera = frame.usable ? solved_camera_now(*tracker->solve, *tracker->frames, frame, *held) : std::nullopt;
  if (!camera) return {incoming(doc, owner, *lens), {}};
  // The placement chain: the footage and its ancestors, and the camera's parents.
  const auto footage = lookup.footage(*tracker_id);
  std::vector<Uuid> chain;
  for (std::optional<Uuid> at = footage; at && chain.size() < 4096; at = doc.parent_of(*at)) chain.push_back(*at);
  if (std::ranges::find(chain, owner) != chain.end()) return {std::nullopt, "A Solved Camera cannot be its own footage's ancestor"};
  for (std::optional<Uuid> at = doc.parent_of(owner); at && chain.size() < 8192; at = doc.parent_of(*at)) chain.push_back(*at);
  const auto* placement = pass_track_placement(pass, chain, error);
  if (!error.empty()) return {std::nullopt, error};
  const auto& placed = placement ? *placement : doc;
  // The plate's source -> artboard similarity on this frame.
  const auto world = solved_plate_placement(placed, footage);
  const Point centre{tracker->source.width / 2., tracker->source.height / 2.};
  const auto local = [&](Point p) { return lookup.to_local(*tracker_id, p); };
  const auto c = local(centre), x = local({centre.x + 1, centre.y}), y = local({centre.x, centre.y + 1});
  if (!world || !c || !x || !y) return {incoming(doc, owner, *lens), {}}; // the footage size is not known yet: a domain miss
  const auto plate = solved_plate_map(centre, transform_point(*world, *c), transform_point(*world, *x), transform_point(*world, *y));
  if (!plate) return {std::nullopt, "The footage must keep square pixels on the artboard (uniform scale, no shear) for a Solved Camera"};
  const auto* board = doc.owning_artboard(owner);
  const auto* transform = doc.transform_of(owner);
  if (!board || !transform) return {std::nullopt, "The Solved Camera has no artboard"};
  if (std::abs(transform->scale.x - 1) > 1e-9 || std::abs(transform->scale.y - 1) > 1e-9 || std::abs(transform->spatial.scale_z - 1) > 1e-9)
    return {std::nullopt, "The Solved Camera's scale must be 100 %"};
  std::optional<SpatialMatrix> parent;
  if (const auto above = doc.parent_of(owner)) {
    parent = spatial_world(placed, *above);
    if (!parent) return {std::nullopt, "The Solved Camera's parent has no spatial placement"};
  }
  std::string problem;
  const auto pose = solved_camera_pose(*tracker->solve, camera_scene_frame(*tracker->solve, tracker->scene), camera->camera, *plate, *lens, board->width, board->height, parent ? &*parent : nullptr,
                                       {transform->origin.x, transform->origin.y, transform->spatial.origin_z}, &problem, &camera->hint);
  if (!pose) return {std::nullopt, problem};
  return {SolvedCameraOutput{*pose, true, camera->camera.error, camera->held}, {}};
}
} // namespace

std::optional<GraphValue> evaluate_solved_camera(GraphPass& pass, const Context& ctx, std::string_view socket) {
  auto at = pass.solved_cameras.find(ctx.index());
  if (at == pass.solved_cameras.end()) {
    at = pass.solved_cameras.emplace(ctx.index(), compute(pass, ctx)).first;
    ++pass.result.operations;
  }
  const auto& [output, problem] = at->second;
  if (!problem.empty() || !output) { pass_diagnose(pass, ctx, problem.empty() ? "Solved Camera Sample is unavailable." : problem); return std::nullopt; }
  if (socket == kSolvedCameraValid) return GraphValue{output->valid};
  if (socket == kSolvedCameraError) return GraphValue{output->error};
  if (socket == kSolvedCameraLensModel) return GraphValue{std::string(lens_model_id(output->pose.lens_model))};
  if (std::ranges::find(kSolvedCameraSockets, socket) == kSolvedCameraSockets.end()) {
    pass_diagnose(pass, ctx, "Solved Camera Sample output socket is unavailable.");
    return std::nullopt;
  }
  return GraphValue{output->pose.value(socket)};
}

void pass_solved_write(GraphPass& pass, const PassWriter& writer, const Uuid& owner, std::string_view property) {
  const auto port = writer.compiled->port;
  const auto edges = pass.index.inputs(writer.context.index());
  if (port >= edges.size() || edges[port].source < 0) return;
  const auto& source = pass.contexts[static_cast<std::size_t>(edges[port].source)];
  if (source.node->kind != PropertyGraphNodeKind::solved_camera_sample) return;
  // Only the socket that drives this very channel: anything else (another channel, Error) is an ordinary write.
  const auto socket = std::ranges::find(kSolvedCameraSockets, graph_input_output(*writer.context.node, port));
  if (socket == kSolvedCameraSockets.end() || kSolvedCameraProperties[std::size_t(socket - kSolvedCameraSockets.begin())] != property) return;
  const auto at = pass.solved_cameras.find(source.index());
  if (at == pass.solved_cameras.end() || !at->second.first) return;
  const auto tracker = resolve_graph_reference(pass.document, source.graph().owner, source.node->reference);
  if (!tracker) return;
  const auto& output = *at->second.first;
  GraphSolvedWrite solved;
  solved.owner = owner; solved.property = std::string(property); solved.tracker = *tracker;
  solved.applied = output.valid; solved.held = output.held;
  pass.result.solved_writes.push_back(std::move(solved));
}
} // namespace vecto::core::graph_engine
