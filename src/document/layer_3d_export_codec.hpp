#pragma once

#include <ostream>

namespace vecto::core {
struct Json;
struct Layer3DExportSettings;

// The "export" object of a layers_3d record (File > Export 3D Layer settings). Every member is
// optional: a missing or unknown one keeps its default, so older files load unchanged and a
// newer file's unknown choice falls back instead of refusing the document.
void read_layer_3d_export(const Json& value, Layer3DExportSettings& output);
// Writes ",\"export\":{...}" when the settings differ from the defaults, else nothing.
void write_layer_3d_export(std::ostream& stream, const Layer3DExportSettings& settings);
}  // namespace vecto::core
