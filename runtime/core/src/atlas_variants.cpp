// GAME-044: atlas Sizes (vecto_runtime/atlas_variants.hpp, spec section 21).
#include "vecto_runtime/atlas_variants.hpp"

#include "vecto_runtime/format.hpp"

#include <cmath>
#include <string>

namespace vecto_runtime {
namespace {

bool uses_sizes(const Character& character) noexcept {
  return (character.optional_features() & feature::atlas_variants) != 0 && character.page_count() > 0;
}

// Pages before the first page whose scale differs from page 0's.
std::uint32_t main_pages(const Character& character) noexcept {
  const float scale = character.page(0).scale;
  std::uint32_t count = 1;
  while (count < character.page_count() && character.page(count).scale == scale) {
    ++count;
  }
  return count;
}

}  // namespace

std::uint32_t atlas_size_count(const Character& character) noexcept {
  if (!uses_sizes(character)) {
    return 1;
  }
  return character.page_count() / main_pages(character);
}

std::uint32_t atlas_size_page_count(const Character& character) noexcept {
  return uses_sizes(character) ? main_pages(character) : character.page_count();
}

double atlas_size_ratio(const Character& character, std::uint32_t size) noexcept {
  if (size == 0 || size >= atlas_size_count(character)) {
    return 1;
  }
  const std::uint32_t page = size * atlas_size_page_count(character);
  return static_cast<double>(character.page(page).scale) / static_cast<double>(character.page(0).scale);
}

std::uint32_t atlas_size_page(const Character& character, std::uint32_t size, std::uint32_t page) noexcept {
  if (size >= atlas_size_count(character)) {
    return page;
  }
  return size * atlas_size_page_count(character) + page;
}

std::uint32_t pick_atlas_size(const Character& character, double ratio) noexcept {
  if (!(ratio > 0) || !std::isfinite(ratio)) {
    return 0;
  }
  const double wanted = std::log2(ratio);
  std::uint32_t best = 0;
  double best_distance = 0;
  double best_ratio = 0;
  for (std::uint32_t size = 0; size < atlas_size_count(character); ++size) {
    const double candidate = atlas_size_ratio(character, size);
    const double distance = std::fabs(std::log2(candidate) - wanted);
    if (size == 0 || distance < best_distance || (distance == best_distance && candidate > best_ratio)) {
      best = size;
      best_distance = distance;
      best_ratio = candidate;
    }
  }
  return best;
}

bool validate_atlas_variants(const Character& character, LoadStatus& status) {
  if (!uses_sizes(character)) {
    return true;
  }
  const auto fail = [&](const std::string& message) {
    status.error = LoadError::invalid_data;
    status.message = "atlas sizes: " + message;
    return false;
  };
  const std::uint32_t per_size = main_pages(character);
  if (character.page_count() % per_size != 0) {
    return fail("every Size must have as many pages as the main Size");
  }
  const std::uint32_t sizes = character.page_count() / per_size;
  const double main_scale = character.page(0).scale;
  for (std::uint32_t size = 1; size < sizes; ++size) {
    const PageRecord first = character.page(size * per_size);
    const double ratio = static_cast<double>(first.scale) / main_scale;
    int exponent = 0;
    const double mantissa = std::frexp(ratio, &exponent);
    if (mantissa != 0.5 || exponent < -1 || exponent > 3 || ratio == 1) {
      return fail("Size " + std::to_string(size) + " is not 1/4, 1/2, 2 or 4 times the main Size");
    }
    for (std::uint32_t earlier = 0; earlier < size; ++earlier) {
      if (character.page(earlier * per_size).scale == first.scale) {
        return fail("two Sizes have the same scale");
      }
    }
    for (std::uint32_t page = 0; page < per_size; ++page) {
      const PageRecord main_page = character.page(page);
      const PageRecord scaled = character.page(size * per_size + page);
      const double width = static_cast<double>(main_page.width) * ratio;
      const double height = static_cast<double>(main_page.height) * ratio;
      if (scaled.scale != first.scale || static_cast<double>(scaled.width) != width ||
          static_cast<double>(scaled.height) != height || scaled.filter != main_page.filter) {
        return fail("page " + std::to_string(size * per_size + page) + " is not page " + std::to_string(page) +
                    " at its Size's scale");
      }
    }
  }
  for (std::uint32_t index = 0; index < character.region_count(); ++index) {
    if (character.region(index).page >= per_size) {
      return fail("region " + std::to_string(index) + " is on a page of another Size than the main one");
    }
  }
  return true;
}

}  // namespace vecto_runtime
