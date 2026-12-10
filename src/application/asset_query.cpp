#include "vecto/application/asset_query.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace vecto::application {
namespace {
template<class T> bool contains(const std::vector<T>& values, const T& value) {
  return std::ranges::find(values, value) != values.end();
}
bool plural_of(std::string_view plural, std::string_view singular) {
  constexpr std::array irregular{
      std::array<std::string_view, 2>{"child", "children"},
      std::array<std::string_view, 2>{"person", "people"},
      std::array<std::string_view, 2>{"man", "men"},
      std::array<std::string_view, 2>{"woman", "women"},
      std::array<std::string_view, 2>{"mouse", "mice"},
      std::array<std::string_view, 2>{"goose", "geese"},
      std::array<std::string_view, 2>{"tooth", "teeth"},
      std::array<std::string_view, 2>{"foot", "feet"},
      std::array<std::string_view, 2>{"ox", "oxen"},
      std::array<std::string_view, 2>{"axis", "axes"},
      std::array<std::string_view, 2>{"index", "indices"},
      std::array<std::string_view, 2>{"matrix", "matrices"}};
  for (const auto& pair : irregular) if (singular == pair[0] && plural == pair[1]) return true;
  if (singular.size() < 3) return false;
  if (plural.size() == singular.size() + 1 && plural.starts_with(singular) && plural.ends_with('s')) return true;
  if ((singular.ends_with('s') || singular.ends_with('x') || singular.ends_with('z') ||
       singular.ends_with("ch") || singular.ends_with("sh")) &&
      plural.size() == singular.size() + 2 && plural.starts_with(singular) && plural.ends_with("es")) return true;
  if (singular.ends_with('y') && std::string_view("aeiou").find(singular[singular.size() - 2]) == std::string_view::npos &&
      plural.ends_with("ies") && plural.substr(0, plural.size() - 3) == singular.substr(0, singular.size() - 1)) return true;
  const auto suffix = singular.ends_with("fe") ? 2u : singular.ends_with('f') ? 1u : 0u;
  return suffix && plural.ends_with("ves") &&
      plural.substr(0, plural.size() - 3) == singular.substr(0, singular.size() - suffix);
}
bool plural_match(std::string_view a, std::string_view b) {
  return plural_of(a, b) || plural_of(b, a);
}
std::string_view next_word(std::string_view& text) {
  const auto word_character = [](unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80;
  };
  std::size_t start{};
  while (start < text.size() && !word_character(static_cast<unsigned char>(text[start]))) ++start;
  auto end = start;
  while (end < text.size() && word_character(static_cast<unsigned char>(text[end]))) ++end;
  const auto word = text.substr(start, end - start);
  text.remove_prefix(end);
  return word;
}
std::size_t character_count(std::string_view word) {
  return static_cast<std::size_t>(std::ranges::count_if(word, [](unsigned char c) { return (c & 0xc0) != 0x80; }));
}
std::string_view first_character(std::string_view word) {
  std::size_t size = 1;
  while (size < word.size() && (static_cast<unsigned char>(word[size]) & 0xc0) == 0x80) ++size;
  return word.substr(0, size);
}
bool within_edits(std::string_view a, std::string_view b, int budget) {
  // UTF-8 characters, not bytes. Recursion only follows edits (at most two),
  // keeping work and storage bounded without allocating a matrix per catalog word.
  while (!a.empty() && !b.empty()) {
    const auto first = first_character(a);
    if (first != first_character(b)) break;
    a.remove_prefix(first.size()); b.remove_prefix(first.size());
  }
  if (a.empty() || b.empty()) return character_count(a.empty() ? b : a) <= static_cast<std::size_t>(budget);
  if (!budget) return false;
  const auto first_a = first_character(a), first_b = first_character(b);
  const auto rest_a = a.substr(first_a.size()), rest_b = b.substr(first_b.size());
  if (!rest_a.empty() && !rest_b.empty() && first_a == first_character(rest_b) && first_b == first_character(rest_a) &&
      within_edits(rest_a.substr(first_b.size()), rest_b.substr(first_a.size()), budget - 1)) return true;
  return within_edits(rest_a, rest_b, budget - 1) || within_edits(rest_a, b, budget - 1) ||
      within_edits(a, rest_b, budget - 1);
}
int typo_distance(std::string_view term, std::size_t term_length, std::string_view word) {
  const auto word_length = character_count(word);
  const auto shorter = std::min(term_length, word_length), longer = std::max(term_length, word_length);
  if (shorter < 4 || longer > 64) return 0;
  const auto budget = shorter >= 8 ? 2u : 1u;
  if (longer - shorter > budget) return 0;
  if (within_edits(term, word, 1)) return 1;
  return budget == 2 && within_edits(term, word, 2) ? 2 : 0;
}
bool synonym_match(std::string_view term, std::string_view text) {
  // Deliberately small, predictable browsing vocabulary, not generated asset tags.
  constexpr std::array groups{
      std::array<std::string_view, 4>{"svg", "vector", "vectors", "vector artwork"},
      std::array<std::string_view, 4>{"image", "images", "photo", "picture"},
      std::array<std::string_view, 4>{"icon", "icons", "symbol", "symbols"},
      std::array<std::string_view, 4>{"vecto", "native", "template", "templates"}};
  for (const auto& group : groups) {
    if (std::ranges::none_of(group, [&](const auto word) { return term == word || plural_match(term, word); })) continue;
    for (const auto word : group) if (text.find(word) != std::string_view::npos) return true;
  }
  return false;
}
std::optional<int> word_score(std::string_view term, std::string_view text) {
  if (text.find(term) != std::string_view::npos) return 0;
  int score = synonym_match(term, text) ? 2 : 5;
  const auto length = character_count(term);
  while (!text.empty()) {
    const auto word = next_word(text);
    if (word.empty()) break;
    if (plural_match(term, word)) return 1;
    if (score <= 2) continue;
    if (const auto distance = typo_distance(term, length, word)) score = std::min(score, 2 + distance);
  }
  return score < 5 ? std::optional<int>(score) : std::nullopt;
}
}  // namespace

std::optional<int> asset_query_score(const AssetQuery& query, const AssetQueryRecord& item) {
  if (!asset_palette_matches(query.color, item.palette)) return {};
  if ((!query.libraries.empty() && !contains(query.libraries, item.library)) ||
      (!query.types.empty() && !contains(query.types, item.type)) ||
      (!query.styles.empty() && !contains(query.styles, item.style)) ||
      (query.favorites && !item.favorite) || (query.unfiled && !item.collection.empty()) ||
      (!query.collection.empty() && query.collection != item.collection)) return {};
  if (!query.tags.empty() && std::ranges::none_of(query.tags, [&](const auto& tag) {
        return contains(item.tags, tag);
      })) return {};
  if (!query.categories.empty() && std::ranges::none_of(query.categories, [&](const auto& category) {
        return std::ranges::any_of(item.categories, [&](const auto& path) {
          return path == category || path.starts_with(category + '/');
        });
      })) return {};
  int quality{};
  for (const auto& term : query.terms) {
    if (item.searchable.find(term) != std::string::npos) continue;
    // Match whole words for plurals/typos, including words in hyphenated icon
    // names and paths. Every query word must still match the same asset.
    std::string_view remaining = term;
    bool has_word{};
    while (!remaining.empty()) {
      const auto word = next_word(remaining);
      if (word.empty()) break;
      has_word = true;
      const auto score = word_score(word, item.word_searchable);
      if (!score) return {};
      quality = std::max(quality, *score);
    }
    if (!has_word) return {};
  }
  if (query.text.empty()) return 0;
  if (item.name == query.text) return 0;
  if (item.name.starts_with(query.text)) return 1;
  if (item.name.find(query.text) != std::string::npos) return 2;
  return 3 + quality;
}
}  // namespace vecto::application
