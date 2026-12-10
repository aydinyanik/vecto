// Retarget Maps (vecto/core/retarget_map.hpp): validation, reports, suggestions, Mirror and
// Make Reverse Map. Playback through a map lives in retarget_playback.cpp.
#include "vecto/core/retarget_map.hpp"

#include "retarget_map_internal.hpp"

#include "vecto/core/animation_clips.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_mirror.hpp"
#include "vecto/core/rig_name_words.hpp"
#include "vecto/core/rig_symmetry.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace vecto::core {
namespace {

bool listed(const std::vector<Uuid>& ids, const Uuid& id) {
  return std::ranges::find(ids, id) != ids.end();
}

void add_once(std::vector<Uuid>& ids, const Uuid& id) {
  if (!listed(ids, id)) ids.push_back(id);
}

std::string object_name(const Document& document, const Uuid& id) {
  if (const auto* node = document.object_of(id); node && !node->name.empty()) return node->name;
  return "an unnamed part";
}

std::string chain_name(const CharacterChain& chain) {
  return chain.name.empty() ? std::string("an unnamed chain") : chain.name;
}

// The property a source channel names, without the object.
bool pose_channel(std::string_view property) {
  return property.starts_with("transform.") || property == retarget_detail::kBoneStretch;
}

// What a chain name means for pairing: the synonym group (or its own words), its qualifier,
// side and index.
struct ChainMeaning final {
  std::string key;
  RigSide side{RigSide::none};
  std::optional<int> index;
};

ChainMeaning chain_meaning(std::string_view name, const RigSynonyms& synonyms) {
  ChainMeaning meaning;
  const auto named = rig_name_meaning(name, synonyms);
  if (named.group) {
    meaning.key = named.group->chain.empty() ? named.group->word : named.group->chain;
    meaning.key += '\n' + named.qualifier;
    meaning.side = named.side;
    meaning.index = named.index;
    return meaning;
  }
  const auto words = rig_name_words(name, synonyms);
  for (const auto& word : words.words) meaning.key += word + ' ';
  meaning.key += '\n' + words.qualifier;
  meaning.side = words.side;
  meaning.index = words.index;
  return meaning;
}

RigSide opposite(RigSide side) {
  if (side == RigSide::left) return RigSide::right;
  if (side == RigSide::right) return RigSide::left;
  return RigSide::none;
}

// The chain on the other side of `chain`: the chain holding the symmetry partner of its first
// part, otherwise the chain whose name means the same on the other side.
const CharacterChain* mirrored_chain(const Document& document, const CharacterDefinition& definition,
                                     const CharacterChain& chain, const RigSynonyms& synonyms) {
  if (!chain.parts.empty())
    if (const auto partner = document.rig_symmetry.partner_of(chain.parts.front()))
      for (const auto& other : definition.chains)
        if (other.id != chain.id && listed(other.parts, *partner)) return &other;
  const auto meaning = chain_meaning(chain.name, synonyms);
  if (meaning.side == RigSide::none) return nullptr;
  for (const auto& other : definition.chains) {
    if (other.id == chain.id) continue;
    const auto candidate = chain_meaning(other.name, synonyms);
    if (candidate.key == meaning.key && candidate.side == opposite(meaning.side) && candidate.index == meaning.index)
      return &other;
  }
  return nullptr;
}

}  // namespace

namespace retarget_detail {

const CharacterChain* chain_in(const CharacterDefinition& definition, const Uuid& id) noexcept {
  const auto found = std::ranges::find(definition.chains, id, &CharacterChain::id);
  return found == definition.chains.end() ? nullptr : &*found;
}

Uuid root_part(const CharacterDefinition& definition) noexcept {
  return definition.root_part.empty() ? definition.owner : definition.root_part;
}

std::vector<Uuid> character_objects(const Document& document, const Uuid& owner) {
  auto objects = character_parts_scope(document, owner);
  objects.insert(objects.begin(), owner);
  return objects;
}

std::vector<CharacterIkChain> character_ik_chains(const Document& document, const std::vector<Uuid>& objects) {
  std::vector<CharacterIkChain> chains;
  for (const auto& owner : objects) {
    const auto* constraints = document.object_constraints.find(owner);
    if (!constraints) continue;
    for (const auto& tag : constraints->tags) {
      if (tag.kind != ObjectConstraintKind::ik_chain) continue;
      chains.push_back({owner, tag.id, constraint_chain_bones(document, owner, tag), tag.ik.end_target,
                        tag.ik.bend_target, tag.enabled});
    }
  }
  return chains;
}

std::vector<double> artboard_part_lengths(const Document& document, const CharacterChain& chain) {
  std::vector<double> lengths;
  lengths.reserve(chain.parts.size());
  for (std::size_t i = 0; i < chain.parts.size(); ++i) {
    const auto& part = chain.parts[i];
    const auto world = document.world_matrix(part);
    double length = 0.0;
    if (world) {
      const Point base = transform_point(*world, {});
      if (const auto* bone = bone_of(document, part)) {
        const Point tip = transform_point(*world, {bone->length, 0.0});
        length = std::hypot(tip.x - base.x, tip.y - base.y);
      } else if (i + 1 < chain.parts.size()) {
        if (const auto next = document.world_matrix(chain.parts[i + 1])) {
          const Point to = transform_point(*next, {});
          length = std::hypot(to.x - base.x, to.y - base.y);
        }
      }
    }
    lengths.push_back(std::isfinite(length) ? length : 0.0);
  }
  return lengths;
}

std::vector<double> chain_fractions(const std::vector<double>& lengths) {
  std::vector<double> fractions(lengths.size() + 1, 0.0);
  double total = 0.0;
  for (const double length : lengths) total += length;
  for (std::size_t i = 0; i < lengths.size(); ++i) {
    // A chain without length spreads its parts evenly.
    const double step = total > 1e-9 ? lengths[i] / total : 1.0 / static_cast<double>(lengths.size());
    fractions[i + 1] = fractions[i] + step;
  }
  if (!lengths.empty()) fractions.back() = 1.0;
  return fractions;
}

std::optional<ChainSpan> ik_span(const CharacterChain& chain, const std::vector<double>& starts,
                                 const CharacterIkChain& ik) {
  if (ik.bones.empty() || starts.size() != chain.parts.size() + 1) return std::nullopt;
  const auto first = std::ranges::find(chain.parts, ik.bones.front());
  const auto last = std::ranges::find(chain.parts, ik.bones.back());
  if (first == chain.parts.end() || last == chain.parts.end() || last < first) return std::nullopt;
  if (std::ranges::any_of(ik.bones, [&](const Uuid& bone) { return !listed(chain.parts, bone); })) return std::nullopt;
  const auto from = static_cast<std::size_t>(first - chain.parts.begin());
  const auto to = static_cast<std::size_t>(last - chain.parts.begin()) + 1;
  return ChainSpan{starts[from], starts[to]};
}

std::optional<ChainSpan> own_ik_span(const CharacterChain& chain, const std::vector<double>& starts,
                                     const std::vector<CharacterIkChain>& chains) {
  for (const auto& ik : chains)
    if (ik.enabled)
      if (auto span = ik_span(chain, starts, ik)) return span;
  return std::nullopt;
}

double measured_chain_ratio(const Document& document, const CharacterChain& source, const CharacterChain& target) {
  double from = 0.0;
  double to = 0.0;
  for (const double length : artboard_part_lengths(document, source)) from += length;
  for (const double length : artboard_part_lengths(document, target)) to += length;
  if (!(from > 1e-9) || !(to > 1e-9) || !std::isfinite(from) || !std::isfinite(to)) return 0.0;
  return to / from;
}

}  // namespace retarget_detail

std::string_view retarget_transfer_name(RetargetTransfer transfer) noexcept {
  switch (transfer) {
    case RetargetTransfer::ik: return "ik";
    case RetargetTransfer::off: return "off";
    case RetargetTransfer::rotation: break;
  }
  return "rotation";
}

std::optional<RetargetTransfer> parse_retarget_transfer(std::string_view text) noexcept {
  if (text == "rotation") return RetargetTransfer::rotation;
  if (text == "ik") return RetargetTransfer::ik;
  if (text == "off") return RetargetTransfer::off;
  return std::nullopt;
}

std::string_view retarget_translation_name(RetargetTranslation translation) noexcept {
  switch (translation) {
    case RetargetTranslation::none: return "none";
    case RetargetTranslation::absolute: return "absolute";
    case RetargetTranslation::scaled: break;
  }
  return "scaled";
}

std::optional<RetargetTranslation> parse_retarget_translation(std::string_view text) noexcept {
  if (text == "none") return RetargetTranslation::none;
  if (text == "scaled") return RetargetTranslation::scaled;
  if (text == "absolute") return RetargetTranslation::absolute;
  return std::nullopt;
}

std::string_view root_motion_name(RootMotion motion) noexcept {
  switch (motion) {
    case RootMotion::absolute: return "absolute";
    case RootMotion::in_place: return "in_place";
    case RootMotion::relative: return "relative";
  }
  return "relative";
}

std::optional<RootMotion> parse_root_motion(std::string_view text) noexcept {
  if (text == "absolute") return RootMotion::absolute;
  if (text == "in_place") return RootMotion::in_place;
  if (text == "relative") return RootMotion::relative;
  return std::nullopt;
}

std::string_view retarget_facing_name(RetargetFacing facing) noexcept {
  return facing == RetargetFacing::opposite ? "opposite" : "same";
}

std::optional<RetargetFacing> parse_retarget_facing(std::string_view text) noexcept {
  if (text == "same") return RetargetFacing::same;
  if (text == "opposite") return RetargetFacing::opposite;
  return std::nullopt;
}

std::string_view retarget_item_kind_name(RetargetItemKind kind) noexcept {
  switch (kind) {
    case RetargetItemKind::chain: return "chain";
    case RetargetItemKind::part: return "part";
    case RetargetItemKind::later: return "later";
  }
  return "part";
}

const RetargetMap* find_retarget_map(const Document& document, const Uuid& id) noexcept {
  const auto& maps = document.retarget_maps();
  const auto found = std::ranges::find(maps, id, &RetargetMap::id);
  return found == maps.end() ? nullptr : &*found;
}

const RetargetMap* find_retarget_map(const Document& document, const Uuid& source, const Uuid& target) noexcept {
  for (const auto& map : document.retarget_maps())
    if (map.source == source && map.target == target) return &map;
  return nullptr;
}

std::string retarget_map_problem(const Document& document, const RetargetMap& map) {
  if (map.id.empty()) return "The map has no ID";
  const auto* source = document.characters.find(map.source);
  const auto* target = document.characters.find(map.target);
  if (!source) return "The source character has no Character Definition";
  if (!target) return "The target character has no Character Definition";
  if (map.source == map.target) return "A map joins two different characters";
  if (map.size_ratio && (!std::isfinite(*map.size_ratio) || *map.size_ratio <= 0.0))
    return "The size ratio must be a number above 0";
  std::unordered_set<Uuid> sources;
  std::unordered_set<Uuid> targets;
  for (const auto& pair : map.pairs) {
    if (!retarget_detail::chain_in(*source, pair.source_chain)) return "A pair names a chain the source does not have";
    if (!retarget_detail::chain_in(*target, pair.target_chain)) return "A pair names a chain the target does not have";
    if (!sources.insert(pair.source_chain).second) return "A source chain is paired twice";
    if (!targets.insert(pair.target_chain).second) return "A target chain is paired twice";
    if (pair.ratio && (!std::isfinite(*pair.ratio) || *pair.ratio <= 0.0))
      return "A pair's ratio must be a number above 0";
  }
  if (map.skipped.size() > kMaximumCharacterChains * kMaximumCharacterChainParts)
    return "The map skips too many items";
  return {};
}

double retarget_measured_size_ratio(const Document& document, const CharacterDefinition& source,
                                    const CharacterDefinition& target) {
  // A chain's length is in its parts' own units; a scaled character group makes it longer on the
  // artboard, so it is measured there (rest height already is).
  const auto artboard_size = [&](const CharacterDefinition& definition) {
    const double size = character_size(document, definition);
    if (definition.size != CharacterSizeMeasure::chain) return size;
    const auto* chain = retarget_detail::chain_in(definition, definition.size_chain);
    if (!chain || chain->parts.empty()) return size;
    const auto parent = document.parent_of(chain->parts.front());
    const auto world = parent ? document.world_matrix(*parent) : std::nullopt;
    return world ? size * std::sqrt(std::abs(world->a * world->d - world->b * world->c)) : size;
  };
  double from = 0.0;
  double to = 0.0;
  if (source.size == target.size) {
    from = artboard_size(source);
    to = artboard_size(target);
  } else {
    // Different measures compare nothing alike, so both use rest height.
    from = character_rest_height(document, source);
    to = character_rest_height(document, target);
  }
  if (!(from > 1e-9) || !(to > 1e-9) || !std::isfinite(from) || !std::isfinite(to)) return 0.0;
  return to / from;
}

double retarget_size_ratio(const Document& document, const RetargetMap& map) {
  if (map.size_ratio) return *map.size_ratio;
  const auto* source = document.characters.find(map.source);
  const auto* target = document.characters.find(map.target);
  if (!source || !target) return 0.0;
  return retarget_measured_size_ratio(document, *source, *target);
}

RetargetMapReport retarget_map_report(const Document& document, const RetargetMap& map,
                                      const AnimationSource* source) {
  RetargetMapReport report;
  report.problem = retarget_map_problem(document, map);
  if (!report.problem.empty()) {
    report.refusal = report.problem;
    return report;
  }
  const auto& from = *document.characters.find(map.source);
  const auto& to = *document.characters.find(map.target);
  report.source_root = retarget_detail::root_part(from);
  report.target_root = retarget_detail::root_part(to);
  report.measured_size_ratio = retarget_measured_size_ratio(document, from, to);
  report.size_ratio = retarget_size_ratio(document, map);
  const auto skipped = [&](const Uuid& id) { return listed(map.skipped, id); };

  const auto target_objects = retarget_detail::character_objects(document, map.target);
  const auto target_ik = retarget_detail::character_ik_chains(document, target_objects);
  const auto source_ik = retarget_detail::character_ik_chains(document, retarget_detail::character_objects(document, map.source));
  std::unordered_set<Uuid> covered;  // source parts whose motion the map accounts for
  covered.insert(report.source_root);
  for (const auto& pair : map.pairs) {
    const auto& source_chain = *retarget_detail::chain_in(from, pair.source_chain);
    const auto& target_chain = *retarget_detail::chain_in(to, pair.target_chain);
    RetargetPairReport row;
    row.pair = pair;
    row.measured_ratio = retarget_detail::measured_chain_ratio(document, source_chain, target_chain);
    row.ratio = pair.ratio ? *pair.ratio : row.measured_ratio;
    row.by_fraction = source_chain.parts.size() != target_chain.parts.size();
    if (!row.by_fraction) {
      for (std::size_t i = 0; i < source_chain.parts.size(); ++i)
        row.parts.push_back({source_chain.parts[i], target_chain.parts[i]});
    } else if (!source_chain.parts.empty()) {
      // Each target part with the source part at its middle, by fraction of the chain's length.
      const auto from_at = retarget_detail::chain_fractions(retarget_detail::artboard_part_lengths(document, source_chain));
      const auto to_at = retarget_detail::chain_fractions(retarget_detail::artboard_part_lengths(document, target_chain));
      for (std::size_t i = 0; i < target_chain.parts.size(); ++i) {
        const double middle = (to_at[i] + to_at[i + 1]) / 2.0;
        std::size_t at = 0;
        while (at + 1 < source_chain.parts.size() && from_at[at + 1] <= middle) ++at;
        row.parts.push_back({source_chain.parts[at], target_chain.parts[i]});
      }
    }
    for (const auto& part : source_chain.parts) covered.insert(part);
    const auto touches = [&](const retarget_detail::CharacterIkChain& chain) {
      return std::ranges::any_of(chain.bones, [&](const Uuid& bone) { return listed(target_chain.parts, bone); });
    };
    if (pair.transfer != RetargetTransfer::off)
      for (const auto& chain : target_ik)
        if (touches(chain)) add_once(row.held_ik_tags, chain.tag);
    if (pair.transfer == RetargetTransfer::ik) {
      for (const auto& chain : target_ik) {
        if (!touches(chain) || !chain.enabled) continue;
        if (!std::ranges::all_of(chain.bones, [&](const Uuid& bone) { return listed(target_chain.parts, bone); })) {
          row.problem = chain_name(target_chain) + "'s IK Chain reaches outside the chain, so IK cannot carry over.";
          break;
        }
        add_once(row.driven_ik_tags, chain.tag);
      }
      if (row.problem.empty() && row.driven_ik_tags.empty())
        row.problem = chain_name(target_chain) + " has no IK Chain that is on, so IK cannot carry over. "
                      "Use Rotation, or add an IK Chain to it.";
      // The lengths IK compares: the target IK Chain's stretch of its chain, and the source
      // chain's own IK Chain (end to end) or else the same fractions of the source chain.
      if (row.problem.empty()) {
        const auto source_lengths = retarget_detail::artboard_part_lengths(document, source_chain);
        const auto target_lengths = retarget_detail::artboard_part_lengths(document, target_chain);
        const auto source_starts = retarget_detail::chain_fractions(source_lengths);
        const auto target_starts = retarget_detail::chain_fractions(target_lengths);
        const auto driven = std::ranges::find(target_ik, row.driven_ik_tags.front(), &retarget_detail::CharacterIkChain::tag);
        const auto target_span = retarget_detail::ik_span(target_chain, target_starts, *driven);
        const auto source_span = row.driven_ik_tags.size() == 1
                                     ? retarget_detail::own_ik_span(source_chain, source_starts, source_ik)
                                     : std::nullopt;
        const auto span_of = target_span.value_or(retarget_detail::ChainSpan{});
        const auto from_span = source_span.value_or(span_of);
        double source_total = 0.0;
        double target_total = 0.0;
        for (const double length : source_lengths) source_total += length;
        for (const double length : target_lengths) target_total += length;
        const double source_length = (from_span.to - from_span.from) * source_total;
        const double target_length = (span_of.to - span_of.from) * target_total;
        row.measured_ratio = source_length > 1e-9 && target_length > 1e-9 ? target_length / source_length : 0.0;
        row.ratio = pair.ratio ? *pair.ratio : row.measured_ratio;
      }
      if (row.problem.empty() && !(row.ratio > 0.0))
        row.problem = "The length of " + chain_name(source_chain) + " or " + chain_name(target_chain) +
                      " cannot be measured; type a Ratio.";
    }
    report.pairs.push_back(std::move(row));
  }
  for (const auto& chain : to.chains)
    if (std::ranges::none_of(map.pairs, [&](const auto& pair) { return pair.target_chain == chain.id; }))
      report.target_only_chains.push_back(chain.id);

  // Source chains no pair names; with a source, only those it moves.
  const auto source_objects = retarget_detail::character_objects(document, map.source);
  std::unordered_set<Uuid> moved;
  std::unordered_set<Uuid> later_channels;
  bool later_drawings = false;
  if (source) {
    for (const auto& track : source->tracks)
      if (!track.keys.empty() && pose_channel(track.property)) moved.insert(track.owner);
    // An IK chain moves its Bones whatever is keyed on them.
    for (const auto& chain : source_ik)
      for (const auto& bone : chain.bones) moved.insert(bone);
  }
  const auto paired_source = [&](const Uuid& chain) {
    return std::ranges::any_of(map.pairs, [&](const auto& pair) { return pair.source_chain == chain; });
  };
  for (const auto& chain : from.chains) {
    if (paired_source(chain.id)) continue;
    const bool moves = !source || std::ranges::any_of(chain.parts, [&](const Uuid& part) { return moved.contains(part); });
    if (!moves) continue;
    for (const auto& part : chain.parts) covered.insert(part);
    report.unpaired.push_back({RetargetItemKind::chain, chain.id, chain_name(chain), skipped(chain.id)});
  }
  if (source) {
    // IK targets and controls of chains the map covers are read through the solved pose.
    std::unordered_set<Uuid> consumed_tags;
    for (const auto& chain : source_ik) {
      const bool used = std::ranges::any_of(chain.bones, [&](const Uuid& bone) { return covered.contains(bone); });
      if (!used) continue;
      consumed_tags.insert(chain.tag);
      covered.insert(chain.end_target);
      if (!chain.bend_target.empty()) covered.insert(chain.bend_target);
    }
    std::unordered_set<Uuid> outside;
    std::unordered_set<Uuid> listed_parts;
    for (const auto& track : source->tracks) {
      if (track.keys.empty()) continue;
      if (!listed(source_objects, track.owner)) {
        outside.insert(track.owner);
        continue;
      }
      if (pose_channel(track.property)) {
        if (covered.contains(track.owner) || !listed_parts.insert(track.owner).second) continue;
        report.unpaired.push_back({RetargetItemKind::part, track.owner, object_name(document, track.owner),
                                   skipped(track.owner)});
        continue;
      }
      if (const auto tag = constraint_tag_of_address(track.property); tag && consumed_tags.contains(*tag)) continue;
      later_channels.insert(track.owner);
    }
    later_drawings = std::ranges::any_of(source->sheets, [](const auto& sheet) { return !sheet.exposures.empty(); });
    if (!outside.empty())
      report.refusal = "This clip moves " + object_name(document, *outside.begin()) + ", which is not part of " +
                       object_name(document, map.source) + ".";
    if (!source->references.empty() && report.refusal.empty())
      report.refusal = "This source holds offsets from a layer; retargeting needs a source of whole values.";
  }
  if (!later_channels.empty())
    report.unpaired.push_back({RetargetItemKind::later, {}, std::to_string(later_channels.size()) +
                               (later_channels.size() == 1 ? " object's controls" : " objects' controls"),
                               map.skip_later});
  if (later_drawings)
    report.unpaired.push_back({RetargetItemKind::later, {}, "Drawing swaps", map.skip_later});

  if (report.refusal.empty() && !(report.size_ratio > 0.0))
    report.refusal = "The characters' sizes cannot be measured. Set a Size Ratio.";
  if (report.refusal.empty())
    for (const auto& row : report.pairs)
      if (!row.problem.empty()) {
        report.refusal = row.problem;
        break;
      }
  if (report.refusal.empty())
    for (const auto& item : report.unpaired)
      if (!item.skipped) {
        report.refusal = item.kind == RetargetItemKind::later
                             ? item.name + " arrive in a later version. Skip them to apply the clip."
                             : item.name + " is unpaired. Pair it or mark it Skip.";
        break;
      }
  return report;
}

std::vector<RetargetChainPair> suggest_retarget_pairs(const Document& document, const RetargetMap& existing,
                                                      const RigSynonyms& synonyms) {
  std::vector<RetargetChainPair> suggestions;
  const auto* from = document.characters.find(existing.source);
  const auto* to = document.characters.find(existing.target);
  if (!from || !to) return suggestions;
  std::unordered_set<Uuid> used_sources;
  std::unordered_set<Uuid> used_targets;
  for (const auto& pair : existing.pairs) {
    used_sources.insert(pair.source_chain);
    used_targets.insert(pair.target_chain);
  }
  const auto take = [&](const CharacterChain& source, const CharacterChain& target) {
    used_sources.insert(source.id);
    used_targets.insert(target.id);
    RetargetChainPair pair;
    pair.source_chain = source.id;
    pair.target_chain = target.id;
    suggestions.push_back(std::move(pair));
  };
  // Pass 1: the same meaning, side and index.
  for (const auto& target : to->chains) {
    if (used_targets.contains(target.id)) continue;
    const auto wanted = chain_meaning(target.name, synonyms);
    for (const auto& source : from->chains) {
      if (used_sources.contains(source.id)) continue;
      const auto meaning = chain_meaning(source.name, synonyms);
      if (meaning.key == wanted.key && meaning.side == wanted.side && meaning.index == wanted.index) {
        take(source, target);
        break;
      }
    }
  }
  // Pass 2: chain order among chains of the same side and part count.
  for (const auto& target : to->chains) {
    if (used_targets.contains(target.id)) continue;
    const auto side = chain_meaning(target.name, synonyms).side;
    for (const auto& source : from->chains) {
      if (used_sources.contains(source.id)) continue;
      if (chain_meaning(source.name, synonyms).side != side || source.parts.size() != target.parts.size()) continue;
      take(source, target);
      break;
    }
  }
  return suggestions;
}

RetargetMap mirror_retarget_pairs(const Document& document, const RetargetMap& map, const RigSynonyms& synonyms) {
  auto mirrored = map;
  const auto* from = document.characters.find(map.source);
  const auto* to = document.characters.find(map.target);
  if (!from || !to) return mirrored;
  for (const auto& pair : map.pairs) {
    const auto* source = retarget_detail::chain_in(*from, pair.source_chain);
    const auto* target = retarget_detail::chain_in(*to, pair.target_chain);
    if (!source || !target) continue;
    const auto* source_partner = mirrored_chain(document, *from, *source, synonyms);
    const auto* target_partner = mirrored_chain(document, *to, *target, synonyms);
    if (!source_partner || !target_partner) continue;
    const bool taken = std::ranges::any_of(mirrored.pairs, [&](const RetargetChainPair& other) {
      return other.source_chain == source_partner->id || other.target_chain == target_partner->id;
    });
    if (taken) continue;
    auto partner = pair;
    partner.source_chain = source_partner->id;
    partner.target_chain = target_partner->id;
    mirrored.pairs.push_back(std::move(partner));
  }
  return mirrored;
}

RetargetMap reverse_retarget_map(const RetargetMap& map) {
  RetargetMap reverse;
  reverse.id = make_uuid_v7();
  reverse.source = map.target;
  reverse.target = map.source;
  for (auto pair : map.pairs) {
    std::swap(pair.source_chain, pair.target_chain);
    if (pair.ratio && *pair.ratio > 0.0) pair.ratio = 1.0 / *pair.ratio;
    reverse.pairs.push_back(std::move(pair));
  }
  reverse.root_motion = map.root_motion;
  reverse.facing = map.facing;
  if (map.size_ratio && *map.size_ratio > 0.0) reverse.size_ratio = 1.0 / *map.size_ratio;
  return reverse;
}

std::vector<Uuid> retarget_clip_targets(const Document& document, const RetargetMap& map) {
  return retarget_detail::character_objects(document, map.target);
}

}  // namespace vecto::core
