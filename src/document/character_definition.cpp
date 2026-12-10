// Character Definitions (vecto/core/character_definition.hpp): storage, validation
// and rest measurements.
#include "vecto/core/character_definition.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/rig_poses.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace vecto::core {
namespace {

std::string folded(std::string_view text) {
  std::string result(text);
  for (auto& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return result;
}

bool valid_name(std::string_view name) {
  return !name.empty() && name.size() <= kMaximumCharacterNameBytes &&
         std::ranges::none_of(name, [](char c) { return static_cast<unsigned char>(c) < 32; });
}

bool descends_from(const Document& document, const Uuid& node, const Uuid& ancestor) {
  for (auto parent = document.parent_of(node); parent; parent = document.parent_of(*parent))
    if (*parent == ancestor) return true;
  return false;
}

std::optional<Point> pivot(const Document& document, const Uuid& node) {
  const auto matrix = document.world_matrix(node);
  if (!matrix) return std::nullopt;
  return transform_point(*matrix, {});
}

// A Bone's tip in world space; none for other parts.
std::optional<Point> bone_tip(const Document& document, const Uuid& node) {
  const auto* bone = bone_of(document, node);
  const auto matrix = bone ? document.world_matrix(node) : std::nullopt;
  if (!matrix) return std::nullopt;
  return transform_point(*matrix, {bone->length, 0});
}

double distance(Point a, Point b) { return std::hypot(b.x - a.x, b.y - a.y); }

constexpr std::string_view kBoneStretch = "bone.stretch";

std::optional<double> number_of(const Document& document, const Uuid& part, std::string_view property) {
  const auto value = animation_base_value(document, part, property);
  const auto* number = value ? std::get_if<double>(&*value) : nullptr;
  return number ? std::optional<double>{*number} : std::nullopt;
}

bool differs(double a, double b) { return rig_pose_value_differs(AnimationValue{a}, AnimationValue{b}); }

std::string pose_problem(const Document& document, const CharacterDefinition& definition) {
  if (definition.retarget_pose.size() > kMaximumCharacterPoseValues)
    return "The retarget pose holds too many values";
  std::unordered_set<std::string> addresses;
  for (const auto& value : definition.retarget_pose) {
    if (!descends_from(document, value.part, definition.owner))
      return "The retarget pose names an object outside the character";
    const auto properties = character_pose_properties(document, value.part);
    if (std::ranges::find(properties, value.property) == properties.end())
      return "The retarget pose holds a property its part does not have";
    if (!std::isfinite(value.value)) return "The retarget pose holds a value that is not a number";
    if (!addresses.insert(value.part.text() + '\n' + value.property).second)
      return "The retarget pose holds one value twice";
  }
  return {};
}

}  // namespace

std::string_view character_size_measure_name(CharacterSizeMeasure measure) noexcept {
  return measure == CharacterSizeMeasure::chain ? "chain" : "rest_height";
}

std::optional<CharacterSizeMeasure> parse_character_size_measure(std::string_view name) noexcept {
  if (name == "rest_height") return CharacterSizeMeasure::rest_height;
  if (name == "chain") return CharacterSizeMeasure::chain;
  return std::nullopt;
}

std::vector<Uuid> character_parts_scope(const Document& document, const Uuid& owner) {
  auto scope = rig_pose_scope(document, owner);
  if (!scope.empty()) scope.erase(scope.begin());  // the owner itself
  return scope;
}

std::string character_definition_problem(const Document& document, const CharacterDefinition& definition) {
  if (!document.contains_node(definition.owner)) return "The character's root object does not exist";
  if (definition.chains.size() > kMaximumCharacterChains) return "A character has at most 256 chains";
  // GAME-045: the character's Game Export settings.
  if (!valid_game_character(definition.game_export))
    return "Output Name may use letters, digits, spaces, '-', '_' and '.'; Atlas Scale is 10% to 800%; "
           "Padding is 0 to 64 pixels";
  const auto in_scope = [&](const Uuid& node) { return descends_from(document, node, definition.owner); };
  if (!definition.root_part.empty() && definition.root_part != definition.owner && !in_scope(definition.root_part))
    return "The Root part must be the character or one of its parts";
  std::unordered_set<Uuid> ids, parts;
  std::unordered_set<std::string> names;
  for (const auto& chain : definition.chains) {
    if (chain.id.empty() || !ids.insert(chain.id).second) return "Every chain needs its own ID";
    if (!valid_name(chain.name)) return "Every chain needs a name of at most 128 characters";
    if (!names.insert(folded(chain.name)).second) return "Two chains are named \"" + chain.name + "\"";
    if (chain.parts.size() > kMaximumCharacterChainParts) return "A chain has at most 64 parts";
    for (std::size_t i = 0; i < chain.parts.size(); ++i) {
      const auto& part = chain.parts[i];
      if (!in_scope(part)) return "\"" + chain.name + "\" names an object outside the character";
      if (!parts.insert(part).second) return "A part belongs to more than one chain";
      if (i && !descends_from(document, part, chain.parts[i - 1]))
        return "Each part of \"" + chain.name + "\" must be inside the part before it";
    }
  }
  if (definition.size == CharacterSizeMeasure::chain &&
      std::ranges::none_of(definition.chains, [&](const CharacterChain& c) { return c.id == definition.size_chain; }))
    return "The size measure names a chain that does not exist";
  return pose_problem(document, definition);
}

std::vector<std::string_view> character_pose_properties(const Document& document, const Uuid& part) {
  std::vector<std::string_view> properties{kTransformPositionX, kTransformPositionY, kTransformRotation,
                                           kTransformScaleX, kTransformScaleY};
  if (bone_of(document, part)) properties.push_back(kBoneStretch);
  return properties;
}

std::optional<double> character_rest_value(const Document& document, const Uuid& part, std::string_view property) {
  if (const auto* bone = bone_of(document, part)) {
    if (property == kTransformPositionX) return bone->rest.position.x;
    if (property == kTransformPositionY) return bone->rest.position.y;
    if (property == kTransformRotation) return bone->rest.rotation;
    if (property == kBoneStretch) return 1.0;
  }
  return number_of(document, part, property);
}

std::vector<CharacterPoseValue> character_pose_from(const Document& document, const Document& shown, const Uuid& owner) {
  std::vector<CharacterPoseValue> pose;
  for (const auto& part : character_parts_scope(document, owner))
    for (const auto property : character_pose_properties(document, part)) {
      const auto rest = character_rest_value(document, part, property);
      const auto value = number_of(shown, part, property);
      if (rest && value && differs(*rest, *value)) pose.push_back({part, std::string(property), *value});
    }
  return pose;
}

std::vector<CharacterPoseValue> character_retarget_values(const Document& document, const CharacterDefinition& definition) {
  std::vector<CharacterPoseValue> values;
  for (const auto& part : character_parts_scope(document, definition.owner))
    for (const auto property : character_pose_properties(document, part)) {
      const auto stored = std::ranges::find_if(definition.retarget_pose, [&](const CharacterPoseValue& value) {
        return value.part == part && value.property == property;
      });
      if (stored != definition.retarget_pose.end()) values.push_back(*stored);
      else if (const auto rest = character_rest_value(document, part, property))
        values.push_back({part, std::string(property), *rest});
    }
  return values;
}

double character_part_length(const Document& document, const CharacterChain& chain, std::size_t part) {
  if (part >= chain.parts.size()) return 0;
  const auto& id = chain.parts[part];
  if (const auto* bone = bone_of(document, id)) return bone->length;
  if (part + 1 >= chain.parts.size()) return 0;
  const auto from = pivot(document, id), to = pivot(document, chain.parts[part + 1]);
  return from && to ? distance(*from, *to) : 0;
}

double character_chain_length(const Document& document, const CharacterChain& chain) {
  double length = 0;
  for (std::size_t i = 0; i < chain.parts.size(); ++i) length += character_part_length(document, chain, i);
  return length;
}

double character_rest_height(const Document& document, const CharacterDefinition& definition) {
  double top = std::numeric_limits<double>::infinity(), bottom = -top;
  const auto add = [&](std::optional<Point> point) {
    if (!point) return;
    top = std::min(top, point->y);
    bottom = std::max(bottom, point->y);
  };
  // Every object of the character, so the height does not depend on which chains exist.
  for (const auto& part : rig_pose_scope(document, definition.owner)) {
    add(pivot(document, part));
    add(bone_tip(document, part));
  }
  return bottom > top ? bottom - top : 0;
}

double character_size(const Document& document, const CharacterDefinition& definition) {
  if (definition.size == CharacterSizeMeasure::rest_height) return character_rest_height(document, definition);
  for (const auto& chain : definition.chains)
    if (chain.id == definition.size_chain) return character_chain_length(document, chain);
  return 0;
}

const std::vector<CharacterDefinition>& CharacterFamily::all() const noexcept { return document_.characters_.values(); }

const CharacterDefinition* CharacterFamily::find(const Uuid& owner) const noexcept {
  const auto& list = all();
  const auto found = std::ranges::find(list, owner, &CharacterDefinition::owner);
  return found == list.end() ? nullptr : &*found;
}

const CharacterDefinition* CharacterFamily::containing(const Uuid& node) const noexcept {
  if (all().empty()) return nullptr;
  for (std::optional<Uuid> at = node; at; at = document_.parent_of(*at))
    if (const auto* definition = find(*at)) return definition;
  return nullptr;
}

bool CharacterFamily::set(CharacterDefinition definition) {
  if (!character_definition_problem(document_, definition).empty()) return false;
  const auto& list = all();
  const auto owner = definition.owner;
  const auto found = std::ranges::find(list, owner, &CharacterDefinition::owner);
  if (found == list.end()) document_.characters_.push_back(std::move(definition));
  else document_.characters_[static_cast<std::size_t>(found - list.begin())] = std::move(definition);
  // Rig setup, never rendered; the owner's row (its figure icon) and inspectors follow the change.
  document_.mark_unrendered_changed({owner});
  return true;
}

bool CharacterFamily::restore(CharacterDefinition definition) {
  const auto exists = [&](const Uuid& id) { return document_.contains_node(id); };
  if (!exists(definition.owner) || find(definition.owner)) return false;
  if (!definition.root_part.empty() && !exists(definition.root_part)) return false;
  for (const auto& chain : definition.chains)
    if (!std::ranges::all_of(chain.parts, exists)) return false;
  if (!std::ranges::all_of(definition.retarget_pose, [&](const CharacterPoseValue& value) { return exists(value.part); }))
    return false;
  document_.characters_.push_back(std::move(definition));
  return true;
}

bool CharacterFamily::set_active_skin(const Uuid& owner, const Uuid& skin) {
  const auto& list = all();
  const auto found = std::ranges::find(list, owner, &CharacterDefinition::owner);
  if (found == list.end()) return false;
  const auto shown = find_game_character_skin(found->game_export.skins, skin) ? skin : Uuid{};
  if (found->game_export.active_skin == shown) return true;
  document_.characters_[static_cast<std::size_t>(found - list.begin())].game_export.active_skin = shown;
  return true;
}

bool CharacterFamily::remove(const Uuid& owner) {
  if (!find(owner)) return false;
  document_.characters_.erase_if([&](const CharacterDefinition& definition) { return definition.owner == owner; });
  document_.mark_unrendered_changed({owner});
  return true;
}

void CharacterFamily::erase_references(const std::function<bool(const Uuid&)>& erased) {
  if (all().empty()) return;
  document_.characters_.erase_if([&](const CharacterDefinition& definition) { return erased(definition.owner); });
  for (std::size_t i = 0; i < all().size(); ++i) {
    const auto& current = all()[i];
    const auto touched = (!current.root_part.empty() && erased(current.root_part)) ||
        std::ranges::any_of(current.chains, [&](const CharacterChain& chain) {
          return std::ranges::any_of(chain.parts, erased);
        }) ||
        std::ranges::any_of(current.retarget_pose, [&](const CharacterPoseValue& value) { return erased(value.part); }) ||
        // GAME-032: a Skin's pair goes with its layer or drawing (undo restores it).
        std::ranges::any_of(current.game_export.skins, [&](const GameCharacterSkin& skin) {
          return std::ranges::any_of(skin.entries, [&](const GameCharacterSkinEntry& entry) {
            return erased(entry.layer) || erased(entry.drawing);
          });
        });
    if (!touched) continue;
    auto& definition = document_.characters_[i];
    if (!definition.root_part.empty() && erased(definition.root_part)) definition.root_part = {};
    for (auto& chain : definition.chains) std::erase_if(chain.parts, erased);
    std::erase_if(definition.retarget_pose, [&](const CharacterPoseValue& value) { return erased(value.part); });
    for (auto& skin : definition.game_export.skins)  // GAME-032
      std::erase_if(skin.entries, [&](const GameCharacterSkinEntry& entry) {
        return erased(entry.layer) || erased(entry.drawing);
      });
  }
}

}  // namespace vecto::core
