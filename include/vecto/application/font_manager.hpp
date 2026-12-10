#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::application {

inline constexpr std::size_t kMaximumFontManagerFamilies = 4096;
inline constexpr std::size_t kMaximumFontManagerAssets = 64;
inline constexpr std::size_t kMaximumFontManagerAxes = 16;
inline constexpr std::size_t kMaximumFontManagerSubsets = 64;
inline constexpr std::size_t kMaximumFontManagerLocalProviders = 16;
inline constexpr std::size_t kMaximumFontManagerFamilyInstallFaces = 32;
inline constexpr std::uint64_t kMaximumFontManagerFontBytes = 64ull * 1024ull * 1024ull;
inline constexpr std::uint64_t kMaximumFontManagerFamilyInstallBytes = 256ull * 1024ull * 1024ull;

// Catalog and settings are application state. They are never document intent and never
// participate in document serialization or undo.
enum class FontProvider { google_fonts, fontsource, local_folder };
enum class FontStyle { normal, italic };
enum class FontAvailability { all, variable, static_only };
enum class FontLicenseFilter { all, verified, unverified, exact_identifier };

struct FontLicense {
  std::string name;
  std::string identifier;
  std::string attribution;
  bool verified{};
  friend bool operator==(const FontLicense&, const FontLicense&) = default;
};

struct FontAxis {
  std::string tag;
  std::string name;
  double minimum{};
  double default_value{};
  double maximum{};
  friend bool operator==(const FontAxis&, const FontAxis&) = default;
};

struct FontFamilySummary {
  std::string id;
  FontProvider provider{FontProvider::fontsource};
  std::string provider_id;
  std::string provider_label;
  std::string family;
  std::string category;
  std::vector<std::string> subsets;
  std::vector<std::uint16_t> weights;
  std::vector<FontStyle> styles;
  bool variable{};
  FontLicense license;
  friend bool operator==(const FontFamilySummary&, const FontFamilySummary&) = default;
};

struct FontCatalogFilters {
  std::string query;
  std::string provider_id;
  std::string category;
  std::string subset;
  FontStyle style{FontStyle::normal};
  bool style_enabled{};
  FontAvailability availability{FontAvailability::all};
  FontLicenseFilter license{FontLicenseFilter::all};
  std::string license_identifier;
  friend bool operator==(const FontCatalogFilters&, const FontCatalogFilters&) = default;
};

[[nodiscard]] std::string_view font_provider_name(FontProvider provider) noexcept;
[[nodiscard]] bool font_catalog_filters_empty(const FontCatalogFilters& filters) noexcept;
[[nodiscard]] bool font_family_matches(const FontFamilySummary& family,
                                       const FontCatalogFilters& filters);
[[nodiscard]] std::vector<std::size_t> filter_and_sort_font_families(
    const std::vector<FontFamilySummary>& families, const FontCatalogFilters& filters);
// Every family index in the order filter_and_sort_font_families uses; compute once per catalog.
[[nodiscard]] std::vector<std::size_t> sorted_font_family_order(
    const std::vector<FontFamilySummary>& families);
// The matches of `filters` taken from `order`, keeping its order (no sort per query).
[[nodiscard]] std::vector<std::size_t> filter_font_families(
    const std::vector<FontFamilySummary>& families, const std::vector<std::size_t>& order,
    const FontCatalogFilters& filters);
[[nodiscard]] bool valid_font_axis(const FontAxis& axis) noexcept;

}  // namespace vecto::application
