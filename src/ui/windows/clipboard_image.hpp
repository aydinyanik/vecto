#pragma once

#include "image_link_job.hpp"
#include <QtCore/QString>

class QMimeData;

namespace vecto::ui::windows {

// Reads the clipboard here, on the UI thread, because QMimeData is not thread-safe. Returns the
// step that makes the durable linked source on the job's worker, or an empty step with `error`
// when the clipboard holds no usable image.
//
// Clipboard images need a durable linked source: runtime originals are retained by undo, while
// saved documents retain the source locator and digest.
[[nodiscard]] ImageLinkJob::SourceStep clipboard_image_source(const QMimeData& mime, QString& error);

}  // namespace vecto::ui::windows
