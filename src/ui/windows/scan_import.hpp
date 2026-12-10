#pragma once
// File › Import Scans… (docs/features/painting-and-animation.md Stage 12a).

#include "vecto/core/editor_services.hpp"

class QWidget;

namespace vecto::ui::windows {

// Picks scan files, orders them by the last number in each name, asks for the timing
// (Expose On N, or From File Numbers), prepares every scan on worker threads with a
// cancellable progress dialog and creates the scanned Drawing Layer as one undo step.
// True when a layer was created.
bool import_scans(core::EditorServices& editor, QWidget* parent);

}  // namespace vecto::ui::windows
