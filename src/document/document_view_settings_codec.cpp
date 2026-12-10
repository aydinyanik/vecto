#include "document_view_settings_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/document_view_settings.hpp"

#include <array>
#include <charconv>
#include <cmath>

namespace vecto::core {
namespace {
bool read_keys(const Json& object, std::string_view name, std::set<std::string>& output,
               std::string& error) {
  const auto* keys = object.member(name);
  if (!keys) return true;
  error = "Object Manager " + std::string(name) + " must be an array of nonempty strings";
  if (keys->kind != Json::Kind::array) return false;
  for (const auto& key : keys->array) {
    if (key.kind != Json::Kind::string || key.string.empty()) return false;
    output.insert(key.string);
  }
  error.clear();
  return true;
}

void write_string(std::ostream& stream, std::string_view text) {
  stream << '"';
  for (const unsigned char character : text) {
    if (character == '"' || character == '\\') {
      stream << '\\' << character;
    } else if (character < 0x20) {
      constexpr char kHex[] = "0123456789abcdef";
      stream << "\\u00" << kHex[character >> 4] << kHex[character & 15];
    } else {
      stream << character;
    }
  }
  stream << '"';
}

void write_number(std::ostream& stream, double value) {
  std::array<char, 32> buffer{};
  const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), std::isfinite(value) ? value : 0.).ptr;
  stream.write(buffer.data(), end - buffer.data());
}

bool read_material_preview(const Json& value, MaterialPreviewViewSettings& output, std::string& error) {
  error = "material_preview must be an object of strings and finite numbers";
  if (value.kind != Json::Kind::object) return false;
  const auto text = [&](std::string_view name, std::string& field) {
    const auto* member = value.member(name);
    if (!member) return true;
    if (member->kind != Json::Kind::string) return false;
    field = member->string;
    return true;
  };
  const auto number = [&](std::string_view name, double& field) {
    const auto* member = value.member(name);
    if (!member) return true;
    if (member->kind != Json::Kind::number || !std::isfinite(member->number)) return false;
    field = member->number;
    return true;
  };
  bool ok = text("material", output.material) && text("mesh", output.mesh) && text("mesh_file", output.mesh_file) &&
            text("display", output.display) && text("environment", output.environment) &&
            text("renderer", output.renderer) && number("tiling", output.tiling) &&
            number("dicing_rate", output.dicing_rate) &&
            number("yaw", output.yaw) && number("elevation", output.elevation) &&
            number("distance", output.distance) && number("environment_angle", output.environment_angle);
  if (const auto* target = value.member("target"); ok && target) {
    ok = target->kind == Json::Kind::array && target->array.size() == 3;
    for (std::size_t axis = 0; ok && axis < 3; ++axis) {
      const auto& coordinate = target->array[axis];
      ok = coordinate.kind == Json::Kind::number && std::isfinite(coordinate.number);
      if (ok) output.target[axis] = coordinate.number;
    }
  }
  if (ok) error.clear();
  return ok;
}
}  // namespace

void write_material_preview_view_settings(std::ostream& stream, const MaterialPreviewViewSettings& settings) {
  const auto text = [&](std::string_view name, std::string_view value, bool first = false) {
    stream << (first ? "" : ", ");
    write_string(stream, name);
    stream << ": ";
    write_string(stream, value);
  };
  const auto number = [&](std::string_view name, double value) {
    stream << ", ";
    write_string(stream, name);
    stream << ": ";
    write_number(stream, value);
  };
  stream << '{';
  text("material", settings.material, true);
  text("mesh", settings.mesh);
  text("mesh_file", settings.mesh_file);
  text("display", settings.display);
  text("environment", settings.environment);
  text("renderer", settings.renderer);
  number("tiling", settings.tiling);
  number("dicing_rate", settings.dicing_rate);
  number("yaw", settings.yaw);
  number("elevation", settings.elevation);
  number("distance", settings.distance);
  number("environment_angle", settings.environment_angle);
  stream << ", \"target\": [";
  for (std::size_t axis = 0; axis < 3; ++axis) {
    if (axis) stream << ", ";
    write_number(stream, settings.target[axis]);
  }
  stream << "]}";
}

bool read_document_view_settings(const Json* value, DocumentViewSettings& output, std::string& error) {
  if (!value) return true;
  if (value->kind != Json::Kind::object) {
    error = "view_settings must be an object";
    return false;
  }
  if (const auto* background = value->member("transparency_background")) {
    if (background->kind != Json::Kind::string ||
        !(output.transparency_background = parse_transparency_background(background->string))) {
      error = "unsupported transparency_background";
      return false;
    }
  }
  if (const auto* preview = value->member("material_preview")) {
    MaterialPreviewViewSettings settings;
    if (!read_material_preview(*preview, settings, error)) return false;
    output.material_preview = std::move(settings);
  }
  const auto* manager = value->member("object_manager");
  if (!manager) return true;
  if (manager->kind != Json::Kind::object) {
    error = "object_manager must be an object";
    return false;
  }
  return read_keys(*manager, "collapsed_rows", output.object_manager.collapsed_rows, error) &&
         read_keys(*manager, "collapsed_tags", output.object_manager.collapsed_tags, error);
}
}  // namespace vecto::core
