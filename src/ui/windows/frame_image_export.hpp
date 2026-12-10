#pragma once

#include "vecto/core/editor_types.hpp"

#include <QtCore/QString>

#include <functional>
#include <memory>

class QWidget;

namespace vecto::ui::windows {

// Canvas "Save Image…": one artboard at the current frame, rendered through the
// Output pipeline as PNG with the artboard's own size, background and bit depth.
// Only a save location is asked; the render runs on an owned output worker.
class FrameImageExport final {
 public:
  FrameImageExport(core::EditorServices&, QWidget* parent, std::function<void(QString)> status,
                   std::function<void(QString)> failed);
  ~FrameImageExport();
  FrameImageExport(const FrameImageExport&) = delete;
  FrameImageExport& operator=(const FrameImageExport&) = delete;

  // Suggests "<document>_<artboard>_<frame>.png" from the saved document path.
  void save(const core::Uuid& artboard, const QString& document_path);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto::ui::windows
