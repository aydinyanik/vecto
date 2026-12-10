#pragma once
#include <QtCore/QJsonObject>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// Stage 12b: `storyboard_pdf` (job, no document change): a board's shot cards as a PDF at an
// absolute path, through the Print Storyboard dialog's writer.
[[nodiscard]] QJsonObject storyboard_pdf(vecto::core::EditorServices&, const QJsonObject& params);
}  // namespace vecto_desktop::automation
