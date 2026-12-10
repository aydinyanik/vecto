// GAME-033: Drawing Layers in a Game Character export (game_character_sequence.hpp). The
// planner records each Drawing Layer's cels and turns the exposures of each Action into a step
// track of frame indices; the atlas renders every cel alone (the rest document shows all cels at
// once while it renders) and stores identical pictures once; the conformance reference plays each
// Action's exposures on its layer and reads back which cel Vecto's evaluated scene draws.
#include "vecto/application/game_character_sequence.hpp"

#include "vecto/application/game_character_pages.hpp"  // GAME-044
#include "vecto/application/output.hpp"
#include "vecto/core/animation.hpp"  // DRAWKEYS: sample_track
#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/group_intent.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <variant>

namespace vecto::application {
namespace {
using core::AffineTransform;
using core::Document;
using core::Point;
using core::Uuid;
using Status = GameCharacterStatus;

std::string in_quotes(std::string_view name) { return "‘" + std::string(name) + "’"; }

AffineTransform translation(Point offset) { return {1, 0, 0, 1, offset.x, offset.y}; }

GameCharacterRow* row_of(GameCharacterPlan& plan, const std::string& id) {
  const auto found = std::ranges::find(plan.rows, id, &GameCharacterRow::id);
  return found == plan.rows.end() ? nullptr : &*found;
}

void refuse(GameCharacterRow& row, std::string reason) {
  if (row.status == Status::refused) return;
  row.status = Status::refused;
  row.reason = std::move(reason);
}

const Uuid& layer_of(const GameCharacterPlan& plan, const GameCharacterSequence& sequence) {
  return plan.parts[sequence.part].id;
}

std::optional<std::size_t> cel_index(const GameCharacterSequence& sequence, const Uuid& drawing) {
  if (drawing.text().empty()) return std::nullopt;
  const auto found = std::ranges::find(sequence.cels, drawing);
  if (found == sequence.cels.end()) return std::nullopt;
  return static_cast<std::size_t>(found - sequence.cels.begin());
}

bool active_rig_binding(const Document& document, const Uuid& id) {
  const auto* bend = document.find_bend(id);
  if (!bend || bend->kind != core::DeformerKind::rig_binding) return false;
  return document.visibility_of(id) != core::Visibility::off && document.enabled_of(id) != false;
}

// A Rig Binding deforms its parent and everything below it: one among the children of the
// layer or of an ancestor up to the root, or anywhere inside the layer, reaches its cels.
bool under_rig_binding(const Document& document, const Uuid& layer, const Uuid& root) {
  for (std::optional<Uuid> at = layer; at; at = document.parent_of(*at)) {
    if (const auto* children = document.children_of(*at))
      if (std::ranges::any_of(*children, [&](const Uuid& child) { return active_rig_binding(document, child); }))
        return true;
    if (*at == root) break;
  }
  std::vector<Uuid> pending{layer};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) {
        if (active_rig_binding(document, child)) return true;
        pending.push_back(child);
      }
  }
  return false;
}

// The cel `sequence` shows in an evaluated scene: the child of the layer owning the first
// draw item under it.
std::optional<std::size_t> shown_cel(const Document& document, const core::EvaluatedScene& scene,
                                     const Uuid& layer, const GameCharacterSequence& sequence) {
  for (const auto& item : scene.items.view()) {
    std::optional<Uuid> at = item.owner;
    while (at) {
      const auto parent = document.parent_of(*at);
      if (parent && *parent == layer) return cel_index(sequence, *at);
      at = parent;
    }
  }
  return std::nullopt;
}

AffineTransform world_of(const Document& document, const Uuid& id) {
  const auto world = document.world_matrix(id);
  if (!world) throw std::runtime_error("The conformance check cannot place ‘" + std::string(document.name_of(id)) + "’.");
  return *world;
}

// --- Atlas page ------------------------------------------------------------------------

struct Block final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> pixels;  // trimmed RGBA8, atlas convention
};

Block block_of(const GameCharacterAtlas& atlas, const GameCharacterRegion& region) {
  // GAME-044: the region's own main-Size picture.
  if (!region.pixels.empty()) return {region.width, region.height, region.pixels.front()};
  Block block{region.width, region.height, {}};
  block.pixels.resize(std::size_t(region.width) * region.height * 4);
  for (std::uint32_t row = 0; row < region.height; ++row) {
    const auto from = (std::size_t(region.y + row) * atlas.width + region.x) * 4;
    std::memcpy(block.pixels.data() + std::size_t(row) * region.width * 4, atlas.rgba8.data() + from,
                std::size_t(region.width) * 4);
  }
  return block;
}

bool same_picture(const GameCharacterAtlas& atlas, const GameCharacterRegion& a, const GameCharacterRegion& b) {
  if (a.width != b.width || a.height != b.height || a.offset_x != b.offset_x || a.offset_y != b.offset_y ||
      a.original_width != b.original_width || a.original_height != b.original_height || a.rotated || b.rotated)
    return false;
  if (!a.pixels.empty() || !b.pixels.empty()) return a.pixels == b.pixels;  // GAME-044: equal at every Size
  return block_of(atlas, a).pixels == block_of(atlas, b).pixels;
}

// Writes a block at `placement` with `extrude` repeated edge pixels (game_character_atlas.cpp
// copy_region, unrotated).
void put_block(std::vector<std::uint8_t>& page, std::uint32_t page_width, const Block& block,
               const PackPlacement& placement, std::uint32_t extrude) {
  const auto e = static_cast<std::int64_t>(extrude);
  for (std::int64_t y = -e; y < std::int64_t(block.height) + e; ++y)
    for (std::int64_t x = -e; x < std::int64_t(block.width) + e; ++x) {
      const auto sx = static_cast<std::size_t>(std::clamp<std::int64_t>(x, 0, std::int64_t(block.width) - 1));
      const auto sy = static_cast<std::size_t>(std::clamp<std::int64_t>(y, 0, std::int64_t(block.height) - 1));
      const auto px = static_cast<std::size_t>(std::int64_t(placement.x) + x);
      const auto py = static_cast<std::size_t>(std::int64_t(placement.y) + y);
      std::memcpy(page.data() + (py * page_width + px) * 4, block.pixels.data() + (sy * block.width + sx) * 4, 4);
    }
}

// Packs every region of the atlas again (after shared cel pictures left the page) on the
// smallest page that holds them. Keeps the old page when they do not fit or any is rotated.
void repack(GameCharacterAtlas& atlas, const GameCharacterPlan& plan) {
  // GAME-044: regions keep their own pictures; the shared layout places them on as many pages
  // as the Page Size needs (one page: the packing below, unchanged).
  if (std::ranges::all_of(atlas.regions, [](const GameCharacterRegion& region) { return !region.pixels.empty(); })) {
    (void)lay_out_game_character_pages(atlas, plan);
    return;
  }
  std::vector<GameCharacterRegion*> regions;
  for (auto& region : atlas.regions) regions.push_back(&region);
  for (auto& sequence : atlas.sequences)
    for (auto& region : sequence.regions) regions.push_back(&region);
  if (std::ranges::any_of(regions, [](const GameCharacterRegion* region) { return region->rotated; })) return;
  std::vector<Block> blocks;
  std::vector<PackSize> sizes;
  for (const auto* region : regions) {
    blocks.push_back(block_of(atlas, *region));
    sizes.push_back({region->width, region->height});
  }
  PackOptions options;
  options.padding = plan.settings.padding;
  options.extrude = plan.settings.padding >= 2 ? 1 : 0;
  const auto packing = pack_rectangles(sizes, options);
  if (!packing.fitted) return;
  std::vector<std::uint8_t> page(std::size_t(packing.width) * packing.height * 4, 0);
  for (std::size_t i = 0; i < regions.size(); ++i) {
    put_block(page, packing.width, blocks[i], packing.placements[i], options.extrude);
    regions[i]->x = packing.placements[i].x;
    regions[i]->y = packing.placements[i].y;
  }
  atlas.width = packing.width;
  atlas.height = packing.height;
  atlas.rgba8 = std::move(page);
}

}  // namespace

// --- Planner ---------------------------------------------------------------------------

void plan_game_character_drawing_layer(const Document& document, GameCharacterPlan& plan, const Uuid& layer) {
  const auto part = std::ranges::find(plan.parts, layer, &GameCharacterPart::id);
  if (part == plan.parts.end()) return;  // left out
  GameCharacterSequence sequence;
  sequence.part = static_cast<std::size_t>(part - plan.parts.begin());
  if (const auto* children = document.children_of(layer)) sequence.cels = *children;
  // At rest (frame 0 of the document without animation) the layer shows its Show Drawing or
  // its own exposure there.
  if (const auto* group = document.find_group(layer); group && group->drawing_sheet)
    sequence.setup = cel_index(sequence, core::shown_drawing(*group->drawing_sheet, 0));
  plan.sequences.push_back(std::move(sequence));
}

const GameCharacterSequence* game_character_sequence_of(const GameCharacterPlan& plan, std::size_t part) {
  const auto found = std::ranges::find(plan.sequences, part, &GameCharacterSequence::part);
  return found == plan.sequences.end() ? nullptr : &*found;
}

std::string game_character_drawing_track_problem(const Document& document, const GameCharacterPlan& plan,
                                                 const core::AnimationTrack& track) {
  for (const auto& sequence : plan.sequences)
    if (std::ranges::find(sequence.cels, track.owner) != sequence.cels.end())
      return "A cel of " + in_quotes(document.name_of(layer_of(plan, sequence))) + " (" +
             in_quotes(document.name_of(track.owner)) + ") is keyed. A cel's own channels do not play in a game; "
             "remove its keys or exclude the Action.";
  // DRAWKEYS: Show Drawing keys on a planned layer merge into its sequence track
  // (convert_game_character_exposures); game_character_show_drawing_track tells the planner.
  return {};
}

bool game_character_show_drawing_track(const GameCharacterPlan& plan, const core::AnimationTrack& track) {
  if (track.property != core::kDrawingShow) return false;
  return std::ranges::any_of(plan.sequences, [&](const GameCharacterSequence& sequence) {
    return layer_of(plan, sequence) == track.owner;
  });
}

namespace {

// A step key at `frame` (clamped to the Action); consecutive keys of one value make one hold.
void add_step_key(GameCharacterSequenceTrack& track, double frame, double value, double duration) {
  frame = std::clamp(frame, 0.0, duration);
  auto& keys = track.keys;
  if (!keys.empty() && keys.back().frame == frame) {
    keys.back().value = value;
    if (keys.size() >= 2 && keys[keys.size() - 2].value == value) keys.pop_back();
    return;
  }
  if (!keys.empty() && keys.back().value == value) return;
  keys.push_back({frame, value, GameCharacterInterpolation::step});
}

// DRAWKEYS: the Action's enabled Show Drawing track on `layer`, or nullptr.
const core::AnimationTrack* show_drawing_track(const core::AnimationSource& source, const Uuid& layer) {
  for (const auto& track : source.tracks)
    if (track.enabled && track.owner == layer && track.property == core::kDrawingShow) return &track;
  return nullptr;
}

// DRAWKEYS: Show Drawing keys over the exposure track, at every whole Action frame as Vecto
// samples them: a key that picks a drawing shows that cel; Follow Timing (an empty key) shows
// the Action's exposure there, or the rest cel when the Action has no exposures for the layer.
std::string merge_show_drawing_keys(const Document& document, const GameCharacterSequence& sequence,
                                    const Uuid& layer, const core::AnimationSource& source,
                                    const core::AnimationTrack& show, bool exposures,
                                    GameCharacterSequenceTrack& track) {
  const double start = source.range_start;
  const double duration = std::max(0.0, source.range_end - source.range_start);
  const auto timing = std::move(track.keys);
  track.keys.clear();
  const auto under = [&](double frame) {
    if (!exposures) return sequence.setup ? static_cast<double>(*sequence.setup) : -1.0;
    double value = -1;
    for (const auto& key : timing)
      if (key.frame <= frame) value = key.value;
    return value;
  };
  const auto last = static_cast<std::int64_t>(std::floor(duration + 1e-9));
  for (std::int64_t whole = 0; whole <= last; ++whole) {
    const auto frame = static_cast<double>(whole);
    const auto sampled = core::sample_track(show, start + frame);
    const auto* drawing = sampled ? std::get_if<std::string>(&*sampled) : nullptr;
    if (!drawing || drawing->empty()) {
      add_step_key(track, frame, under(frame), duration);
      continue;
    }
    const auto cel = std::ranges::find_if(sequence.cels, [&](const Uuid& id) { return id.text() == *drawing; });
    if (cel == sequence.cels.end())
      return "A Show drawing key on " + in_quotes(document.name_of(layer)) +
             " picks a drawing that is not one of its drawings. Pick one of its drawings in the key, or exclude "
             "the Action.";
    add_step_key(track, frame, static_cast<double>(cel - sequence.cels.begin()), duration);
  }
  return {};
}

}  // namespace

std::string convert_game_character_exposures(const Document& document, GameCharacterPlan& plan,
                                             const core::AnimationSource& source) {
  const double start = source.range_start;
  const double duration = std::max(0.0, source.range_end - source.range_start);
  for (auto& sequence : plan.sequences) {
    const auto& layer = layer_of(plan, sequence);
    const auto* group = document.find_group(layer);
    const auto* sheet = core::animation_source_sheet(source, layer);
    if (!group || !group->drawing_sheet) continue;
    const auto* show = show_drawing_track(source, layer);  // DRAWKEYS
    // Show Drawing at rest overrides every exposure in Vecto, so without keys the layer holds that cel.
    if (!show && (!sheet || !group->drawing_sheet->show.text().empty())) continue;
    GameCharacterSequenceTrack track{source.id, {}};
    if (sheet) {
      core::DrawingSheetIntent timing;
      timing.exposures = sheet->exposures;
      for (std::size_t i = 0; i < timing.exposures.size(); ++i)
        if (timing.exposures[i].tween && core::drawing_tween_live(timing, i))
          return in_quotes(document.name_of(layer)) + " has a shape tween in this Action. Shape tweens between cels "
                 "export in a later version; bake the tween to drawings, remove it, or exclude the Action.";
      // Step keys at exposure starts; nothing (-1) before the first exposure, in gaps and after
      // the last one; consecutive frames of one cel make one hold.
      add_step_key(track, 0, -1, duration);
      for (std::size_t i = 0; i < timing.exposures.size(); ++i) {
        const auto& exposure = timing.exposures[i];
        const double from = exposure.start - start;
        const double to = exposure.end - start;
        if (to <= 0 || from > duration) continue;
        const auto cel = cel_index(sequence, exposure.drawing);
        add_step_key(track, from, cel ? static_cast<double>(*cel) : -1.0, duration);
        const bool touches = i + 1 < timing.exposures.size() && timing.exposures[i + 1].start == exposure.end;
        if (!touches && to <= duration) add_step_key(track, to, -1, duration);
      }
    }
    if (show) {  // DRAWKEYS
      auto refused = merge_show_drawing_keys(document, sequence, layer, source, *show, sheet != nullptr, track);
      if (!refused.empty()) return refused;
      if (std::ranges::find(sequence.keyed_by, source.name) == sequence.keyed_by.end())
        sequence.keyed_by.push_back(source.name);
    }
    std::erase_if(sequence.tracks, [&](const GameCharacterSequenceTrack& held) { return held.action == source.id; });
    sequence.tracks.push_back(std::move(track));
  }
  return {};
}

void finish_game_character_drawing_layers(const Document& document, GameCharacterPlan& plan,
                                          const std::set<std::string>& excluded) {
  for (auto& sequence : plan.sequences) {
    const auto& layer = layer_of(plan, sequence);
    auto* row = row_of(plan, layer.text());
    const auto* group = document.find_group(layer);
    if (!row || !group || !group->drawing_sheet) continue;
    const auto& sheet = *group->drawing_sheet;
    const auto count = sequence.cels.size();
    // One cel that every Action shows, and shown at rest: a plain cutout.
    const bool still = std::ranges::all_of(sequence.tracks, [](const GameCharacterSequenceTrack& track) {
      return std::ranges::all_of(track.keys, [](const GameCharacterKey& key) { return key.value == 0; });
    });
    sequence.sequence = !(count == 1 && sequence.setup == std::size_t{0} && still);
    if (sequence.sequence) {
      row->feature = "Drawing Layer";
      row->reason = "Each of its " + std::to_string(count) + (count == 1 ? " cel is" : " cels is") +
                    " rendered into the atlas at rest (identical pictures are stored once); each Action switches "
                    "between them on its exposures, holds, repeats and blank frames included.";
    } else {
      row->feature = "Cutout";
      row->reason = "Rendered into the atlas at rest; its one cel shows in every Action.";
    }
    if (!sheet.show.text().empty() && sequence.keyed_by.empty())
      row->reason += " Its Show Drawing is set, so it always shows " + in_quotes(document.name_of(sheet.show)) + ".";
    // DRAWKEYS: the Actions whose Show Drawing keys switch its drawing.
    if (!sequence.keyed_by.empty()) {
      std::string names;
      for (const auto& action : sequence.keyed_by) names += (names.empty() ? "" : ", ") + in_quotes(action);
      row->reason += " Show drawing keys in " + names + " switch its drawing on the same frames in the game.";
    }
    if (under_rig_binding(document, layer, plan.root))
      refuse(*row, "A Rig Binding moves this Drawing Layer. Cels under a Rig Binding export in a later version "
                   "(each cel would need its own mesh); move the binding off its artwork or exclude one of them.");
    if (core::drawing_tween_at(sheet, 0))
      refuse(*row, "At rest it shows a shape tween's in-between, which is no cel. Shape tweens export in a later "
                   "version; bake the tween to drawings or move it off frame 0.");

    // Exposures on the layer itself (not in an Action) play no part in the game.
    std::vector<std::string> shown;
    for (const auto& exposure : sheet.exposures)
      if (std::ranges::find(shown, exposure.drawing.text()) == shown.end()) shown.push_back(exposure.drawing.text());
    if (sheet.show.text().empty() && shown.size() > 1) {
      GameCharacterRow value;
      value.id = "exposures:" + layer.text();
      value.source = layer;
      value.name = std::string(document.name_of(layer));
      value.feature = "Timeline exposures";
      value.status = Status::not_in_output;
      value.reason = "Exposures on the Drawing Layer itself are not an Action; outside its Actions the game shows "
                     "the cel of frame 0. Select the Drawing Layer and use Create Clip to make them an Action.";
      value.excluded = excluded.contains(value.id);
      plan.rows.push_back(std::move(value));
    }
  }
}

// --- Atlas -----------------------------------------------------------------------------

GameCharacterCelStage::GameCharacterCelStage(GameCharacterSnapshot& snapshot, GameCharacterPlan& plan)
    : snapshot_(snapshot), plan_(plan), rest_(snapshot.rest.document), parts_(plan.parts.size()),
      rows_(plan.rows.size()) {
  active_ = true;
  auto& document = snapshot_.rest.document;
  for (std::size_t index = 0; index < plan_.sequences.size(); ++index) {
    const auto& sequence = plan_.sequences[index];
    const auto layer = layer_of(plan_, sequence);
    const auto* group = document.find_group(layer);
    if (!group || !group->drawing_sheet) continue;
    // Every cel at once, each at its own place: the layer draws as a plain Group.
    auto plain = *group;
    plain.drawing_sheet.reset();
    if (!document.replace_group(layer, std::move(plain)))
      throw std::runtime_error("The cels of ‘" + std::string(document.name_of(layer)) + "’ cannot be rendered.");
    const auto* layer_row = row_of(plan_, layer.text());
    if (!sequence.sequence || !layer_row) continue;
    staged_.push_back({index, plan_.parts.size(), *layer_row});
    const auto part = plan_.parts[sequence.part];
    for (const auto& cel : sequence.cels) {
      GameCharacterPart temporary;
      temporary.id = cel;
      temporary.name = std::string(document.name_of(cel));
      temporary.node = part.node;
      temporary.blend = part.blend;
      plan_.parts.push_back(std::move(temporary));
      GameCharacterRow row;
      row.id = cel.text();
      row.source = cel;
      row.name = std::string(document.name_of(cel));
      row.feature = "Cel";
      row.status = Status::converted;
      plan_.rows.push_back(std::move(row));
    }
  }
}

GameCharacterCelStage::~GameCharacterCelStage() { restore(); }

void GameCharacterCelStage::restore() noexcept {
  if (!active_) return;
  active_ = false;
  snapshot_.rest.document = std::move(rest_);
  plan_.parts.resize(parts_);
  if (plan_.rows.size() > rows_) plan_.rows.erase(plan_.rows.begin() + std::ptrdiff_t(rows_), plan_.rows.end());
}

void GameCharacterCelStage::finish(GameCharacterAtlas& atlas) {
  std::vector<std::size_t> owner(plan_.parts.size(), SIZE_MAX);  // temporary part -> its layer's part
  for (auto& staged : staged_) {
    const auto& sequence = plan_.sequences[staged.sequence];
    GameCharacterSequenceAtlas pictures;
    pictures.part = sequence.part;
    for (std::size_t cel = 0; cel < sequence.cels.size(); ++cel) {
      const auto next = staged.first_part + cel;
      owner[next] = sequence.part;
      GameCharacterSequenceFrame frame;
      const auto region = std::ranges::find(atlas.regions, next, &GameCharacterRegion::part);
      if (region != atlas.regions.end()) {
        frame.x = region->center_x;
        frame.y = region->center_y;
        for (std::size_t earlier = 0; earlier < pictures.regions.size() && !frame.region; ++earlier)
          if (same_picture(atlas, pictures.regions[earlier], *region)) frame.region = earlier;
        if (frame.region) {
          ++pictures.shared;
        } else {
          frame.region = pictures.regions.size();
          auto kept = *region;
          kept.part = sequence.part;
          pictures.regions.push_back(kept);
        }
      }
      pictures.frames.push_back(frame);
      // A cel's refusal is its layer's.
      const auto cel_row = std::find_if(plan_.rows.begin() + std::ptrdiff_t(rows_), plan_.rows.end(),
                                        [&](const GameCharacterRow& row) { return row.source == sequence.cels[cel]; });
      if (cel_row != plan_.rows.end() && cel_row->status == Status::refused)
        refuse(staged.row, "Its cel " + in_quotes(cel_row->name) + ": " + cel_row->reason);
    }
    atlas.sequences.push_back(std::move(pictures));
  }
  // Draw order: each sequence's slot where its first cel draws; the cels leave.
  std::vector<std::size_t> order;
  for (const auto part : atlas.draw_order) {
    const auto shown = part < parts_ ? part : owner[part];
    if (shown == SIZE_MAX) continue;
    if (part >= parts_ && std::ranges::find(order, shown) != order.end()) continue;
    order.push_back(shown);
  }
  atlas.draw_order = std::move(order);
  const bool shared = std::ranges::any_of(atlas.sequences, [](const auto& pictures) { return pictures.shared > 0; });
  std::erase_if(atlas.regions, [&](const GameCharacterRegion& region) { return region.part >= parts_; });
  // A sequence that drew nothing at all keeps its slot out of the file.
  std::erase_if(atlas.sequences, [&](const GameCharacterSequenceAtlas& pictures) {
    const bool empty = pictures.regions.empty();
    if (empty) std::erase(atlas.draw_order, pictures.part);
    return empty;
  });
  restore();
  for (const auto& staged : staged_)
    if (auto* row = row_of(plan_, staged.row.id)) {
      // The atlas saw no artwork of the layer's own part: its row is the planner's again.
      row->status = staged.row.status;
      row->reason = staged.row.reason;
      const auto part = plan_.sequences[staged.sequence].part;
      const bool drawn = std::ranges::any_of(atlas.sequences, [&](const auto& pictures) { return pictures.part == part; });
      if (!drawn && row->status != Status::refused) {
        row->status = Status::not_in_output;
        row->reason = "None of its cels draws anything.";
      }
    }
  if (shared) repack(atlas, plan_);
}

const GameCharacterSequenceAtlas* game_character_sequence_atlas_of(const GameCharacterAtlas& atlas, std::size_t part) {
  const auto found = std::ranges::find(atlas.sequences, part, &GameCharacterSequenceAtlas::part);
  return found == atlas.sequences.end() ? nullptr : &*found;
}

// --- Conformance -----------------------------------------------------------------------

void apply_game_character_exposures(Document& document, const GameCharacterPlan& plan,
                                    const core::AnimationSource& source) {
  const auto shift = static_cast<std::int32_t>(std::llround(source.range_start));
  const auto end = static_cast<std::int32_t>(std::ceil(std::max(0.0, source.range_end - source.range_start))) + 2;
  for (const auto& sequence : plan.sequences) {
    const auto& layer = layer_of(plan, sequence);
    const auto* group = document.find_group(layer);
    // DRAWKEYS: also under a Show Drawing set at rest, which Follow Timing keys can turn off.
    if (!group || !group->drawing_sheet) continue;
    auto edited = *group;
    auto& exposures = edited.drawing_sheet->exposures;
    exposures.clear();
    if (const auto* sheet = core::animation_source_sheet(source, layer)) {
      for (auto exposure : sheet->exposures) {
        exposure.start -= shift;
        exposure.end -= shift;
        exposures.push_back(std::move(exposure));
      }
    } else if (sequence.setup) {
      exposures.push_back({-1, end, sequence.cels[*sequence.setup], std::nullopt});
    }
    if (!document.replace_group(layer, std::move(edited)))
      throw std::runtime_error("The conformance check cannot play the exposures of ‘" +
                               std::string(document.name_of(layer)) + "’.");
  }
}

std::vector<GameCharacterSequenceRest> measure_game_character_sequences(const Document& rest,
                                                                        const GameCharacterPlan& plan,
                                                                        const GameCharacterAtlas& atlas) {
  std::vector<GameCharacterSequenceRest> result;
  const double scale = core::game_character_page_scale(plan.settings);  // GAME-044: the main Size
  for (const auto& pictures : atlas.sequences) {
    const auto& part = plan.parts[pictures.part];
    const auto& node = plan.nodes[part.node];
    const auto frame = core::compose(world_of(rest, node.id), translation(node.origin));
    GameCharacterSequenceRest measured;
    measured.part = pictures.part;
    for (const auto& cel : pictures.frames) {
      if (!cel.region) {
        measured.frames.emplace_back();
        continue;
      }
      const auto& region = pictures.regions[*cel.region];
      const auto center = core::transform_point(frame, {cel.x, cel.y});
      const double left = center.x - region.width_units / 2 + region.offset_x / scale;
      const double top = center.y - region.height_units / 2 + region.offset_y / scale;
      const double right = left + region.width / scale;
      const double bottom = top + region.height / scale;
      measured.frames.push_back(std::array{Point{left, top}, Point{left, bottom}, Point{right, bottom}, Point{right, top}});
    }
    const auto from_rest = core::inverse(world_of(rest, part.id));
    if (!from_rest) throw std::runtime_error("A Drawing Layer has a scale of zero at rest.");
    measured.from_rest = *from_rest;
    result.push_back(std::move(measured));
  }
  return result;
}

void add_game_character_sequence_slots(const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                       vecto_runtime::tools::Reference& reference) {
  for (const auto part : atlas.draw_order)
    if (game_character_sequence_atlas_of(atlas, part)) reference.sequence_slots.push_back(plan.parts[part].id.text());
}

std::optional<std::array<double, 8>> game_character_sequence_corners(
    const Document& document, const core::EvaluatedScene& scene, const GameCharacterPlan& plan,
    const std::vector<GameCharacterSequenceRest>& rests, std::size_t part, const AffineTransform& character) {
  const auto* sequence = game_character_sequence_of(plan, part);
  const auto rest = std::ranges::find(rests, part, &GameCharacterSequenceRest::part);
  if (!sequence || rest == rests.end()) return std::nullopt;
  const auto& layer = plan.parts[part].id;
  const auto cel = shown_cel(document, scene, layer, *sequence);
  if (!cel || *cel >= rest->frames.size() || !rest->frames[*cel]) return std::nullopt;
  const auto moved = core::compose(character, core::compose(world_of(document, layer), rest->from_rest));
  std::array<double, 8> row{};
  for (std::size_t corner = 0; corner < 4; ++corner) {
    const auto p = core::transform_point(moved, (*rest->frames[*cel])[corner]);
    row[corner * 2] = p.x;
    row[corner * 2 + 1] = p.y;
  }
  return row;
}

void add_game_character_sequence_cels(const Document& document, const core::EvaluatedScene& scene,
                                      const GameCharacterPlan& plan, const GameCharacterAtlas& atlas,
                                      vecto_runtime::tools::ReferencePose& pose) {
  for (const auto part : atlas.draw_order) {
    const auto* pictures = game_character_sequence_atlas_of(atlas, part);
    const auto* sequence = game_character_sequence_of(plan, part);
    if (!pictures || !sequence) continue;
    const auto cel = shown_cel(document, scene, plan.parts[part].id, *sequence);
    // A cel that draws nothing in the atlas is no frame the game shows.
    if (cel && *cel < pictures->frames.size() && pictures->frames[*cel].region)
      pose.cels.emplace_back(static_cast<std::uint32_t>(*cel));
    else
      pose.cels.emplace_back();
  }
}

}  // namespace vecto::application
