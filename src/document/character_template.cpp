// Character templates (vecto/core/character_template.hpp): storage, validation and
// reading a template from a definition.
#include "vecto/core/character_template.hpp"

#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace vecto::core {
namespace {

std::string folded(std::string_view text) {
  std::string result(text);
  for (auto& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return result;
}

bool valid_text(std::string_view text, bool allow_empty) {
  if (text.empty()) return allow_empty;
  return text.size() <= kMaximumCharacterNameBytes &&
         std::ranges::none_of(text, [](char c) { return static_cast<unsigned char>(c) < 32; });
}

std::string joined(const std::vector<std::string>& words) {
  std::string result;
  for (const auto& word : words) {
    if (!result.empty()) result += ' ';
    result += word;
  }
  return result;
}

// What a part's name means, as a template keeps it.
std::string part_word(std::string_view name, const RigSynonyms& synonyms) {
  const auto meaning = rig_name_meaning(name, synonyms);
  if (meaning.group) return meaning.group->word;
  return joined(rig_name_words(name, synonyms).words);
}

// A qualifier word in `name` ("Front Leg"), when the name has no synonym group to carry it.
std::string name_qualifier(std::string_view name, const RigSynonyms& synonyms) {
  const auto meaning = rig_name_meaning(name, synonyms);
  if (!meaning.qualifier.empty()) return meaning.qualifier;
  const auto parsed = rig_name_words(name, synonyms);
  if (!parsed.qualifier.empty()) return parsed.qualifier;
  for (const auto& word : parsed.words)
    for (const auto& qualifier : synonyms.qualifiers)
      if (std::ranges::find(qualifier.synonyms, word) != qualifier.synonyms.end()) return qualifier.word;
  return {};
}

std::optional<Point> pivot(const Document& document, const Uuid& node) {
  const auto matrix = document.world_matrix(node);
  if (!matrix) return std::nullopt;
  return transform_point(*matrix, {});
}

CharacterPlacement placement_of(const Document& document, const CharacterDefinition& definition,
                                const CharacterChain& chain, double height) {
  const auto root = pivot(document, definition.root_part.empty() ? definition.owner : definition.root_part);
  if (!root || chain.parts.empty()) return CharacterPlacement::level;
  double sum = 0;
  std::size_t count = 0;
  const auto add = [&](std::optional<Point> point) {
    if (!point) return;
    sum += point->y;
    ++count;
  };
  for (const auto& part : chain.parts) add(pivot(document, part));
  // A Bone chain also reaches its last Bone's tip (a leg ends at the foot's tip).
  if (const auto* bone = bone_of(document, chain.parts.back())) {
    if (const auto matrix = document.world_matrix(chain.parts.back()))
      add(transform_point(*matrix, {bone->length, 0}));
  }
  if (!count) return CharacterPlacement::level;
  const double offset = sum / static_cast<double>(count) - root->y;
  const double margin = std::max(1.0, height * 0.1);
  if (offset < -margin) return CharacterPlacement::above;  // canvas Y grows downward
  if (offset > margin) return CharacterPlacement::below;
  return CharacterPlacement::level;
}

RigSide side_of(const Document& document, const CharacterChain& chain, const RigSynonyms& synonyms) {
  int left = 0, right = 0;
  for (const auto& part : chain.parts) {
    const auto side = rig_name_meaning(document.name_of(part), synonyms).side;
    if (side == RigSide::left) ++left;
    if (side == RigSide::right) ++right;
  }
  if (left > right) return RigSide::left;
  if (right > left) return RigSide::right;
  return rig_name_words(chain.name, synonyms).side;
}

}  // namespace

std::string_view character_placement_name(CharacterPlacement placement) noexcept {
  switch (placement) {
    case CharacterPlacement::level: return "level";
    case CharacterPlacement::above: return "above";
    case CharacterPlacement::below: return "below";
  }
  return "level";
}

std::optional<CharacterPlacement> parse_character_placement(std::string_view name) noexcept {
  if (name == "level") return CharacterPlacement::level;
  if (name == "above") return CharacterPlacement::above;
  if (name == "below") return CharacterPlacement::below;
  return std::nullopt;
}

std::string character_template_problem(const CharacterTemplate& pattern) {
  if (!valid_text(pattern.name, false)) return "A template needs a name of at most 128 characters";
  if (pattern.chains.size() > kMaximumCharacterChains) return "A template has at most 256 chains";
  std::unordered_set<std::string> names;
  for (const auto& chain : pattern.chains) {
    if (!valid_text(chain.name, false)) return "Every chain needs a name of at most 128 characters";
    if (!names.insert(folded(chain.name)).second) return "Two chains are named \"" + chain.name + "\"";
    if (chain.part_words.size() > kMaximumCharacterChainParts) return "A chain has at most 64 parts";
    if (!std::ranges::all_of(chain.part_words, [](const std::string& word) { return valid_text(word, true); }))
      return "A part's words are too long";
    if (!valid_text(chain.qualifier, true)) return "A chain's qualifier is too long";
  }
  if (pattern.size == CharacterSizeMeasure::chain && pattern.size_chain >= pattern.chains.size())
    return "The size chain is not one of the template's chains";
  return {};
}

CharacterTemplate character_template_from(const Document& document, const CharacterDefinition& definition,
                                          std::string name, const RigSynonyms& synonyms) {
  CharacterTemplate result;
  result.id = make_uuid_v7();
  result.name = std::move(name);
  const double height = character_rest_height(document, definition);
  for (const auto& chain : definition.chains) {
    CharacterTemplateChain entry;
    entry.name = chain.name;
    entry.contact = chain.contact;
    for (const auto& part : chain.parts) {
      entry.part_words.push_back(part_word(document.name_of(part), synonyms));
      if (entry.qualifier.empty()) entry.qualifier = rig_name_meaning(document.name_of(part), synonyms).qualifier;
    }
    if (entry.qualifier.empty()) entry.qualifier = name_qualifier(chain.name, synonyms);
    entry.side = side_of(document, chain, synonyms);
    entry.placement = placement_of(document, definition, chain, height);
    result.chains.push_back(std::move(entry));
  }
  if (definition.size == CharacterSizeMeasure::chain) {
    const auto found = std::ranges::find(definition.chains, definition.size_chain, &CharacterChain::id);
    if (found != definition.chains.end()) {
      result.size = CharacterSizeMeasure::chain;
      result.size_chain = static_cast<std::size_t>(found - definition.chains.begin());
    }
  }
  return result;
}

const std::vector<CharacterTemplate>& CharacterTemplateFamily::all() const noexcept {
  return document_.character_templates_.values();
}

const CharacterTemplate* CharacterTemplateFamily::find(const Uuid& id) const noexcept {
  const auto& list = all();
  const auto found = std::ranges::find(list, id, &CharacterTemplate::id);
  return found == list.end() ? nullptr : &*found;
}

const CharacterTemplate* CharacterTemplateFamily::find_named(std::string_view name) const noexcept {
  const auto key = folded(name);
  for (const auto& pattern : all())
    if (folded(pattern.name) == key) return &pattern;
  return nullptr;
}

std::string CharacterTemplateFamily::unique_name(std::string_view base) const {
  std::string name(base.empty() ? std::string_view("Character") : base);
  if (!find_named(name)) return name;
  for (int count = 2;; ++count) {
    auto candidate = name + " " + std::to_string(count);
    if (!find_named(candidate)) return candidate;
  }
}

bool CharacterTemplateFamily::set(CharacterTemplate pattern) {
  if (pattern.id.empty() || !character_template_problem(pattern).empty()) return false;
  if (const auto* named = find_named(pattern.name); named && named->id != pattern.id) return false;
  const auto& list = all();
  const auto found = std::ranges::find(list, pattern.id, &CharacterTemplate::id);
  if (found == list.end()) {
    if (list.size() >= kMaximumCharacterTemplates) return false;
    document_.character_templates_.push_back(std::move(pattern));
  } else {
    document_.character_templates_[static_cast<std::size_t>(found - list.begin())] = std::move(pattern);
  }
  // Rig setup, never rendered; the Character section follows the change.
  document_.mark_unrendered_changed({});
  return true;
}

bool CharacterTemplateFamily::restore(CharacterTemplate pattern) {
  if (pattern.id.empty() || find(pattern.id) || find_named(pattern.name) || all().size() >= kMaximumCharacterTemplates ||
      !character_template_problem(pattern).empty())
    return false;
  document_.character_templates_.push_back(std::move(pattern));
  return true;
}

bool CharacterTemplateFamily::remove(const Uuid& id) {
  if (!find(id)) return false;
  document_.character_templates_.erase_if([&](const CharacterTemplate& pattern) { return pattern.id == id; });
  document_.mark_unrendered_changed({});
  return true;
}

}  // namespace vecto::core
