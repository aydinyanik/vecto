#include "vecto/application/font_manager.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <tuple>
#include <utility>

namespace vecto::application {
namespace {

std::string folded(std::string_view text) {
  std::string result(text);
  std::ranges::transform(result, result.begin(), [](unsigned char value) {
    return static_cast<char>(std::tolower(value));
  });
  return result;
}

bool contains_folded(std::string_view value, const std::string& needle) {
  return needle.empty() || folded(value).find(needle) != std::string::npos;
}

template <class Value>
bool contains(const std::vector<Value>& values, const Value& wanted) {
  return std::ranges::find(values, wanted) != values.end();
}

}  // namespace

std::string_view font_provider_name(FontProvider provider) noexcept {
  switch (provider) {
    case FontProvider::google_fonts: return "Google Fonts";
    case FontProvider::fontsource: return "Fontsource";
    case FontProvider::local_folder: return "Local folder";
  }
  return "Unknown";
}

bool font_catalog_filters_empty(const FontCatalogFilters& filters) noexcept {
  return filters.query.empty() && filters.provider_id.empty() &&
      filters.category.empty() && filters.subset.empty() &&
      !filters.style_enabled && filters.availability == FontAvailability::all &&
      filters.license == FontLicenseFilter::all;
}

namespace {

// `query` is filters.query already folded, so filtering folds it once, not per family.
bool family_matches(const FontFamilySummary& family, const FontCatalogFilters& filters,
                    const std::string& query) {
  if (!query.empty() && !contains_folded(family.family, query)) return false;
  if (!filters.provider_id.empty() && family.provider_id != filters.provider_id)
    return false;
  if (!filters.category.empty() && family.category != filters.category) return false;
  if (!filters.subset.empty() && !contains(family.subsets, filters.subset)) return false;
  if (filters.style_enabled && !contains(family.styles, filters.style)) return false;
  if (filters.availability == FontAvailability::variable && !family.variable) return false;
  if (filters.availability == FontAvailability::static_only && family.variable) return false;
  if (filters.license == FontLicenseFilter::verified && !family.license.verified) return false;
  if (filters.license == FontLicenseFilter::unverified && family.license.verified) return false;
  if (filters.license == FontLicenseFilter::exact_identifier &&
      family.license.identifier != filters.license_identifier) return false;
  return true;
}

// Sort keys folded once per family instead of inside every comparison.
std::vector<std::size_t> stable_sorted(const std::vector<FontFamilySummary>& families,
                                       std::vector<std::size_t> indices) {
  std::vector<std::pair<std::string, std::string>> keys(families.size());
  for (const auto index : indices)
    keys[index] = {folded(families[index].family), folded(families[index].provider_label)};
  std::ranges::stable_sort(indices, [&](std::size_t left, std::size_t right) {
    return std::tie(keys[left].first, keys[left].second, families[left].id) <
           std::tie(keys[right].first, keys[right].second, families[right].id);
  });
  return indices;
}

}  // namespace

bool font_family_matches(const FontFamilySummary& family,
                         const FontCatalogFilters& filters) {
  return family_matches(family, filters, folded(filters.query));
}

std::vector<std::size_t> filter_and_sort_font_families(
    const std::vector<FontFamilySummary>& families, const FontCatalogFilters& filters) {
  const auto query = folded(filters.query);
  std::vector<std::size_t> result;
  result.reserve(families.size());
  for (std::size_t index = 0; index < families.size(); ++index)
    if (family_matches(families[index], filters, query)) result.push_back(index);
  return stable_sorted(families, std::move(result));
}

std::vector<std::size_t> sorted_font_family_order(const std::vector<FontFamilySummary>& families) {
  std::vector<std::size_t> indices(families.size());
  for (std::size_t index = 0; index < indices.size(); ++index) indices[index] = index;
  return stable_sorted(families, std::move(indices));
}

std::vector<std::size_t> filter_font_families(const std::vector<FontFamilySummary>& families,
                                              const std::vector<std::size_t>& order,
                                              const FontCatalogFilters& filters) {
  // Filtering a stable-sorted order keeps the order a stable sort of the matches gives.
  const auto query = folded(filters.query);
  std::vector<std::size_t> result;
  result.reserve(order.size());
  for (const auto index : order)
    if (index < families.size() && family_matches(families[index], filters, query)) result.push_back(index);
  return result;
}

bool valid_font_axis(const FontAxis& axis) noexcept {
  return axis.tag.size() == 4 && !axis.name.empty() &&
      std::isfinite(axis.minimum) && std::isfinite(axis.default_value) &&
      std::isfinite(axis.maximum) && axis.minimum <= axis.default_value &&
      axis.default_value <= axis.maximum &&
      std::ranges::all_of(axis.tag, [](unsigned char value) {
        return value >= 0x20 && value <= 0x7e;
      });
}

}  // namespace vecto::application
