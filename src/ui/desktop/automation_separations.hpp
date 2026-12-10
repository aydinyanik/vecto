#pragma once
#include <QtCore/QJsonObject>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// `output_separations` (job, no document change): an artboard's printing plates as the
// Separations Preview computes them (docs/features/pdf-export.md section 5), with ink
// coverage per plate, optional inks at a board point and optional grayscale plate PNGs.
[[nodiscard]] QJsonObject output_separations(vecto::core::EditorServices&, const QJsonObject& params);
}  // namespace vecto_desktop::automation
