// Named saved selections: validation, the document setter and the file codec.
#include "saved_pixel_selection_codec.hpp"

#include "paint_layer_tile_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <array>
#include <cmath>
#include <exception>
#include <iomanip>
#include <sstream>
#include <unordered_set>

namespace vecto::core {
namespace {
bool finite_transform(const AffineTransform& m) {
  return std::isfinite(m.a) && std::isfinite(m.b) && std::isfinite(m.c) && std::isfinite(m.d) &&
         std::isfinite(m.tx) && std::isfinite(m.ty);
}

void write_text(std::ostream& out, const std::string& text) {
  out << '"';
  for (const unsigned char c : text) {
    if (c == '"' || c == '\\') {
      out << '\\' << char(c);
    } else if (c < 32) {
      const char* hex = "0123456789abcdef";
      out << "\\u00" << hex[c >> 4] << hex[c & 15];
    } else {
      out << char(c);
    }
  }
  out << '"';
}

const std::string* string_member(const Json& json, const char* key) {
  const auto* value = json.member(key);
  return value && value->kind == Json::Kind::string ? &value->string : nullptr;
}

// `count` finite numbers, or false.
template <std::size_t N> bool numbers(const Json& json, const char* key, std::array<double, N>& out) {
  const auto* value = json.member(key);
  if (!value || value->kind != Json::Kind::array || value->array.size() != N) return false;
  for (std::size_t i = 0; i < N; ++i) {
    const auto& item = value->array[i];
    if (item.kind != Json::Kind::number || !std::isfinite(item.number)) return false;
    out[i] = item.number;
  }
  return true;
}

bool whole(double value, double limit) {
  return std::floor(value) == value && std::abs(value) <= limit;
}
}  // namespace

bool valid_saved_pixel_selections(std::span<const SavedPixelSelection> selections) {
  if (selections.size() > kMaximumSavedPixelSelections) return false;
  std::unordered_set<std::string> ids;
  std::unordered_set<std::string> names;
  for (const auto& saved : selections) {
    if (!is_uuid_v7(saved.id.text()) || !ids.insert(saved.id.text()).second) return false;
    if (saved.name.empty() || saved.name.size() > kMaximumSavedSelectionName || !names.insert(saved.name).second)
      return false;
    if (saved.mask.empty() || !finite_transform(saved.to_world) || !inverse(saved.to_world)) return false;
  }
  return true;
}

bool Document::set_saved_pixel_selections(std::vector<SavedPixelSelection> value) {
  if (!valid_saved_pixel_selections(value)) return false;
  saved_pixel_selections_ = std::move(value);
  // No evaluation input changed: equality and history track this metadata.
  return true;
}

std::string encode_saved_pixel_selections(std::span<const SavedPixelSelection> selections) {
  std::ostringstream out;
  out << std::setprecision(17) << '[';
  bool first = true;
  for (const auto& saved : selections) {
    if (!first) out << ',';
    first = false;
    const auto& m = saved.to_world;
    const auto bounds = saved.mask.bounds();
    const auto coverage = saved.mask.coverage();
    out << "\n    {\"id\":";
    write_text(out, saved.id.text());
    out << ",\"name\":";
    write_text(out, saved.name);
    out << ",\"to_world\":[" << m.a << ',' << m.b << ',' << m.c << ',' << m.d << ',' << m.tx << ',' << m.ty << ']'
        << ",\"bounds\":[" << bounds.x << ',' << bounds.y << ',' << bounds.width << ',' << bounds.height << ']'
        << ",\"coverage\":\""
        << pack_pixel_words(std::vector<std::uint8_t>(coverage.begin(), coverage.end()), 1) << "\"}";
  }
  out << ']';
  return out.str();
}

bool decode_saved_pixel_selections(const Json& json, std::vector<SavedPixelSelection>& out) {
  if (json.kind != Json::Kind::array || json.array.size() > kMaximumSavedPixelSelections) return false;
  for (const auto& item : json.array) {
    const auto* id = string_member(item, "id");
    const auto* name = string_member(item, "name");
    const auto* coverage = string_member(item, "coverage");
    std::array<double, 6> m{};
    std::array<double, 4> b{};
    if (!id || !name || !coverage || !numbers(item, "to_world", m) || !numbers(item, "bounds", b)) return false;
    constexpr double kCoordinateLimit = 1 << 30;
    if (!whole(b[0], kCoordinateLimit) || !whole(b[1], kCoordinateLimit) || !whole(b[2], kCoordinateLimit) ||
        !whole(b[3], kCoordinateLimit) || b[2] <= 0 || b[3] <= 0 || b[2] * b[3] > double(kMaximumSelectionPixels))
      return false;
    const PixelRect bounds{int(b[0]), int(b[1]), int(b[2]), int(b[3])};
    const auto pixels = std::size_t(bounds.width) * std::size_t(bounds.height);
    auto bytes = unpack_pixel_words(*coverage, 1, pixels);
    if (!bytes || bytes->size() != pixels) return false;
    SavedPixelSelection saved;
    saved.id = Uuid{*id};
    saved.name = *name;
    saved.to_world = {m[0], m[1], m[2], m[3], m[4], m[5]};
    try {
      saved.mask = PixelMask(bounds, std::move(*bytes));
    } catch (const std::exception&) {
      return false;
    }
    out.push_back(std::move(saved));
  }
  return valid_saved_pixel_selections(out);
}
}  // namespace vecto::core
