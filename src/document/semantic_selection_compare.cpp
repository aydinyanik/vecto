#include "semantic_selection_compare.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace {
using vecto::core::is_finite;
#include "serialization_json.hpp"
}

namespace vecto::core::semantic_detail {
namespace {
std::array<double, 4> color_coordinates(Color color) {
  const auto lab = color_in_space(color, ColorSpace::cie_lab_d50);
  return {lab.red / 100, lab.green / 100, lab.blue / 100, lab.alpha};
}
void normalize(Json& value) {
  if (value.kind == Json::Kind::object) {
    value.object.erase("id");
    value.object.erase("group_name");
    for (auto& [key, child] : value.object) {
      (void)key;
      normalize(child);
    }
  } else if (value.kind == Json::Kind::array) {
    for (auto& child : value.array) normalize(child);
  } else if (value.kind == Json::Kind::string) {
    if (const auto color = parse_color_serialized(value.string)) {
      const auto coordinates = color_coordinates(*color);
      value = {};
      value.kind = Json::Kind::object;
      auto& channels = value.object["$color"];
      channels.kind = Json::Kind::array;
      for (const auto channel : coordinates) {
        Json number;
        number.kind = Json::Kind::number;
        number.number = channel;
        channels.array.push_back(number);
      }
    }
  }
}

Json palette(const Json& source) {
  if (source.member("$color")) return source;
  Json result;
  result.kind = source.kind;
  if (source.kind == Json::Kind::array) {
    for (const auto& child : source.array) result.array.push_back(palette(child));
  } else if (source.kind == Json::Kind::object) {
    for (const auto& [key, child] : source.object) {
      if (key.find("color") != std::string::npos || key == "type" || key == "offset" ||
          key == "opacity" || key == "uv" || key == "position" || key == "x" || key == "y" || key == "stops" ||
          key == "freeform_points" || key == "material" || key == "path_length_material" ||
          key == "sampling" || key == "raw_stops") result.object[key] = palette(child);
    }
  } else result = source;
  return result;
}
}

Json signature(std::string encoded) {
  Json result;
  std::string error;
  if (!JsonParser(encoded).parse(result, error)) throw std::logic_error("Selection signature: " + error);
  normalize(result);
  return result;
}

bool near(double a, double b, double tolerance) {
  return a == b || std::abs(a - b) <= tolerance * .01 * std::max({std::abs(a), std::abs(b), 1e-9});
}

bool color_near(Color a, Color b, double tolerance) {
  const auto x = color_coordinates(a);
  const auto y = color_coordinates(b);
  return 100 * std::hypot(x[0] - y[0], x[1] - y[1], x[2] - y[2]) <= tolerance + 1e-9 &&
         100 * std::abs(x[3] - y[3]) <= tolerance + 1e-9;
}

bool equivalent(const Json& a, const Json& b, double tolerance) {
  if (a.kind != b.kind) return false;
  switch (a.kind) {
    case Json::Kind::null: return true;
    case Json::Kind::boolean: return a.boolean == b.boolean;
    case Json::Kind::number: return near(a.number, b.number, tolerance);
    case Json::Kind::string: return a.string == b.string;
    case Json::Kind::array:
      if (a.array.size() != b.array.size()) return false;
      for (std::size_t i = 0; i < a.array.size(); ++i)
        if (!equivalent(a.array[i], b.array[i], tolerance)) return false;
      return true;
    case Json::Kind::object:
      if (const auto* x = a.member("$color")) {
        const auto* y = b.member("$color");
        if (!y || x->array.size() != 4 || y->array.size() != 4) return false;
        const auto delta = [&](std::size_t i) { return x->array[i].number - y->array[i].number; };
        return 100 * std::hypot(delta(0), delta(1), delta(2)) <= tolerance + 1e-9 &&
               100 * std::abs(delta(3)) <= tolerance + 1e-9;
      }
      if (a.object.size() != b.object.size()) return false;
      for (const auto& [key, value] : a.object) {
        const auto* other = b.member(key);
        if (!other || !equivalent(value, *other, tolerance)) return false;
      }
      return true;
  }
  return false;
}

Json entry_projection(const Json& entry, SimilarProperty property) {
  if (property == SimilarProperty::appearance || property == SimilarProperty::style_tags) return entry;
  if (property == SimilarProperty::fill_color || property == SimilarProperty::stroke_color ||
      property == SimilarProperty::fill_stroke_color) {
    Json result;
    result.kind = Json::Kind::object;
    // A gradient's dormant solid color and brush colors do not describe its ramp.
    for (const auto* key : {"material", "path_length_material"})
      if (const auto* material = entry.member(key)) result.object[key] = palette(*material);
    if (const auto* material = entry.member("material"))
      if (const auto* pattern = material->member("pattern"))
        if (const auto* source = pattern->member("source")) result.object["pattern_source"] = *source;
    return result;
  }
  Json result;
  result.kind = Json::Kind::object;
  for (const auto& [key, value] : entry.object) {
    const bool paint = key == "color" || key == "material" || key == "path_length_material" || key.starts_with("path_material.");
    const bool stroke = (key.starts_with("stroke.") || key.starts_with("stroke_") || key.starts_with("brush_") ||
                         key.starts_with("dash_") || key == "miter_limit") && key != "stroke_width" && key != "stroke.width";
    if (((property == SimilarProperty::fill_paint || property == SimilarProperty::stroke_paint) && paint) ||
        (property == SimilarProperty::stroke_style && stroke)) result.object[key] = value;
  }
  return result;
}

bool text_formatting_near(const TextIntent& a, const TextIntent& b, double tolerance) {
  const auto font_match = [&](const FontRequest& x, const FontRequest& y) {
    return x.family == y.family && x.style == y.style && near(x.weight, y.weight, tolerance) && near(x.stretch, y.stretch, tolerance);
  };
  const auto values_match = [&](const TextTypographyValues& x, const TextTypographyValues& y) {
    if (x.size() != y.size()) return false;
    for (const auto& [key, value] : x) {
      const auto found = y.find(key);
      if (found == y.end() || value.index() != found->second.index()) return false;
      if (const auto* number = std::get_if<double>(&value)) {
        if (!near(*number, std::get<double>(found->second), tolerance)) return false;
      } else if (value != found->second) return false;
    }
    return true;
  };
  if (!font_match(a.font, b.font) || !near(a.size, b.size, tolerance) || !near(a.tracking, b.tracking, tolerance) ||
      !near(a.leading, b.leading, tolerance) || a.alignment != b.alignment || !values_match(a.typography, b.typography) ||
      a.spans.size() != b.spans.size()) return false;
  for (std::size_t i = 0; i < a.spans.size(); ++i) {
    const auto& x = a.spans[i].style; const auto& y = b.spans[i].style;
    if (!font_match(x.font ? x.font->resolve(a.font) : a.font, y.font ? y.font->resolve(b.font) : b.font) ||
        !near(x.size.value_or(a.size), y.size.value_or(b.size), tolerance) || !values_match(x.typography, y.typography) ||
        x.color.has_value() != y.color.has_value() || x.glyph_transform.has_value() != y.glyph_transform.has_value()) return false;
    if (x.color && !color_near(*x.color, *y.color, tolerance)) return false;
    if (x.glyph_transform) for (std::size_t j = 0; j < x.glyph_transform->size(); ++j)
      if (!near((*x.glyph_transform)[j], (*y.glyph_transform)[j], tolerance)) return false;
  }
  return true;
}
} // namespace vecto::core::semantic_detail
