#include "playback_handle_refresh.hpp"

#include "vecto/core/document_intents.hpp"
#include "vecto/core/unrendered_objects.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {
namespace {

// The empty-parent handle hierarchy evaluation gives a visible canvas-placed Null or Bone on a
// shown artboard: it depends only on its own sampled transform and its plain ancestors.
std::optional<ManipulationProxy> null_handle(const Document& sampled, const EvaluatedScene& scene, const Uuid& id,
                                             bool exclude_guides) {
  const auto* board = sampled.owning_artboard(id);
  if (!board || board->visibility == Visibility::off ||
      std::ranges::none_of(scene.artboards, [&](const EvaluatedArtboard& shown) { return shown.id == board->id; }))
    return std::nullopt;
  // Shown as the evaluation walk decides it: the nearest set visibility on the way up counts.
  bool shown_decided = false;
  for (auto cursor = std::optional{id}; cursor; cursor = sampled.parent_of(*cursor)) {
    const auto* object = sampled.object_of(*cursor);
    if (!object || !object->enabled || (exclude_guides && object->guide)) return std::nullopt;
    if (shown_decided || object->visibility == Visibility::inherit) continue;
    if (object->visibility == Visibility::off) return std::nullopt;
    shown_decided = true;
  }
  const auto* transform = sampled.transform_of(id);
  const auto world = sampled.world_matrix(id);
  if (!transform || !world || !std::isfinite(transform->origin.x) || !std::isfinite(transform->origin.y))
    return std::nullopt;
  return ManipulationProxy{id, {transform->origin.x - 24.0, transform->origin.y - 24.0, 48.0, 48.0}, *world, {}, true};
}

using NullHandles = std::vector<std::pair<Uuid, std::optional<ManipulationProxy>>>;

// Whether the rebuild below would give `scene` back unchanged: every Null handle and artboard
// label it carries is the current one, none is missing and none is left over.
bool handles_current(const EvaluatedScene& scene, const Document& authored, const NullHandles& handles,
                     const std::unordered_map<Uuid, std::size_t>& slots) {
  std::size_t matched = 0;
  std::vector<bool> placed(handles.size());
  for (const auto& proxy : scene.manipulation_proxies) {
    if (!proxy.empty_parent) continue;
    if (!authored.contains_node(proxy.owner)) return false;
    const auto slot = slots.find(proxy.owner);
    if (slot == slots.end()) continue;
    const auto& handle = handles[slot->second].second;
    if (placed[slot->second] || !handle || *handle != proxy) return false;
    placed[slot->second] = true;
    ++matched;
  }
  const auto shown = static_cast<std::size_t>(std::ranges::count_if(handles, [](const auto& entry) {
    return entry.second.has_value();
  }));
  if (matched != shown) return false;
  return std::ranges::all_of(scene.artboards, [&](const EvaluatedArtboard& board) {
    const auto* found = authored.find_artboard(board.id);
    return !found || found->name == board.name;
  });
}

}  // namespace

std::shared_ptr<PlaybackScene> refresh_playback_handles(const PlaybackScene& saved,
    const Document& authored, const Document& sampled, std::uint64_t epoch, bool exclude_guides) {
  if (saved.revision == authored.mutation_revision() && saved.epoch == epoch) return {};
  // Every canvas-placed Null's handle is rebuilt, in place so picking order holds; handles of
  // deleted objects go.
  NullHandles handles;
  std::unordered_map<Uuid, std::size_t> slots;
  for (const auto& group : authored.groups())
    // Every Null whose own edits keep the cached frames, beside a reaching FX Layer too.
    if (unrendered_placement(authored, group.id, UnrenderedEdit::values) == UnrenderedObject::canvas) {
      slots.emplace(group.id, handles.size());
      handles.emplace_back(group.id, null_handle(sampled, saved.scene, group.id, exclude_guides));
    }
  // Most edits since (a transport range, a selection, another frame's object) change none of
  // them: the cached scene then stays as it is, without a copy or a new cache entry.
  if (handles_current(saved.scene, authored, handles, slots)) return {};
  auto refreshed = std::make_shared<PlaybackScene>(saved);
  refreshed->revision = authored.mutation_revision();
  refreshed->epoch = epoch;
  auto& scene = refreshed->scene;
  std::vector<bool> placed(handles.size());
  std::vector<ManipulationProxy> proxies;
  proxies.reserve(scene.manipulation_proxies.size());
  for (auto& proxy : scene.manipulation_proxies) {
    if (!proxy.empty_parent) { proxies.push_back(std::move(proxy)); continue; }
    if (!authored.contains_node(proxy.owner)) continue;
    const auto slot = slots.find(proxy.owner);
    if (slot == slots.end()) { proxies.push_back(std::move(proxy)); continue; }
    if (placed[slot->second] || !handles[slot->second].second) continue;
    placed[slot->second] = true;
    proxies.push_back(*handles[slot->second].second);
  }
  for (std::size_t i = 0; i < handles.size(); ++i)
    if (!placed[i] && handles[i].second) proxies.push_back(*handles[i].second);
  scene.manipulation_proxies = std::move(proxies);
  for (auto& board : scene.artboards)
    if (const auto* found = authored.find_artboard(board.id)) board.name = found->name;
  return refreshed;
}

}  // namespace vecto::core
