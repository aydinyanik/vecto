#pragma once
#include "vecto/application/output.hpp"
#include "vecto/application/pdf_export.hpp"
#include "vecto/application/pdf_separations.hpp"
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::renderer { class OutputRenderer; }

namespace vecto::application {

// One artboard's plates for the Separations Preview, compiled exactly as PDF export
// compiles the page with the snapshot's PDF settings. An RGB PDF setting has no
// plates, so it previews as "CMYK · Preserve inks and overprint".
struct SeparationPreview final {
  SeparationPlates plates;
  SeparationColor color;
  core::Uuid artboard;
  core::Rect board_rect;       // Board-space area the plates cover, bleed included.
  double points_per_unit{};    // Page points per board unit.
  core::PdfColorMode mode{core::PdfColorMode::cmyk};
  bool rgb_setting{};          // The render setting itself exports RGB.
  std::string output_condition;  // CMYK output profile; empty: uncalibrated CMYK.
  std::vector<PdfFinding> findings;

  // Ink amounts (0-1) of every plate at a board-space point; empty outside the page.
  [[nodiscard]] std::vector<float> inks_at(core::Point board) const;
};

// Worker-only: evaluates the snapshot's artboard, compiles its PDF page and renders its
// plates at about `pixels_per_unit` pixels per board unit (lowered to the plate limit).
// Raster fallbacks render no finer than the plates. Throws on cancellation and errors.
[[nodiscard]] SeparationPreview render_separation_preview(renderer::OutputRenderer& output,
    OutputSnapshot snapshot, double pixels_per_unit, std::stop_token stop);
// The same on a dedicated output thread with its own renderer; blocks until done.
[[nodiscard]] SeparationPreview render_separation_preview(OutputSnapshot snapshot, double pixels_per_unit);

}  // namespace vecto::application
