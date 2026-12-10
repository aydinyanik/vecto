#include "ply_layout.hpp"

#include <optional>
#include <sstream>
#include <string>

namespace vecto::core::splat_ply {
namespace {

[[noreturn]] void refuse(const std::string& message) {
  throw GaussianSplatRefused(message);
}

std::optional<ScalarType> scalar_type(std::string_view name) {
  if (name == "char" || name == "int8") return ScalarType::int8;
  if (name == "uchar" || name == "uint8") return ScalarType::uint8;
  if (name == "short" || name == "int16") return ScalarType::int16;
  if (name == "ushort" || name == "uint16") return ScalarType::uint16;
  if (name == "int" || name == "int32") return ScalarType::int32;
  if (name == "uint" || name == "uint32") return ScalarType::uint32;
  if (name == "float" || name == "float32") return ScalarType::float32;
  if (name == "double" || name == "float64") return ScalarType::float64;
  return std::nullopt;
}

struct Element final {
  std::string name;
  std::size_t count{};
  std::size_t stride{};  // Bytes per binary record.
  std::size_t values{};  // Scalar properties (ASCII values per line).
  bool has_list{};
  std::vector<std::pair<std::string, Property>> properties;
};

std::size_t parse_count(const std::string& text) {
  std::size_t used = 0;
  unsigned long long value = 0;
  try {
    value = std::stoull(text, &used);
  } catch (const std::exception&) {
    refuse("The .ply header has an invalid element count");
  }
  if (used != text.size()) refuse("The .ply header has an invalid element count");
  return static_cast<std::size_t>(value);
}

std::string strip(std::string line) {
  if (!line.empty() && line.back() == '\r') line.pop_back();
  return line;
}


std::optional<Property> property_of(const Element& element, std::string_view name) {
  for (const auto& [property_name, property] : element.properties) {
    if (property_name == name) return property;
  }
  return std::nullopt;
}

Property require_float(const Element& element, std::string_view name) {
  const auto property = property_of(element, name);
  if (!property || property->type != ScalarType::float32) {
    refuse("The compressed .ply file is missing the float property \"" + std::string(name) + "\" of its " +
           element.name + " element");
  }
  return *property;
}

// The compressed layout (ply_layout.hpp): elements chunk, vertex and optional sh, in that
// order and adjacent, so one streaming pass reads them.
void parse_compressed(Layout& layout, const std::vector<Element>& elements, const Element& vertex) {
  if (layout.format != Format::binary_little_endian) refuse("Compressed .ply files must be binary little-endian");
  std::size_t position = 0;
  while (position < elements.size() && elements[position].name != "chunk") ++position;
  if (position == elements.size()) refuse("The compressed .ply file has no chunk element");
  if (position + 1 >= elements.size() || &elements[position + 1] != &vertex) {
    refuse("The compressed .ply file must store its vertex element right after its chunk element");
  }
  layout.skip_bytes = 0;
  for (std::size_t i = 0; i < position; ++i) {
    if (elements[i].has_list) refuse("The .ply file stores a variable-size element before its splats");
    layout.skip_bytes += elements[i].count * elements[i].stride;
  }
  const auto& chunk = elements[position];
  if (chunk.has_list) refuse("The compressed .ply chunk element has a list property");
  if (chunk.count != (vertex.count + 255) / 256) {
    refuse("The compressed .ply file has " + std::to_string(chunk.count) + " chunks for " +
           std::to_string(vertex.count) + " splats; 256 splats per chunk need " +
           std::to_string((vertex.count + 255) / 256));
  }
  layout.compressed = true;
  auto& packed = layout.packed;
  packed.chunks = chunk.count;
  packed.chunk_stride = chunk.stride;
  constexpr std::array<std::string_view, 12> ranges{"min_x", "min_y", "min_z", "max_x", "max_y", "max_z",
      "min_scale_x", "min_scale_y", "min_scale_z", "max_scale_x", "max_scale_y", "max_scale_z"};
  for (std::size_t i = 0; i < ranges.size(); ++i) packed.ranges[i] = require_float(chunk, ranges[i]);
  if (property_of(chunk, "min_r")) {
    constexpr std::array<std::string_view, 6> colour{"min_r", "min_g", "min_b", "max_r", "max_g", "max_b"};
    for (std::size_t i = 0; i < colour.size(); ++i) packed.colour[i] = require_float(chunk, colour[i]);
    packed.colour_ranges = true;
  }
  constexpr std::array<std::string_view, 4> words{"packed_position", "packed_rotation", "packed_scale",
                                                  "packed_color"};
  for (std::size_t i = 0; i < words.size(); ++i) {
    const auto property = property_of(vertex, words[i]);
    if (!property || property->type != ScalarType::uint32) {
      refuse("The compressed .ply file is missing the uint property \"" + std::string(words[i]) + "\"");
    }
    packed.packed[i] = *property;
  }

  layout.degree = 0;
  if (position + 2 < elements.size() && elements[position + 2].name == "sh") {
    const auto& sh = elements[position + 2];
    if (sh.count != vertex.count) refuse("The compressed .ply sh element does not match its splat count");
    if (sh.has_list) refuse("The compressed .ply sh element has a list property");
    const std::size_t count = sh.properties.size();
    switch (count) {
      case 9: layout.degree = 1; break;
      case 24: layout.degree = 2; break;
      case 45: layout.degree = 3; break;
      default:
        refuse("The compressed .ply sh element has " + std::to_string(count) +
               " properties; only 9, 24 or 45 (SH degree 1 to 3) are supported");
    }
    for (std::size_t i = 0; i < count; ++i) {
      const auto property = property_of(sh, "f_rest_" + std::to_string(i));
      if (!property || property->type != ScalarType::uint8) {
        refuse("The compressed .ply sh element is missing the uchar property \"f_rest_" + std::to_string(i) + "\"");
      }
      packed.sh.push_back(*property);
    }
    packed.sh_stride = sh.stride;
  }
}

}  // namespace

std::size_t scalar_bytes(ScalarType type) noexcept {
  switch (type) {
    case ScalarType::int8:
    case ScalarType::uint8: return 1;
    case ScalarType::int16:
    case ScalarType::uint16: return 2;
    case ScalarType::int32:
    case ScalarType::uint32:
    case ScalarType::float32: return 4;
    case ScalarType::float64: return 8;
  }
  return 0;
}

Layout parse_header(std::string_view header, const GaussianSplatLimits& limits) {
  std::istringstream lines{std::string(header)};
  std::string line;
  std::getline(lines, line);
  if (strip(line) != "ply") refuse("Not a .ply file");
  Layout layout;
  std::vector<Element> elements;
  bool format_seen = false;
  while (std::getline(lines, line)) {
    line = strip(line);
    std::istringstream words(line);
    std::string keyword;
    words >> keyword;
    if (keyword.empty() || keyword == "obj_info") continue;
    if (keyword == "comment") {
      // gsplat-style trainers mark captures trained with the antialiased rasterizer.
      if (line.find("SplatRenderMode: mip") != std::string::npos ||
          line.find("antialiased 1") != std::string::npos) {
        layout.antialiased = true;
      }
      continue;
    }
    if (keyword == "end_header") break;
    if (keyword == "format") {
      std::string format;
      words >> format;
      if (format == "binary_little_endian") {
        layout.format = Format::binary_little_endian;
      } else if (format == "binary_big_endian") {
        layout.format = Format::binary_big_endian;
      } else if (format == "ascii") {
        layout.format = Format::ascii;
      } else {
        refuse("Unknown .ply format \"" + format + "\"");
      }
      format_seen = true;
      continue;
    }
    if (keyword == "element") {
      Element element;
      std::string count;
      words >> element.name >> count;
      element.count = parse_count(count);
      elements.push_back(std::move(element));
      continue;
    }
    if (keyword == "property") {
      if (elements.empty()) refuse("The .ply header declares a property before any element");
      auto& element = elements.back();
      std::string type_name;
      words >> type_name;
      if (type_name == "list") {
        element.has_list = true;
        continue;
      }
      const auto type = scalar_type(type_name);
      if (!type) refuse("The .ply header uses an unknown property type \"" + type_name + "\"");
      std::string name;
      words >> name;
      const std::size_t offset = layout.format == Format::ascii ? element.values : element.stride;
      element.properties.push_back({name, Property{*type, offset}});
      element.stride += scalar_bytes(*type);
      ++element.values;
      continue;
    }
    refuse("The .ply header has an unknown line \"" + line + "\"");
  }
  if (!format_seen) refuse("The .ply header has no format line");

  const Element* vertex = nullptr;
  for (const auto& element : elements) {
    if (element.name == "vertex") {
      vertex = &element;
      break;
    }
    // ASCII stores one line per element whatever its lists; binary lists have no fixed size.
    if (layout.format == Format::ascii) {
      layout.skip_lines += element.count;
    } else {
      if (element.has_list) refuse("The .ply file stores a variable-size element before its vertices");
      layout.skip_bytes += element.count * element.stride;
    }
  }
  if (!vertex) refuse("The .ply file has no vertex element");
  if (vertex->has_list) refuse("The .ply vertex element has a list property; this is not a Gaussian Splat capture");
  if (vertex->count == 0) refuse("The .ply file contains no splats");
  if (vertex->count > limits.splats) {
    refuse("The capture has " + std::to_string(vertex->count) + " splats; the limit is " +
           std::to_string(limits.splats));
  }
  layout.count = vertex->count;
  layout.stride = layout.format == Format::ascii ? vertex->values : vertex->stride;

  const auto find = [&](const std::string& name) -> std::optional<Property> {
    for (const auto& [property_name, property] : vertex->properties) {
      if (property_name == name) return property;
    }
    return std::nullopt;
  };
  if (find("packed_position")) {
    parse_compressed(layout, elements, *vertex);
    return layout;
  }
  // The Deformable Beta reference format uses a beta kernel, not a Gaussian one.
  if (find("beta") || find("sh0_0")) {
    refuse("This capture uses the Deformable Beta kernel, not Gaussians; export it as a 3DGS .ply "
           "(gsplat or PlayCanvas layout) to place it");
  }
  const auto require = [&](const std::string& name) {
    const auto property = find(name);
    if (!property) refuse("The .ply file is missing the required property \"" + name + "\"");
    return *property;
  };
  layout.centre = {require("x"), require("y"), require("z")};
  layout.scale = {require("scale_0"), require("scale_1"), require("scale_2")};
  layout.rotation = {require("rot_0"), require("rot_1"), require("rot_2"), require("rot_3")};
  layout.opacity = require("opacity");
  layout.dc = {require("f_dc_0"), require("f_dc_1"), require("f_dc_2")};
  const auto nx = find("nx");
  const auto ny = find("ny");
  const auto nz = find("nz");
  if (nx && ny && nz) {
    layout.normals = true;
    layout.normal = {*nx, *ny, *nz};
  }

  std::size_t rest_count = 0;
  std::size_t lobe_values = 0;
  for (const auto& [name, property] : vertex->properties) {
    if (name.starts_with("f_rest_")) ++rest_count;
    if (name.starts_with("sb_params_")) ++lobe_values;
  }
  switch (rest_count) {
    case 0: layout.degree = 0; break;
    case 9: layout.degree = 1; break;
    case 24: layout.degree = 2; break;
    case 45: layout.degree = 3; break;
    case 72: layout.degree = 4; break;
    default:
      refuse("The .ply file has " + std::to_string(rest_count) +
             " f_rest properties; only 0, 9, 24, 45 or 72 (SH degree 0 to 4) are supported");
  }
  for (std::size_t i = 0; i < rest_count; ++i) {
    layout.rest.push_back(require("f_rest_" + std::to_string(i)));
  }
  if (lobe_values % 6 != 0 || lobe_values / 6 > kSplatMaximumLobes) {
    refuse("The .ply file has " + std::to_string(lobe_values) +
           " sb_params properties; spherical-beta colour needs six per lobe, at most " +
           std::to_string(kSplatMaximumLobes) + " lobes");
  }
  layout.lobes = static_cast<unsigned>(lobe_values / 6);
  for (std::size_t i = 0; i < lobe_values; ++i) {
    layout.lobe.push_back(require("sb_params_" + std::to_string(i)));
  }
  return layout;
}

}  // namespace vecto::core::splat_ply
