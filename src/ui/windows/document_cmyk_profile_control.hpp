#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/cmyk_conversion.hpp"

#include <QtWidgets/QComboBox>

#include <functional>

namespace vecto::ui::windows {

// Keeps cold UI-thread resolution synchronous with its document operation while
// compiling on the bounded Qt worker pool with modal preparation feedback.
[[nodiscard]] core::CmykConverterFactory make_desktop_cmyk_converter_factory();
// Reads a chosen ICC file into a document resource (bytes, never the path). The
// document CMYK profile must convert both ways (A2B and B2A LUTs). Throws
// std::runtime_error with the user-facing reason otherwise.
[[nodiscard]] core::IccProfileRef cmyk_icc_resource(const QString& path);

// ICC-008 document CMYK profile: every CMYK color refers to it. Choosing another
// profile (or none) asks whether inks follow: Convert keeps the appearance, Assign
// keeps the ink numbers. Both are one undoable document edit.
class DocumentCmykProfileControl final : public QComboBox {
 public:
  DocumentCmykProfileControl(core::EditorServices& editor, std::function<void(const core::ActionResult&)> applied,
                             QWidget* parent = nullptr);

  void refresh();

 private:
  void change(core::IccProfileRef profile);
  void choose();

  core::EditorServices& editor_;
  std::function<void(const core::ActionResult&)> applied_;
};

}  // namespace vecto::ui::windows
