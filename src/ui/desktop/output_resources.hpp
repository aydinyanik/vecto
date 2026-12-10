#pragma once

#include "vecto/core/document_value_types.hpp"
#include <memory>
#include <span>
#include <stop_token>

namespace vecto::core { class Document; class Editor; }
namespace vecto::application { struct OutputSnapshot; }
namespace vecto::ui::desktop {
// Render bootstrap only: requires a QGuiApplication, but creates no widgets. The
// caller has already decoded/resolved the document and installed color adapters.
// Hydrates accepted resources in this private document before creating/evaluating
// its editor. Authored values, locks and source files are never edited or saved.
// Targets are resolved artboard IDs; their composition dependencies are included.
[[nodiscard]] std::unique_ptr<core::Editor> prepare_output_editor(core::Document,
    std::span<const core::Uuid> target_artboards, std::stop_token = {});
// Complete frozen text resources independently of bootstrap visibility/playhead.
// Call before admitting the snapshot to OutputQueueBudget or making a sequence.
void complete_output_fonts(application::OutputSnapshot&, std::stop_token = {});
} // namespace vecto::ui::desktop
