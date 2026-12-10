#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {

enum class CommandSearchDomain { all, scene, tools };
enum class CommandSearchScope { all_artboards, current_artboard };
enum class CommandSearchKind { scene, tool };
enum class CommandSearchSort { most_used, last_used, name };

// Search candidates are disposable application state. Keys identify an action or
// scene object to the UI; they are never serialized into the document.
struct CommandSearchCandidate final {
  std::string key;
  std::string title;
  std::string detail;
  std::string keywords;
  std::string artboard_key;
  CommandSearchKind kind{CommandSearchKind::tool};
  bool enabled{true};
  bool starred{};
  std::string type_path;
  std::uint64_t usage_count{};
  std::int64_t last_used{};
};

struct CommandSearchResult final {
  std::size_t source_index{};
  int score{};
};

namespace command_search_detail {

inline std::string normalized(std::string_view value) {
  std::string result;
  result.reserve(value.size());
  bool previous_space = true;
  for (std::size_t index = 0; index < value.size(); ++index) {
    auto character = static_cast<unsigned char>(value[index]);
    // General Punctuation (U+2000-U+206F), including menu ellipses, separates words.
    if (character == 0xE2 && value.size() - index >= 3) {
      const auto second = static_cast<unsigned char>(value[index + 1]);
      const auto third = static_cast<unsigned char>(value[index + 2]);
      if (third >= 0x80 &&
          ((second == 0x80 && third <= 0xBF) ||
           (second == 0x81 && third <= 0xAF))) {
        character = ' ';
        index += 2;
      }
    }
    // Preserve UTF-8 bytes; byte-wise ctype only classifies ASCII text.
    if (character >= 0x80 || std::isalnum(character)) {
      result.push_back(character >= 0x80 ? static_cast<char>(character)
                                        : static_cast<char>(std::tolower(character)));
      previous_space = false;
    } else if (!previous_space) {
      result.push_back(' ');
      previous_space = true;
    }
  }
  if (!result.empty() && result.back() == ' ') result.pop_back();
  return result;
}

inline std::vector<std::string_view> tokens(std::string_view query) {
  std::vector<std::string_view> result;
  std::size_t begin{};
  while (begin < query.size()) {
    const auto end = query.find(' ', begin);
    result.emplace_back(query.data() + begin,
                        (end == std::string::npos ? query.size() : end) - begin);
    if (end == std::string::npos) break;
    begin = end + 1;
  }
  return result;
}

inline unsigned char lower(unsigned char value) noexcept {
  return value >= 0x80 ? value : static_cast<unsigned char>(std::tolower(value));
}

inline std::size_t find_case_insensitive(std::string_view value,
                                         std::string_view token,
                                         std::size_t start = 0) {
  if (token.empty()) return start <= value.size() ? start : std::string_view::npos;
  if (token.size() > value.size() || start > value.size() - token.size())
    return std::string_view::npos;
  for (std::size_t position = start; position + token.size() <= value.size();
       ++position) {
    bool equal = true;
    for (std::size_t index = 0; index < token.size(); ++index) {
      if (lower(static_cast<unsigned char>(value[position + index])) !=
          static_cast<unsigned char>(token[index])) {
        equal = false;
        break;
      }
    }
    if (equal) return position;
  }
  return std::string_view::npos;
}

inline bool contains_case_insensitive(std::string_view value,
                                      std::string_view token) {
  return find_case_insensitive(value, token) != std::string_view::npos;
}

inline bool word_prefix_case_insensitive(std::string_view value,
                                         std::string_view token) {
  std::size_t position{};
  while ((position = find_case_insensitive(value, token, position)) !=
         std::string_view::npos) {
    if (position == 0 ||
        (static_cast<unsigned char>(value[position - 1]) < 0x80 &&
         !std::isalnum(static_cast<unsigned char>(value[position - 1]))))
      return true;
    ++position;
  }
  return false;
}

inline int match_score(const CommandSearchCandidate& candidate,
                       std::string_view query) {
  if (query.empty()) return candidate.enabled ? 1 : 0;
  const auto title = normalized(candidate.title);
  int score{};
  for (const auto token : tokens(query)) {
    const bool title_contains = title.find(token) != std::string::npos;
    const bool keyword_contains =
        contains_case_insensitive(candidate.keywords, token);
    const bool detail_contains = contains_case_insensitive(candidate.detail, token);
    if (!title_contains && !keyword_contains && !detail_contains) return -1;
    if (title == token) score += 1000;
    else if (title.starts_with(token)) score += 700;
    else if (word_prefix_case_insensitive(title, token)) score += 500;
    else if (title_contains) score += 350;
    else if (word_prefix_case_insensitive(candidate.keywords, token)) score += 220;
    else if (keyword_contains) score += 160;
    else score += 80;
  }
  if (!candidate.enabled) score -= 25;
  return score;
}

}  // namespace command_search_detail

[[nodiscard]] inline std::vector<CommandSearchResult> search_commands(
    std::span<const CommandSearchCandidate> candidates, std::string_view query,
    CommandSearchDomain domain, CommandSearchScope scope,
    std::string_view active_artboard_key, std::size_t maximum_results = 80,
    CommandSearchSort sort = CommandSearchSort::most_used,
    std::string_view type_path = {}) {
  const std::string normalized_query = command_search_detail::normalized(query);
  std::vector<CommandSearchResult> result;
  result.reserve(std::min(maximum_results, candidates.size()));
  for (std::size_t index = 0; index < candidates.size(); ++index) {
    const auto& candidate = candidates[index];
    if (domain == CommandSearchDomain::scene &&
        candidate.kind != CommandSearchKind::scene)
      continue;
    if (domain == CommandSearchDomain::tools &&
        candidate.kind != CommandSearchKind::tool)
      continue;
    if (candidate.kind == CommandSearchKind::scene &&
        scope == CommandSearchScope::current_artboard &&
        candidate.artboard_key != active_artboard_key)
      continue;
    if (!type_path.empty() && candidate.type_path != type_path) continue;
    const int score = command_search_detail::match_score(candidate, normalized_query);
    if (score >= 0) result.push_back({index, score});
  }
  const auto better = [&](const auto& left, const auto& right) {
    const auto& left_candidate = candidates[left.source_index];
    const auto& right_candidate = candidates[right.source_index];
    const bool left_starred = left_candidate.kind == CommandSearchKind::tool &&
                              left_candidate.starred;
    const bool right_starred = right_candidate.kind == CommandSearchKind::tool &&
                               right_candidate.starred;
    if (!normalized_query.empty() && left.score != right.score)
      return left.score > right.score;
    if (left_starred != right_starred) return left_starred;
    if (left_candidate.enabled != right_candidate.enabled)
      return left_candidate.enabled;
    if (sort == CommandSearchSort::most_used) {
      if (left_candidate.usage_count != right_candidate.usage_count)
        return left_candidate.usage_count > right_candidate.usage_count;
      if (left_candidate.last_used != right_candidate.last_used)
        return left_candidate.last_used > right_candidate.last_used;
    } else if (sort == CommandSearchSort::last_used) {
      if (left_candidate.last_used != right_candidate.last_used)
        return left_candidate.last_used > right_candidate.last_used;
      if (left_candidate.usage_count != right_candidate.usage_count)
        return left_candidate.usage_count > right_candidate.usage_count;
    }
    if (left_candidate.title != right_candidate.title)
      return left_candidate.title < right_candidate.title;
    return left.source_index < right.source_index;
  };
  if (result.size() > maximum_results) {
    std::partial_sort(result.begin(), result.begin() + maximum_results,
                      result.end(), better);
    result.resize(maximum_results);
  } else {
    std::sort(result.begin(), result.end(), better);
  }
  return result;
}

}  // namespace vecto::application
