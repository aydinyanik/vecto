#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; struct PaintEditRequest; struct PaintSampler; }
namespace vecto_desktop::automation {
// API-021: Paint Layer / Live Fill / Mask describe (reads), Paint Layer creation (`paint_create`) and paint, fill,
// pixel-selection, Live Fill and Mask edits (`paint_edit`, `mask_edit`) on the editor thread.
[[nodiscard]] QJsonObject describe_paint(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool paint_method(const QString& method);
[[nodiscard]] QJsonObject paint_mutation(const QString& method, const QJsonObject& params, vecto::core::EditorServices&);
// A `paint_edit` request's parameters (API-022 paints raster strokes into cels with them).
[[nodiscard]] vecto::core::PaintEditRequest paint_edit_request(const QJsonObject& params);
// The desktop renderers paint edits use (fill sampling; Rasterize Image and Content-Aware Fill's Sample All Layers).
[[nodiscard]] vecto::core::PaintSampler paint_sampler();
}  // namespace vecto_desktop::automation
