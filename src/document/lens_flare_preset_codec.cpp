#include "vecto/core/lens_flare_presets.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <sstream>

namespace {
using vecto::core::is_finite;
#include "serialization_json.hpp"
}

// Portable Lens Flare preset files (LF-3): versioned JSON named by the property
// tables, so every element, group and look value travels without a second schema.
namespace vecto::core {
namespace {
constexpr std::string_view kFormat = "vecto.lens_flare_presets";
constexpr int kVersion = 1;

std::string number_text(double value) {
  std::array<char, 64> buffer{};
  const auto encoded = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  return std::string(buffer.data(), encoded.ptr);
}

void write_string(std::ostream& out, std::string_view value) {
  out << '"';
  for (const char c : value) {
    if (c == '"' || c == '\\') {
      out << '\\' << c;
    } else if (static_cast<unsigned char>(c) < 0x20U) {
      constexpr std::string_view hex = "0123456789abcdef";
      out << "\\u00" << hex[(static_cast<unsigned char>(c) >> 4) & 0xF] << hex[static_cast<unsigned char>(c) & 0xF];
    } else {
      out << c;
    }
  }
  out << '"';
}

std::string_view member_of(std::string_view id) {
  constexpr std::string_view prefix = "lens_flare.";
  return id.substr(prefix.size());
}

void write_look(std::ostream& out, const LensFlarePatch& look) {
  out << "{";
  bool first = true;
  const auto key = [&](std::string_view name) {
    out << (first ? "" : ", ");
    first = false;
    write_string(out, name);
    out << ": ";
  };
  if (look.flicker_style) {
    key("flicker_style");
    write_string(out, lens_flare_enum_name(*look.flicker_style));
  }
  if (look.dirt_source) {
    key("dirt_source");
    write_string(out, lens_flare_enum_name(*look.dirt_source));
  }
  if (look.dirt_surface) {
    key("dirt_surface");
    write_string(out, lens_flare_enum_name(*look.dirt_surface));
  }
  if (look.surface_seed) {
    key("surface_seed");
    out << *look.surface_seed;
  }
  if (look.surface_scale) {
    key("surface_scale");
    out << number_text(*look.surface_scale);
  }
  for (const auto& p : lens_flare_properties())
    if (const auto& value = look.*p.patch) {
      key(member_of(p.id));
      out << number_text(*value);
    }
  out << "}";
}

void write_curve(std::ostream& out, const std::vector<SplineProfilePoint>& curve) {
  out << "[";
  for (std::size_t i = 0; i < curve.size(); ++i) {
    const auto& point = curve[i];
    out << (i ? ", " : "") << "[" << number_text(point.position) << ", " << number_text(point.value) << ", "
        << number_text(point.in_handle.x) << ", " << number_text(point.in_handle.y) << ", "
        << number_text(point.out_handle.x) << ", " << number_text(point.out_handle.y) << ", "
        << (point.tangents_linked ? "true" : "false") << "]";
  }
  out << "]";
}

void write_element(std::ostream& out, const LensFlareElement& element, const std::vector<LensFlareGroup>& groups) {
  out << "{\"kind\": ";
  write_string(out, lens_flare_enum_name(element.kind));
  out << ", \"name\": ";
  write_string(out, element.name);
  out << ", \"enabled\": " << (element.enabled ? "true" : "false");
  if (element.group)
    for (std::size_t i = 0; i < groups.size(); ++i)
      if (groups[i].id == *element.group) out << ", \"group\": " << i;
  for (const auto& p : lens_flare_element_properties()) {
    out << ", ";
    write_string(out, p.field);
    out << ": " << number_text(element.*p.member);
  }
  for (const auto& p : lens_flare_element_integers()) {
    out << ", ";
    write_string(out, p.field);
    out << ": " << element.*p.member;
  }
  out << ", \"color\": ";
  write_string(out, color_serialized(element.color));
  out << ", \"use_aperture\": " << (element.use_aperture ? "true" : "false");
  out << ", \"face_light\": " << (element.face_light ? "true" : "false");
  out << ", \"ramp\": [";
  for (std::size_t i = 0; i < element.ramp.size(); ++i) {
    const auto& stop = element.ramp[i];
    out << (i ? ", " : "") << "[" << number_text(stop.offset) << ", ";
    write_string(out, color_serialized(stop.color));
    // A stop's interpolation and midpoint follow only when either is not the default.
    if (stop.interpolation != GradientStopInterpolation::linear || stop.midpoint != 0.5) {
      out << ", ";
      write_string(out, std::string(gradient_stop_interpolation_name(stop.interpolation)));
      out << ", " << number_text(stop.midpoint);
    }
    out << "]";
  }
  out << "]";
  for (const auto& curve : lens_flare_curves()) {
    out << ", ";
    write_string(out, curve.field);
    out << ": ";
    write_curve(out, element.*curve.member);
  }
  out << "}";
}

void write_group(std::ostream& out, const LensFlareGroup& group) {
  out << "{\"name\": ";
  write_string(out, group.name);
  out << ", \"enabled\": " << (group.enabled ? "true" : "false");
  for (const auto& p : lens_flare_group_properties()) {
    out << ", ";
    write_string(out, p.field);
    out << ": " << number_text(group.*p.member);
  }
  out << ", \"tint\": ";
  write_string(out, color_serialized(group.tint));
  out << "}";
}

// Decoding: every known key must have the right type; unknown keys are ignored so a
// file written by a newer build of the same version still loads.
struct Reader final {
  std::string error;
  bool fail(std::string message) {
    if (error.empty()) error = std::move(message);
    return false;
  }
  bool text(const Json& object, std::string_view key, std::string& output, bool required = true) {
    const auto* value = object.member(key);
    if (!value) return !required || fail("missing \"" + std::string(key) + "\"");
    if (value->kind != Json::Kind::string) return fail("\"" + std::string(key) + "\" is not text");
    output = value->string;
    return true;
  }
  bool flag(const Json& object, std::string_view key, bool& output) {
    const auto* value = object.member(key);
    if (!value) return true;
    if (value->kind != Json::Kind::boolean) return fail("\"" + std::string(key) + "\" is not true or false");
    output = value->boolean;
    return true;
  }
  bool number(const Json& value, double& output) {
    if (value.kind != Json::Kind::number || !std::isfinite(value.number)) return fail("a value is not a number");
    output = value.number;
    return true;
  }
  bool color(const Json& value, Color& output) {
    if (value.kind != Json::Kind::string) return fail("a colour is not text");
    const auto parsed = parse_color_serialized(value.string);
    if (!parsed) return fail("invalid colour " + value.string);
    output = *parsed;
    return true;
  }
};

bool read_look(Reader& reader, const Json& look, LensFlarePatch& output) {
  if (look.kind != Json::Kind::object) return reader.fail("\"look\" is not an object");
  for (const auto& [key, value] : look.object) {
    if (key == "flicker_style") {
      const auto parsed = value.kind == Json::Kind::string
          ? parse_lens_flare_enum<LensFlareFlickerStyle>(value.string) : std::nullopt;
      if (!parsed) return reader.fail("invalid flicker_style");
      output.flicker_style = parsed;
      continue;
    }
    if (key == "dirt_source" || key == "dirt_surface") {
      if (value.kind != Json::Kind::string) return reader.fail("invalid " + key);
      if (key == "dirt_source") {
        output.dirt_source = parse_lens_flare_enum<LensFlareDirtSource>(value.string);
        if (!output.dirt_source || *output.dirt_source == LensFlareDirtSource::image)
          return reader.fail("invalid dirt_source");
      } else {
        output.dirt_surface = parse_lens_flare_enum<LensFlareSurface>(value.string);
        if (!output.dirt_surface) return reader.fail("invalid dirt_surface");
      }
      continue;
    }
    if (key == "surface_seed" || key == "surface_scale") {
      if (value.kind != Json::Kind::number) return reader.fail("invalid " + key);
      if (key == "surface_seed") {
        if (value.number != std::floor(value.number) || value.number < kLensFlareSurfaceSeedMin ||
            value.number > kLensFlareSurfaceSeedMax) return reader.fail("invalid surface_seed");
        output.surface_seed = std::int32_t(value.number);
      } else {
        if (value.number < kLensFlareSurfaceScaleMin || value.number > kLensFlareSurfaceScaleMax)
          return reader.fail("invalid surface_scale");
        output.surface_scale = value.number;
      }
      continue;
    }
    const auto* property = find_lens_flare_property("lens_flare." + key);
    if (!property) continue;
    if (!lens_flare_preset_owns(property->id)) return reader.fail("\"" + key + "\" is not a preset value");
    double number{};
    if (!reader.number(value, number)) return false;
    output.*property->patch = number;
  }
  return true;
}

bool read_curve(Reader& reader, const Json& curve, std::vector<SplineProfilePoint>& output) {
  if (curve.kind != Json::Kind::array || curve.array.size() > kLensFlareMaxCurvePoints)
    return reader.fail("a response curve is not a list of points");
  output.clear();
  for (const auto& item : curve.array) {
    if (item.kind != Json::Kind::array || item.array.size() != 7) return reader.fail("a curve point has 7 entries");
    std::array<double, 6> values{};
    for (std::size_t i = 0; i < values.size(); ++i)
      if (!reader.number(item.array[i], values[i])) return false;
    if (item.array[6].kind != Json::Kind::boolean) return reader.fail("a curve point's link is not true or false");
    SplineProfilePoint point;
    point.id = make_uuid_v7();
    point.position = values[0];
    point.value = values[1];
    point.in_handle = {values[2], values[3]};
    point.out_handle = {values[4], values[5]};
    point.tangents_linked = item.array[6].boolean;
    output.push_back(point);
  }
  return true;
}

bool read_element(Reader& reader, const Json& item, const std::vector<LensFlareGroup>& groups,
                  LensFlareElement& output) {
  if (item.kind != Json::Kind::object) return reader.fail("an element is not an object");
  std::string kind_name;
  if (!reader.text(item, "kind", kind_name)) return false;
  const auto kind = parse_lens_flare_enum<LensFlareElementKind>(kind_name);
  if (!kind) return reader.fail("unknown element kind " + kind_name);
  output = make_lens_flare_element(*kind);
  if (!reader.text(item, "name", output.name, false) || !reader.flag(item, "enabled", output.enabled) ||
      !reader.flag(item, "use_aperture", output.use_aperture) || !reader.flag(item, "face_light", output.face_light))
    return false;
  if (const auto* group = item.member("group")) {
    double ordinal{};
    if (!reader.number(*group, ordinal) || ordinal < 0 || std::floor(ordinal) != ordinal ||
        ordinal >= double(groups.size()))
      return reader.fail("an element names a missing group");
    output.group = groups[std::size_t(ordinal)].id;
  }
  for (const auto& p : lens_flare_element_properties())
    if (const auto* value = item.member(p.field))
      if (!reader.number(*value, output.*p.member)) return false;
  for (const auto& p : lens_flare_element_integers())
    if (const auto* value = item.member(p.field)) {
      double number{};
      if (!reader.number(*value, number) || std::floor(number) != number || number < p.minimum || number > p.maximum)
        return reader.fail("\"" + std::string(p.field) + "\" is not a whole number in range");
      output.*p.member = std::int32_t(number);
    }
  if (const auto* color = item.member("color"))
    if (!reader.color(*color, output.color)) return false;
  if (const auto* ramp = item.member("ramp")) {
    if (ramp->kind != Json::Kind::array || ramp->array.size() > kLensFlareMaxRampStops)
      return reader.fail("a ramp is not a list of stops");
    output.ramp.clear();  // the file's ramp replaces the kind's default one
    for (const auto& stop : ramp->array) {
      if (stop.kind != Json::Kind::array || (stop.array.size() != 2 && stop.array.size() != 4))
        return reader.fail("a ramp stop is [offset, colour] or [offset, colour, interpolation, midpoint]");
      GradientStop parsed{make_uuid_v7(), 0., {}};
      if (!reader.number(stop.array[0], parsed.offset) || !reader.color(stop.array[1], parsed.color)) return false;
      if (stop.array.size() == 4) {
        const auto& name = stop.array[2];
        const auto interpolation = name.kind == Json::Kind::string
            ? parse_gradient_stop_interpolation(name.string) : std::nullopt;
        if (!interpolation) return reader.fail("a ramp stop interpolation is not linear, smooth, ease_in, ease_out or sharp");
        parsed.interpolation = *interpolation;
        if (!reader.number(stop.array[3], parsed.midpoint)) return false;
        if (parsed.midpoint < kGradientMidpointMinimum || parsed.midpoint > kGradientMidpointMaximum)
          return reader.fail("a ramp stop midpoint is outside 0.05 to 0.95");
      }
      output.ramp.push_back(parsed);
    }
  }
  for (const auto& curve : lens_flare_curves())
    if (const auto* value = item.member(curve.field))
      if (!read_curve(reader, *value, output.*curve.member)) return false;
  return true;
}

bool read_group(Reader& reader, const Json& item, LensFlareGroup& output) {
  if (item.kind != Json::Kind::object) return reader.fail("a group is not an object");
  output = make_lens_flare_group("Group");
  if (!reader.text(item, "name", output.name, false) || !reader.flag(item, "enabled", output.enabled)) return false;
  for (const auto& p : lens_flare_group_properties())
    if (const auto* value = item.member(p.field))
      if (!reader.number(*value, output.*p.member)) return false;
  if (const auto* tint = item.member("tint"))
    if (!reader.color(*tint, output.tint)) return false;
  return true;
}

bool read_preset(Reader& reader, const Json& item, LensFlarePreset& output) {
  if (item.kind != Json::Kind::object) return reader.fail("a preset is not an object");
  std::string id;
  if (!reader.text(item, "id", id, false) || !reader.text(item, "name", output.name) ||
      !reader.text(item, "category", output.category))
    return false;
  // A user preset keeps its identity across export and import; anything else is new.
  output.id = is_uuid_v7(id) ? id : make_uuid_v7().text();
  if (const auto* tags = item.member("tags")) {
    if (tags->kind != Json::Kind::array) return reader.fail("\"tags\" is not a list");
    for (const auto& tag : tags->array) {
      if (tag.kind != Json::Kind::string) return reader.fail("a tag is not text");
      output.tags.push_back(tag.string);
    }
  }
  if (const auto* look = item.member("look"))
    if (!read_look(reader, *look, output.values.look)) return false;
  if (const auto* groups = item.member("groups")) {
    if (groups->kind != Json::Kind::array || groups->array.size() > kLensFlareMaxGroups)
      return reader.fail("\"groups\" is not a list of at most 16 groups");
    for (const auto& group : groups->array)
      if (!read_group(reader, group, output.values.groups.emplace_back())) return false;
  }
  const auto* elements = item.member("elements");
  if (!elements || elements->kind != Json::Kind::array || elements->array.empty() ||
      elements->array.size() > kLensFlareMaxElements)
    return reader.fail("\"elements\" is not a list of 1 to 32 elements");
  for (const auto& element : elements->array)
    if (!read_element(reader, element, output.values.groups, output.values.elements.emplace_back())) return false;
  if (!valid_lens_flare_preset(output)) return reader.fail("preset \"" + output.name + "\" has invalid values");
  return true;
}
} // namespace

std::string encode_lens_flare_presets(std::span<const LensFlarePreset> presets) {
  std::ostringstream out;
  out << "{\n  \"format\": ";
  write_string(out, kFormat);
  out << ",\n  \"version\": " << kVersion << ",\n  \"presets\": [";
  for (std::size_t i = 0; i < presets.size(); ++i) {
    const auto& preset = presets[i];
    out << (i ? ",\n" : "\n") << "    {\"id\": ";
    write_string(out, preset.id);
    out << ", \"name\": ";
    write_string(out, preset.name);
    out << ", \"category\": ";
    write_string(out, preset.category);
    out << ", \"tags\": [";
    for (std::size_t t = 0; t < preset.tags.size(); ++t) {
      out << (t ? ", " : "");
      write_string(out, preset.tags[t]);
    }
    out << "],\n     \"look\": ";
    write_look(out, preset.values.look);
    out << ",\n     \"groups\": [";
    for (std::size_t g = 0; g < preset.values.groups.size(); ++g) {
      out << (g ? ",\n       " : "\n       ");
      write_group(out, preset.values.groups[g]);
    }
    out << "],\n     \"elements\": [";
    for (std::size_t e = 0; e < preset.values.elements.size(); ++e) {
      out << (e ? ",\n       " : "\n       ");
      write_element(out, preset.values.elements[e], preset.values.groups);
    }
    out << "]}";
  }
  out << "\n  ]\n}\n";
  return out.str();
}

LensFlarePresetDecode decode_lens_flare_presets(std::string_view bytes) {
  LensFlarePresetDecode result;
  if (bytes.size() > kLensFlarePresetFileLimit) {
    result.error = "The preset file is larger than 8 MB";
    return result;
  }
  Json root;
  std::string error;
  if (!JsonParser(bytes).parse(root, error)) {
    result.error = "Not a Lens Flare preset file: " + error;
    return result;
  }
  const auto* format = root.member("format");
  const auto* version = root.member("version");
  if (root.kind != Json::Kind::object || !format || format->kind != Json::Kind::string || format->string != kFormat) {
    result.error = "Not a Lens Flare preset file";
    return result;
  }
  if (!version || version->kind != Json::Kind::number || version->number < 1 || version->number > kVersion ||
      std::floor(version->number) != version->number) {
    result.error = "The preset file needs a newer Vecto (format version " +
        (version && version->kind == Json::Kind::number ? number_text(version->number) : std::string("?")) + ")";
    return result;
  }
  const auto* presets = root.member("presets");
  if (!presets || presets->kind != Json::Kind::array || presets->array.size() > kLensFlareMaxUserPresets) {
    result.error = "The preset file holds no list of at most 256 presets";
    return result;
  }
  Reader reader;
  for (const auto& item : presets->array) {
    LensFlarePreset preset;
    if (!read_preset(reader, item, preset)) {
      result.presets.clear();
      result.error = reader.error.empty() ? "Invalid preset" : reader.error;
      return result;
    }
    result.presets.push_back(std::move(preset));
  }
  return result;
}
} // namespace vecto::core
