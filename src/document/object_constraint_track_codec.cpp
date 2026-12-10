#include "object_constraint_track_codec.hpp"

#include "serialization_json_value.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/object_constraint.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <ostream>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>

namespace vecto::core {
namespace {
void number(std::ostream& out, double value) {
  std::array<char, 64> buffer{};
  const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::general, 17);
  out.write(buffer.data(), result.ptr - buffer.data());
}
}  // namespace

void encode_constraint_track(std::ostream& out, const ConstraintTarget& target) {
  if (!target.track) return;
  out << ",\"track\":{\"id\":\"" << target.track->track.text() << "\",\"x\":";
  number(out, target.track->reference.x);
  out << ",\"y\":";
  number(out, target.track->reference.y);
  if (target.track->corners) {
    out << ",\"corners\":[";
    for (std::size_t i = 0; i < 4; ++i) {
      if (i) out << ',';
      number(out, (*target.track->corners)[i].x);
      out << ',';
      number(out, (*target.track->corners)[i].y);
    }
    out << ']';
  }
  out << '}';
}

bool decode_constraint_track(const Json& encoded, ObjectConstraintKind kind, ConstraintTarget& target) {
  const auto* track = encoded.member("track");
  if (!track) return true;
  if (!constraint_kind_follows_tracks(kind) || track->kind != Json::Kind::object) return false;
  const auto* id = track->member("id");
  const auto* x = track->member("x");
  const auto* y = track->member("y");
  if (!id || id->kind != Json::Kind::string || !is_uuid_v7(id->string) || !x || x->kind != Json::Kind::number ||
      !y || y->kind != Json::Kind::number || !std::isfinite(x->number) || !std::isfinite(y->number))
    return false;
  target.track = ConstraintTrackRef{Uuid{id->string}, {x->number, y->number}};
  if (const auto* corners = track->member("corners")) {
    if (corners->kind != Json::Kind::array || corners->array.size() != 8) return false;
    std::array<Point, 4> quad{};
    for (std::size_t i = 0; i < 8; ++i) {
      const auto& value = corners->array[i];
      if (value.kind != Json::Kind::number || !std::isfinite(value.number)) return false;
      (i % 2 ? quad[i / 2].y : quad[i / 2].x) = value.number;
    }
    target.track->corners = quad;
  }
  return true;
}

void remap_copied_track_targets(Document& copy, const Document& source, const std::unordered_map<std::string, Uuid>& cloned) {
  remap_copied_graph_tracks(copy, source, cloned);  // Track Sample nodes follow the same renewed tracks
  std::unordered_map<Uuid, Uuid> renewed;  // old track -> the copied tracker's track
  std::unordered_set<Uuid> copies;
  for (const auto& [from, to] : cloned) {
    const auto* original = source.motion_tracking.find(Uuid{from});
    const auto* copied = original ? copy.motion_tracking.find(to) : nullptr;
    // A copied tracker whose 3D Layer was copied with it names the copy.
    if (copied && !copied->layer_3d.empty())
      if (const auto layer = cloned.find(std::string(copied->layer_3d.text())); layer != cloned.end()) {
        auto value = *copied;
        value.layer_3d = layer->second;
        (void)copy.motion_tracking.set(std::move(value));
        copied = copy.motion_tracking.find(to);
      }
    if (!copied || copied->points.size() != original->points.size()) continue;
    copies.insert(to);
    for (std::size_t i = 0; i < original->points.size(); ++i) renewed.emplace(original->points[i].id, copied->points[i].id);
    // The copy's camera solve names the copy's renewed tracks (its cameras and landmarks are shared data),
    // and so does its scene alignment (the picked landmarks; TRACK-003 T3b).
    if (copied->solve || copied->scene != CameraSceneAlignment{}) {
      auto value = *copied;
      if (copied->solve) {
        auto solve = *copied->solve;
        for (auto& track : solve.tracks)
          if (const auto found = renewed.find(track.track); found != renewed.end()) track.track = found->second;
        index_camera_solve(solve);
        value.solve = make_accounted_camera_solve(std::move(solve), true);  // a copy's own data: never refused mid-copy
      }
      remap_camera_scene_alignment(value.scene, renewed);
      (void)copy.motion_tracking.set(std::move(value));
    }
  }
  if (copies.empty()) return;
  std::vector<Uuid> tags;
  for (const auto& stack : copy.object_constraints.all())
    for (const auto& tag : stack.tags)
      if (std::ranges::any_of(tag.targets, [&](const auto& target) { return target.track && copies.contains(target.object); }))
        tags.push_back(tag.id);
  for (const auto& id : tags)
    if (auto* tag = copy.object_constraints.mutable_tag(id))
      for (auto& target : tag->targets)
        if (target.track && copies.contains(target.object))
          if (const auto found = renewed.find(target.track->track); found != renewed.end()) target.track->track = found->second;
}
}  // namespace vecto::core
