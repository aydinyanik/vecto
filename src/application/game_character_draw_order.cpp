// GAME-035: Draw Order in the Game Character export (game_character_draw_order.hpp).
#include "vecto/application/game_character_draw_order.hpp"

#include "vecto/core/character_draw_order.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto_runtime_tools/character_data.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace vecto::application {
namespace {

using Status = GameCharacterStatus;

GameCharacterDrawOrderEntry* entry_of(GameCharacterPlan& plan, const core::Uuid& object) {
  const auto found = std::ranges::find(plan.draw_order, object, &GameCharacterDrawOrderEntry::object);
  return found == plan.draw_order.end() ? nullptr : &*found;
}

// The plan node or part of `object`, as a new entry; nothing when the export writes neither (the
// root, an object inside a part, a hidden or excluded object).
std::optional<GameCharacterDrawOrderEntry> target_of(const core::Document& document, const GameCharacterPlan& plan,
                                                     const core::Uuid& object) {
  if (object == plan.root) return std::nullopt;
  GameCharacterDrawOrderEntry entry;
  entry.object = object;
  if (const auto* intent = document.object_of(object)) entry.offset = intent->draw_order;
  if (const auto node = std::ranges::find(plan.nodes, object, &GameCharacterNode::id); node != plan.nodes.end()) {
    entry.node = static_cast<std::size_t>(node - plan.nodes.begin());
    return entry;
  }
  if (const auto part = std::ranges::find(plan.parts, object, &GameCharacterPart::id); part != plan.parts.end()) {
    entry.part = static_cast<std::size_t>(part - plan.parts.begin());
    return entry;
  }
  return std::nullopt;
}

std::int32_t whole(const std::optional<core::AnimationValue>& value) {
  if (!value) return 0;
  if (const auto* integer = std::get_if<std::int64_t>(&*value)) return static_cast<std::int32_t>(*integer);
  if (const auto* number = std::get_if<double>(&*value)) return static_cast<std::int32_t>(std::lround(*number));
  return 0;
}

}  // namespace

bool convert_game_character_draw_order_track(const core::Document& document, GameCharacterPlan& plan,
                                             const core::AnimationTrack& track, const core::AnimationSource& source,
                                             std::string& problem) {
  if (track.property != core::kNodeDrawOrder) return false;
  problem.clear();
  if (track.keys.empty()) return true;
  auto* entry = entry_of(plan, track.owner);
  if (!entry) {
    auto created = target_of(document, plan, track.owner);
    if (!created) return true;  // nothing the export writes: its parts are left out with it
    plan.draw_order.push_back(std::move(*created));
    entry = &plan.draw_order.back();
  }
  // Step keys at Action-local frames: the value at the Action's start, then each key inside it.
  const double start = source.range_start;
  const double duration = std::max(0.0, source.range_end - source.range_start);
  GameCharacterDrawOrderTrack converted;
  converted.action = source.id;
  converted.keys.push_back({0.0, static_cast<double>(whole(core::sample_track(track, start))),
                            GameCharacterInterpolation::step});
  auto keys = track.keys;
  std::ranges::sort(keys, {}, &core::AnimationKey::frame);
  for (const auto& key : keys) {
    const double frame = key.frame - start;
    if (frame <= 0.0 || frame > duration) continue;
    converted.keys.push_back({frame, static_cast<double>(whole(core::sample_track(track, key.frame))),
                              GameCharacterInterpolation::step});
  }
  entry->tracks.push_back(std::move(converted));
  return true;
}

void finish_game_character_draw_order(const core::Document& document, const core::Uuid& root,
                                      const std::set<std::string>& excluded, GameCharacterPlan& plan) {
  // Objects with a rest Draw Order and no key in any exported Action.
  for (const auto& node : plan.nodes)
    if (const auto* intent = document.object_of(node.id); intent && intent->draw_order != 0 && !entry_of(plan, node.id))
      if (auto entry = target_of(document, plan, node.id)) plan.draw_order.push_back(std::move(*entry));
  for (const auto& part : plan.parts)
    if (const auto* intent = document.object_of(part.id); intent && intent->draw_order != 0 && !entry_of(plan, part.id))
      if (auto entry = target_of(document, plan, part.id)) plan.draw_order.push_back(std::move(*entry));
  // Entries of Actions the export leaves out carry no track; their rest value stays.
  std::erase_if(plan.draw_order, [](const GameCharacterDrawOrderEntry& entry) {
    return entry.offset == 0 && entry.tracks.empty();
  });
  if (plan.draw_order.empty()) return;

  GameCharacterRow row;
  row.id = "draw_order:" + root.text();
  row.source = root;
  row.name = "Draw Order";
  row.feature = "Draw Order";
  row.excluded = excluded.contains(row.id);
  // Vecto counts the parts of the outermost defined character; the game counts its slots.
  const auto* outer = core::draw_order_character(document, root);
  const auto counted = core::character_draw_order(document, outer ? outer->owner : root).parts;
  const bool same = std::ranges::all_of(counted, [&](const core::Uuid& part) {
    return std::ranges::find(plan.parts, part, &GameCharacterPart::id) != plan.parts.end();
  });
  if (same) {
    row.status = Status::live;
    row.reason = "Parts move in front of or behind each other in the game as in Vecto.";
  } else {
    row.status = Status::converted;
    row.reason = "Some parts Vecto counts for Draw Order are not in the export (hidden, turned off, left out or "
                 "outside this character), so a part can land in another place in the game. Show them, or key "
                 "Draw Order so the order does not pass over them.";
  }
  plan.rows.push_back(std::move(row));
}

namespace {

void reset_branch_draw_order(core::Document& document, const core::Uuid& id) {
  if (const auto* object = document.object_of(id); object && object->draw_order != 0)
    document.mutable_object_of(id)->draw_order = 0;
  if (const auto* children = document.children_of(id)) {
    const auto copy = *children;
    for (const auto& child : copy) reset_branch_draw_order(document, child);
  }
}

}  // namespace

void reset_game_character_draw_order(core::Document& document, const core::Uuid& root) {
  // The outermost defined character orders the parts Vecto draws (character_draw_order.hpp).
  const auto* outer = core::draw_order_character(document, root);
  reset_branch_draw_order(document, outer ? outer->owner : root);
}

std::string add_game_character_draw_order_json(std::string json, const GameCharacterPlan& plan,
                                               const GameCharacterAtlas& atlas) {
  if (plan.draw_order.empty()) return json;
  namespace runtime = vecto_runtime;
  runtime::tools::CharacterData data;
  std::string error;
  if (!runtime::tools::read_json(json, data, error))
    throw std::runtime_error("The runtime cannot read the exported character: " + error);
  if (data.nodes.size() != plan.nodes.size()) throw std::runtime_error("The exported nodes do not match the plan.");
  // Slot of a part: its place in the slot table (the atlas's draw order).
  const auto slot_of = [&](std::size_t part) -> std::optional<std::uint32_t> {
    const auto found = std::ranges::find(atlas.draw_order, part);
    if (found == atlas.draw_order.end()) return std::nullopt;
    return static_cast<std::uint32_t>(found - atlas.draw_order.begin());
  };
  const auto below = [&](std::uint32_t slot, std::uint32_t node) {
    for (auto at = data.slots[slot].node; at != runtime::kNone; at = data.nodes[at].parent)
      if (at == node) return true;
    return false;
  };
  struct Placed final {
    const GameCharacterDrawOrderEntry* entry;
    runtime::DrawOrderRecord record;
  };
  std::vector<Placed> placed;
  for (const auto& entry : plan.draw_order) {
    runtime::DrawOrderRecord record{};
    record.offset = std::clamp(entry.offset, -core::kDrawOrderMaximum, core::kDrawOrderMaximum);
    if (entry.part) {
      const auto slot = slot_of(*entry.part);
      if (!slot) continue;  // an empty part draws nothing in the game
      record.target_kind = static_cast<std::uint32_t>(runtime::TargetKind::slot);
      record.target = record.first_slot = *slot;
      record.slot_count = 1;
    } else {
      const auto node = static_cast<std::uint32_t>(*entry.node);
      std::uint32_t first = runtime::kNone, last = 0;
      for (std::uint32_t slot = 0; slot < data.slots.size(); ++slot)
        if (below(slot, node)) {
          first = std::min(first, slot);
          last = slot;
        }
      if (first == runtime::kNone) continue;  // a Group with nothing drawn
      record.target_kind = static_cast<std::uint32_t>(runtime::TargetKind::node);
      record.target = node;
      record.first_slot = first;
      record.slot_count = last - first + 1;
    }
    placed.push_back({&entry, record});
  }
  // An object before the objects inside it, back to front (section 24.1).
  std::ranges::stable_sort(placed, {}, [](const Placed& value) {
    return std::make_tuple(value.record.first_slot, -static_cast<std::int64_t>(value.record.slot_count),
                           value.record.target_kind, value.record.target);
  });
  for (const auto& value : placed) data.draw_orders.push_back(value.record);

  // Each Action's tracks, then its Draw Order tracks; keys follow their tracks.
  std::vector<runtime::TrackRecord> tracks;
  std::vector<runtime::KeyRecord> keys;
  for (auto& action : data.actions) {
    const auto first_track = static_cast<std::uint32_t>(tracks.size());
    for (std::uint32_t index = action.first_track; index < action.first_track + action.track_count; ++index) {
      auto track = data.tracks[index];
      const auto first_key = static_cast<std::uint32_t>(keys.size());
      const auto from = data.keys.begin() + static_cast<std::ptrdiff_t>(track.first_key);
      keys.insert(keys.end(), from, from + static_cast<std::ptrdiff_t>(track.key_count));
      track.first_key = first_key;
      tracks.push_back(track);
    }
    for (const auto& value : placed) {
      const auto found = std::ranges::find_if(value.entry->tracks, [&](const GameCharacterDrawOrderTrack& track) {
        return track.action.text() == data.text(action.id);
      });
      if (found == value.entry->tracks.end()) continue;
      runtime::TrackRecord track{value.record.target_kind, value.record.target,
                                 static_cast<std::uint32_t>(runtime::Channel::draw_order),
                                 static_cast<std::uint32_t>(keys.size()), 0};
      for (const auto& key : found->keys) {
        runtime::KeyRecord record{};
        record.frame = static_cast<float>(key.frame);
        record.value = static_cast<float>(std::clamp(key.value, -99.0, 99.0));
        record.interpolation = static_cast<std::uint32_t>(runtime::Interpolation::step);
        keys.push_back(record);
        ++track.key_count;
      }
      tracks.push_back(track);
    }
    action.first_track = first_track;
    action.track_count = static_cast<std::uint32_t>(tracks.size()) - first_track;
  }
  data.tracks = std::move(tracks);
  data.keys = std::move(keys);
  return runtime::tools::write_json(data);
}

void add_game_character_slot_order(const core::Document& document, const GameCharacterPlan& plan,
                                   const GameCharacterAtlas& atlas, vecto_runtime::tools::ReferencePose& pose) {
  if (plan.draw_order.empty()) return;
  // The parts in the order Vecto draws them: its outermost defined character's Draw Order.
  const auto* outer = core::draw_order_character(document, plan.root);
  const auto counted = core::character_draw_order(document, outer ? outer->owner : plan.root);
  const auto order = core::character_part_order(counted);
  std::unordered_map<core::Uuid, std::uint32_t> slot_of;
  for (std::uint32_t slot = 0; slot < atlas.draw_order.size(); ++slot)
    slot_of.emplace(plan.parts[atlas.draw_order[slot]].id, slot);
  std::vector<bool> placed(atlas.draw_order.size(), false);
  for (const auto part : order)
    if (const auto found = slot_of.find(counted.parts[part]); found != slot_of.end() && !placed[found->second]) {
      pose.slot_order.push_back(found->second);
      placed[found->second] = true;
    }
  // A slot Vecto does not count (none should be) keeps its place at the end.
  for (std::uint32_t slot = 0; slot < placed.size(); ++slot)
    if (!placed[slot]) pose.slot_order.push_back(slot);
}

}  // namespace vecto::application
