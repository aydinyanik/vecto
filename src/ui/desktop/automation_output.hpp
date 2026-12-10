#pragma once
#include "vecto/core/automation_output.hpp"
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-017: render settings of explicit artboards with the desktop's named presets (`output_describe`), and
// their edits/local history (`output_edit`) on the editor thread. Delivery jobs are in automation_export.
[[nodiscard]] QJsonObject describe_output(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] QJsonObject output_edit(const QJsonObject& params, vecto::core::EditorServices&);
// The `export` request (kind, artboard, setting, path, frames, capture-only preset fields, overwrite).
[[nodiscard]] vecto::core::OutputExportRequest export_request(const QJsonObject& params);
[[nodiscard]] QJsonObject preset_json(const vecto::core::RasterExportPreset&);
}  // namespace vecto_desktop::automation
