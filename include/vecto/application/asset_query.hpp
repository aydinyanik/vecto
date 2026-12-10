#pragma once

#include "vecto/application/asset_palette.hpp"
#include <optional>
#include <string>
#include <vector>

namespace vecto::application {
// Text is Unicode-case-folded at the UI boundary, once per catalog/query change.
// Identities stay exact. Empty facet lists mean unrestricted; values within each
// facet are OR'ed, and separate facets (including search terms) are AND'ed.
struct AssetQuery final {
  std::string text;
  std::vector<std::string> terms, libraries, categories, tags, styles;
  std::vector<int> types;
  std::string collection;
  bool unfiled{}, favorites{};
  AssetColorFilter color{};
};
struct AssetQueryRecord final {
  // Full paths remain literal-searchable; word_searchable excludes storage paths.
  std::string name, searchable, word_searchable, library, collection, style;
  std::vector<std::string> categories, tags;
  int type{};
  bool favorite{};
  const AssetPalette* palette{};
};
// Lower is more relevant: literal names/metadata, English plurals, synonyms, then
// bounded whole-word typos. Facets stay exact; no match is explicit, not a score.
[[nodiscard]] std::optional<int> asset_query_score(const AssetQuery&, const AssetQueryRecord&);
}  // namespace vecto::application
