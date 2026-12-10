#pragma once
// Production handoff (docs/features/painting-and-animation.md Stage 12d).

#include "vecto/core/editor_services.hpp"

#include <functional>

class QWidget;

namespace vecto::ui::windows {

class OutputPanel;

// File › Export Exposure Sheet…: the active artboard's Drawing Layer timing as a
// printable PDF, CSV or XDTS (by the chosen file type). True when a file was written.
bool export_exposure_sheet(core::EditorServices& editor, QWidget* parent);
// File › Export Layers and Cels…: each chosen layer as its own PNG sequence with alpha,
// or each exposed drawing once (with the exposure sheet as CSV beside them), queued in
// the Output panel that `output` opens.
void export_layers_and_cels(core::EditorServices& editor, QWidget* parent, const std::function<OutputPanel*()>& output);
// File › Add Review Burn-in: a Timecode Burn-in text (record timecode, shot and frame) at
// the artboard's lower left, for review movies; hide it for the final delivery.
bool add_review_burn_in(core::EditorServices& editor, QWidget* parent);

}  // namespace vecto::ui::windows
