// A starting definition from a character template (character_template_suggestion,
// vecto/core/character_template.hpp): Suggest Chains finds the runs, the template names them.
#include "vecto/core/character_template.hpp"

#include "vecto/core/document.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace vecto::core {
namespace {

// The kind of chain a template chain describes ("leg", "arm"): what most of its parts
// mean, else what its name means, else the last word of its name.
std::string chain_kind(const CharacterTemplateChain& chain, const RigSynonyms& synonyms) {
  std::map<std::string, int> votes;
  for (const auto& word : chain.part_words)
    if (const auto meaning = rig_name_meaning(word, synonyms); meaning.group && !meaning.group->chain.empty())
      ++votes[meaning.group->chain];
  if (!votes.empty())
    return std::ranges::max_element(votes, {}, [](const auto& vote) { return vote.second; })->first;
  if (const auto meaning = rig_name_meaning(chain.name, synonyms); meaning.group) return meaning.group->chain;
  const auto words = rig_name_words(chain.name, synonyms).words;
  if (words.empty() || words.back() == "chain") return {};
  return words.back() == "body" ? std::string("root") : words.back();
}

struct Described final {
  CharacterTemplateChain chain;
  std::string kind;
};

// How well a suggested run fits a template chain; below kMinimumScore it is no match.
constexpr double kMinimumScore = 1;

double score(const Described& wanted, const Described& found) {
  const auto& a = wanted.chain;
  const auto& b = found.chain;
  double result = 0;
  // Sides decide first: a left chain never takes a right run.
  if (a.side != RigSide::none && b.side != RigSide::none) {
    if (a.side != b.side) return -1000;
    result += 3;
  } else if (a.side != b.side) {
    result -= 1;
  }
  if (!a.qualifier.empty() || !b.qualifier.empty()) result += a.qualifier == b.qualifier ? 2 : -2;
  if (!wanted.kind.empty() && wanted.kind == found.kind) result += 4;
  else if (!wanted.kind.empty() && !found.kind.empty()) result -= 3;
  // Part meanings shared in any order.
  std::vector<std::string> remaining = b.part_words;
  for (const auto& word : a.part_words) {
    if (word.empty()) continue;
    const auto same = std::ranges::find(remaining, word);
    if (same == remaining.end()) continue;
    result += 2;
    remaining.erase(same);
  }
  if (a.placement == b.placement) result += 2;
  else if (a.placement != CharacterPlacement::level && b.placement != CharacterPlacement::level) result -= 2;
  const auto difference = static_cast<double>(a.part_words.size()) - static_cast<double>(b.part_words.size());
  result -= 0.5 * std::abs(difference);
  return result;
}

}  // namespace

CharacterSuggestion character_template_suggestion(const Document& document, const Uuid& owner,
                                                  const CharacterTemplate& pattern, const RigSynonyms& synonyms) {
  CharacterSuggestion result;
  result.definition.owner = owner;
  if (!document.contains_node(owner)) return result;
  const auto suggested = suggest_character(document, owner, synonyms);
  result.definition.root_part = suggested.definition.root_part;
  // The suggested runs described the way a template describes its chains.
  const auto runs = character_template_from(document, suggested.definition, "runs", synonyms);
  std::vector<Described> found, wanted;
  for (const auto& chain : runs.chains) found.push_back({chain, chain_kind(chain, synonyms)});
  for (const auto& chain : pattern.chains) wanted.push_back({chain, chain_kind(chain, synonyms)});
  // The best pairs first, each template chain and each run used once.
  std::vector<std::tuple<double, std::size_t, std::size_t>> pairs;
  for (std::size_t w = 0; w < wanted.size(); ++w)
    for (std::size_t f = 0; f < found.size(); ++f)
      if (const auto value = score(wanted[w], found[f]); value >= kMinimumScore) pairs.emplace_back(value, w, f);
  std::ranges::stable_sort(pairs, [](const auto& a, const auto& b) { return std::get<0>(a) > std::get<0>(b); });
  std::vector<std::optional<std::size_t>> match(wanted.size());
  std::vector<bool> used(found.size());
  for (const auto& pair : pairs) {
    const auto w = std::get<1>(pair);
    const auto f = std::get<2>(pair);
    if (match[w] || used[f]) continue;
    match[w] = f;
    used[f] = true;
  }
  for (std::size_t w = 0; w < wanted.size(); ++w) {
    CharacterChain chain{make_uuid_v7(), pattern.chains[w].name, {}, pattern.chains[w].contact};
    if (match[w]) {
      chain.parts = suggested.definition.chains[*match[w]].parts;
      result.sources.push_back(suggested.sources[*match[w]]);
    } else {
      result.sources.push_back(CharacterChainSource::structure);
    }
    result.definition.chains.push_back(std::move(chain));
  }
  if (pattern.size == CharacterSizeMeasure::chain && pattern.size_chain < result.definition.chains.size()) {
    result.definition.size = CharacterSizeMeasure::chain;
    result.definition.size_chain = result.definition.chains[pattern.size_chain].id;
  }
  return result;
}

}  // namespace vecto::core
