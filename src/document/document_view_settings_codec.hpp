#pragma once

#include <ostream>
#include <string>

namespace vecto::core {
struct Json;
struct DocumentViewSettings;
struct MaterialPreviewViewSettings;

bool read_document_view_settings(const Json* value, DocumentViewSettings& output, std::string& error);
// Writes the 3D Preview's view settings as one JSON object.
void write_material_preview_view_settings(std::ostream& stream, const MaterialPreviewViewSettings& settings);
}  // namespace vecto::core
