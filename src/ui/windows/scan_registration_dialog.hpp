#pragma once
// Register Scans… (docs/features/painting-and-animation.md Stage 12a).

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/editor_services.hpp"

class QWidget;

namespace vecto::ui::windows {

// Shows `layer`'s reference scan (the exposed drawing's, else the first), takes two
// clicks for the register marks and a Search Radius, then finds both marks in every
// other scan on worker threads and moves and turns those scans so the marks line up,
// as one undo step. Scans with a weak match are left unchanged and listed. True when
// placements were applied.
bool register_scans(core::EditorServices& editor, const core::Uuid& layer, QWidget* parent);

}  // namespace vecto::ui::windows
