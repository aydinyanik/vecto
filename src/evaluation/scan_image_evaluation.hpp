#pragma once
// Stream from Disk scans in hierarchy evaluation (docs/features/painting-and-animation.md
// Stage 12a, scan_image_evaluation.cpp).
#include "vecto/core/evaluator.hpp"
#include "draw_item_runs.hpp"

namespace vecto::core {

// Fills `item` for streamed `image` at `frame`: its resident pixels, else its preview
// (pending) while a background decode runs, waiting for the decode when `wait`. An
// interactive request first queues the scans of the neighbouring exposures of the
// owning Drawing Layer.
void sample_scan_image(const Document& document, const ImageIntent& image, double frame, bool wait,
                       DrawItem& item, bool& exact);
// The Drawing Layer's enabled Paper Cleanup on the items of its streamed scans. The
// layer applies it to its evaluated drawing, so a sampled change re-evaluates only the
// layer while the drawing's cached items are reused.
void apply_scan_cleanup(const Document& document, const DrawingSheetIntent& sheet, DrawItemRuns& items);

}  // namespace vecto::core
