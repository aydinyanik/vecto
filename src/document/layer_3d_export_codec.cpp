#include "layer_3d_export_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/layer_3d_export.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <string>

namespace vecto::core {
namespace {
void write_number(std::ostream& stream, double value) {
  std::array<char, 32> buffer{};
  const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), std::isfinite(value) ? value : 0.).ptr;
  stream.write(buffer.data(), end - buffer.data());
}
}  // namespace

void read_layer_3d_export(const Json& value, Layer3DExportSettings& output) {
  if (value.kind != Json::Kind::object) return;
  for (const auto& field : layer_3d_export_fields()) {
    const auto* member = value.member(field.key);
    if (!member) continue;
    std::optional<Layer3DExportValue> read;
    if (field.type == Layer3DExportType::flag && member->kind == Json::Kind::boolean) read = member->boolean;
    if (field.type == Layer3DExportType::number && member->kind == Json::Kind::number) read = member->number;
    if (field.type == Layer3DExportType::choice && member->kind == Json::Kind::string) read = member->string;
    if (!read) continue;
    // The preset is stored with the Up Axis and Unit it chose: restore it without applying it.
    if (field.key == "preset") {
      const auto choices = layer_3d_export_choices(field.id);
      for (std::size_t index = 0; index < choices.size(); ++index)
        if (choices[index] == member->string) output.preset = static_cast<Layer3DExportPreset>(index);
      continue;
    }
    const auto preset = output.preset;
    (void)set_layer_3d_export_value(output, field.id, *read);
    output.preset = preset;
  }
}

void write_layer_3d_export(std::ostream& stream, const Layer3DExportSettings& settings) {
  if (settings == Layer3DExportSettings{}) return;
  stream << ",\"export\":{";
  bool first = true;
  for (const auto& field : layer_3d_export_fields()) {
    const auto value = layer_3d_export_value(settings, field.id);
    if (!value) continue;
    if (!first) stream << ',';
    first = false;
    stream << '"' << field.key << "\":";
    if (const auto* flag = std::get_if<bool>(&*value)) stream << (*flag ? "true" : "false");
    else if (const auto* number = std::get_if<double>(&*value)) write_number(stream, *number);
    else stream << '"' << std::get<std::string>(*value) << '"';
  }
  stream << '}';
}
}  // namespace vecto::core
