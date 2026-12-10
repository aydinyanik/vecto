// GAME-032: Skins in a Game Character export (game_character_skins_export.hpp).
#include "vecto/application/game_character_skins_export.hpp"

#include "vecto/application/game_character_export.hpp"
#include "vecto/application/game_character_sequence.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/game_character_skins.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace vecto::application {

namespace {

using core::Document;
using core::Uuid;
using Status = GameCharacterStatus;

std::string in_quotes(std::string_view text) {
  return "‘" + std::string(text) + "’";
}

// The Drawing Layer a planned sequence came from.
Uuid layer_of(const GameCharacterPlan& plan, const GameCharacterSequence& sequence) {
  return plan.parts[sequence.part].id;
}

// The Skin a key value names, or empty (None, or a deleted Skin).
Uuid skin_of(const GameCharacterPlan& plan, const core::AnimationValue& value) {
  const auto* text = std::get_if<std::string>(&value);
  if (!text || !core::is_uuid_v7(*text)) return {};
  const Uuid id{*text};
  return core::find_game_character_skin(plan.settings.skins, id) ? id : Uuid{};
}

GameCharacterRow* row_with_id(GameCharacterPlan& plan, std::string_view id) {
  const auto found = std::ranges::find(plan.rows, id, &GameCharacterRow::id);
  return found == plan.rows.end() ? nullptr : &*found;
}

std::string joined(const std::vector<std::string>& names) {
  std::string text;
  for (std::size_t i = 0; i < names.size(); ++i) text += (i ? ", " : "") + names[i];
  return text;
}

}  // namespace

std::optional<std::string> convert_game_character_skin_track(const Document& document, GameCharacterPlan& plan,
                                                             const core::AnimationTrack& track,
                                                             const core::AnimationSource& source,
                                                             const GameCharacterAction& action) {
  if (track.property != core::kGameCharacterActiveSkin) return std::nullopt;
  if (track.owner != plan.root)
    return "The Active Skin of " + in_quotes(document.name_of(track.owner)) +
           " (another character) is keyed in this Action. Remove its keys, or exclude the Action.";
  if (track.keys.empty()) return std::string();
  // Step keys at Action-local frames: the value at the Action's start, then each key inside it.
  auto keys = track.keys;
  std::ranges::sort(keys, {}, &core::AnimationKey::frame);
  const double start = source.range_start;
  GameCharacterSkinTrack converted{action.id, {}};
  const auto value_at = [&](double frame) {
    const auto sampled = core::sample_track(track, frame);
    return sampled ? skin_of(plan, *sampled) : Uuid{};
  };
  converted.keys.push_back({0.0, value_at(start)});
  for (const auto& key : keys) {
    const double frame = key.frame - start;
    if (!(frame > 0.0) || frame > action.duration) continue;
    const auto skin = skin_of(plan, key.value);
    if (converted.keys.back().skin != skin) converted.keys.push_back({frame, skin});
  }
  plan.skins.tracks.push_back(std::move(converted));
  return std::string();
}

void plan_game_character_skins(const Document& document, GameCharacterPlan& plan,
                               const std::set<std::string>& excluded) {
  const auto& skins = plan.settings.skins;
  if (skins.empty()) return;
  // The sequence (index into plan.sequences) of each Drawing Layer that exports as one.
  std::map<std::string, std::size_t> sequences;
  for (std::size_t index = 0; index < plan.sequences.size(); ++index)
    if (plan.sequences[index].sequence) sequences.emplace(layer_of(plan, plan.sequences[index]).text(), index);
  // The frame names game code shows drawings by.
  plan.skins.frame_names.clear();
  for (const auto& sequence : plan.sequences) {
    std::vector<std::string> names;
    for (std::size_t cel = 0; cel < sequence.cels.size(); ++cel) {
      auto name = std::string(document.name_of(sequence.cels[cel]));
      if (name.empty()) name = "Drawing " + std::to_string(cel + 1);
      auto unique = name;
      for (std::size_t number = 2; std::ranges::find(names, unique) != names.end(); ++number)
        unique = name + " (" + std::to_string(number) + ")";
      names.push_back(std::move(unique));
    }
    plan.skins.frame_names.push_back(std::move(names));
  }
  std::map<std::string, std::vector<std::string>> skins_of_layer;
  std::map<std::string, std::set<std::string>> listed_drawings;  // per layer
  for (const auto& skin : skins) {
    GameCharacterRow row;
    row.id = "skin:" + skin.id.text();
    row.source = plan.root;
    row.name = skin.name;
    row.feature = "Skin";
    row.excluded = excluded.contains(row.id);
    GameCharacterSkinPlan planned{skin.id, skin.name, skin.id == plan.settings.active_skin, {}};
    std::vector<std::string> pairs;
    for (const auto& entry : skin.entries) {
      const auto found = sequences.find(entry.layer.text());
      if (found == sequences.end()) continue;  // the layer is gone, left out or a one-drawing cutout
      const auto& cels = plan.sequences[found->second].cels;
      const auto cel = std::ranges::find(cels, entry.drawing);
      if (cel == cels.end()) continue;
      planned.entries.emplace_back(found->second, static_cast<std::size_t>(cel - cels.begin()));
      pairs.push_back(std::string(document.name_of(entry.layer)) + ": " + std::string(document.name_of(entry.drawing)));
      if (!row.excluded) {
        skins_of_layer[entry.layer.text()].push_back(skin.name);
        listed_drawings[entry.layer.text()].insert(entry.drawing.text());
      }
    }
    row.status = Status::live;
    row.reason = pairs.empty() ? "Lists no Drawing Layer that exports with several drawings; it shows nothing."
                               : joined(pairs) + ".";
    if (planned.setup) row.reason += " The Active Skin: the game starts with it.";
    if (!row.excluded) plan.skins.skins.push_back(std::move(planned));
    plan.rows.push_back(std::move(row));
  }
  // Each sequence layer's row says which Skins it is in, and which of its drawings no Skin lists.
  for (const auto& [layer, index] : sequences) {
    auto* row = row_with_id(plan, layer);
    if (!row) continue;
    const auto& in = skins_of_layer[layer];
    if (in.empty()) {
      row->reason += " In no Skin.";
      continue;
    }
    row->reason += (in.size() == 1 ? " In Skin " : " In Skins ") + joined(in) + ".";
    std::vector<std::string> unlisted;
    std::set<std::string> names;
    bool twice = false;
    for (const auto& cel : plan.sequences[index].cels) {
      const auto name = std::string(document.name_of(cel));
      twice = twice || !names.insert(name).second;
      if (!listed_drawings[layer].contains(cel.text())) unlisted.push_back(in_quotes(name));
    }
    if (!unlisted.empty())
      row->reason += " " + joined(unlisted) + (unlisted.size() == 1 ? " is" : " are") +
                     " in no Skin; exported, so game code can show it with set_attachment.";
    // Game code names drawings (set_attachment), so a Skin's layer needs distinct drawing names.
    if (twice && row->status != Status::refused) {
      row->status = Status::refused;
      row->reason = "Two drawings of this Drawing Layer share a name, and a Skin lists the layer. Game code shows "
                    "drawings by name; rename one of them.";
    }
  }
}

std::string add_game_character_skins_json(std::string json, const GameCharacterPlan& plan,
                                          const GameCharacterAtlas& atlas) {
  if (plan.skins.skins.empty()) return json;
  namespace runtime = vecto_runtime;
  runtime::tools::CharacterData data;
  std::string error;
  if (!runtime::tools::read_json(json, data, error))
    throw std::runtime_error("The runtime cannot read the exported character: " + error);
  const auto slot_of = [&](std::size_t part) -> std::uint32_t {
    for (std::uint32_t index = 0; index < data.slots.size(); ++index)
      if (data.text(data.slots[index].id) == plan.parts[part].id.text()) return index;
    return runtime::kNone;
  };
  // Skins: each pair whose layer exports as a sequence attachment.
  for (const auto& skin : plan.skins.skins) {
    runtime::SkinSetRecord record{};
    record.id = data.intern(skin.id.text());
    record.name = data.intern(skin.name);
    record.setup = skin.setup ? 1 : 0;
    record.first_entry = static_cast<std::uint32_t>(data.skin_entries.size());
    for (const auto& [sequence, cel] : skin.entries) {
      const auto part = plan.sequences[sequence].part;
      const auto slot = slot_of(part);
      if (slot == runtime::kNone || !game_character_sequence_atlas_of(atlas, part)) continue;
      data.skin_entries.push_back({slot, static_cast<std::uint32_t>(cel)});
    }
    record.entry_count = static_cast<std::uint32_t>(data.skin_entries.size()) - record.first_entry;
    data.skin_sets.push_back(record);
  }
  // Frame names: every frame of every sequence attachment, after its drawing.
  data.frame_names.assign(data.sequence_frames.size(), runtime::kNone);
  for (const auto& attachment : data.attachments) {
    if (attachment.kind != static_cast<std::uint32_t>(runtime::AttachmentKind::sequence)) continue;
    const auto& sequence = data.sequences.at(attachment.data);
    const auto planned = std::ranges::find_if(plan.sequences, [&](const GameCharacterSequence& item) {
      return plan.parts[item.part].id.text() == data.text(attachment.id);
    });
    const auto index = static_cast<std::size_t>(planned - plan.sequences.begin());
    if (planned == plan.sequences.end() || index >= plan.skins.frame_names.size() ||
        plan.skins.frame_names[index].size() != sequence.frame_count)
      throw std::runtime_error("A Drawing Layer's frames do not match its drawings.");
    for (std::uint32_t frame = 0; frame < sequence.frame_count; ++frame)
      data.frame_names[sequence.first_frame + frame] = data.intern(plan.skins.frame_names[index][frame]);
  }
  // Each Action's Active Skin track, after its other tracks: skin indices, -1 for None.
  const auto skin_index = [&](const Uuid& skin) -> float {
    for (std::size_t index = 0; index < plan.skins.skins.size(); ++index)
      if (plan.skins.skins[index].id == skin) return static_cast<float>(index);
    return -1.0f;
  };
  if (!plan.skins.tracks.empty()) {
    std::vector<runtime::TrackRecord> tracks;
    std::vector<runtime::KeyRecord> keys;
    for (std::size_t action = 0; action < data.actions.size(); ++action) {
      auto& record = data.actions[action];
      const auto first = static_cast<std::uint32_t>(tracks.size());
      for (std::uint32_t track = record.first_track; track < record.first_track + record.track_count; ++track) {
        auto copied = data.tracks.at(track);
        const auto first_key = static_cast<std::uint32_t>(keys.size());
        for (std::uint32_t key = copied.first_key; key < copied.first_key + copied.key_count; ++key)
          keys.push_back(data.keys.at(key));
        copied.first_key = first_key;
        tracks.push_back(copied);
      }
      // The file's Action ids are the animation sources' ids.
      const auto found = std::ranges::find_if(plan.skins.tracks, [&](const GameCharacterSkinTrack& item) {
        return item.action.text() == data.text(record.id);
      });
      if (found != plan.skins.tracks.end()) {
        runtime::TrackRecord skin_track{};
        skin_track.target_kind = runtime::kSkinTargetKind;
        skin_track.target = 0;
        skin_track.channel = runtime::kSkinChannelActive;
        skin_track.first_key = static_cast<std::uint32_t>(keys.size());
        for (const auto& key : found->keys) {
          runtime::KeyRecord out{};
          out.frame = static_cast<float>(key.frame);
          out.value = skin_index(key.skin);
          out.interpolation = static_cast<std::uint32_t>(runtime::Interpolation::step);
          if (skin_track.key_count > 0 && keys.back().value == out.value)
            continue;  // a Skin left out of the file reads None twice
          keys.push_back(out);
          ++skin_track.key_count;
        }
        tracks.push_back(skin_track);
      }
      record.first_track = first;
      record.track_count = static_cast<std::uint32_t>(tracks.size()) - first;
    }
    data.tracks = std::move(tracks);
    data.keys = std::move(keys);
  }
  return runtime::tools::write_json(data);
}

}  // namespace vecto::application
