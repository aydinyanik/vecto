#pragma once
#include "vecto/application/pdf_separations.hpp"

namespace vecto::renderer {

// CPU Skia coverage of PDF plan paths for the Separations Preview: the same geometry
// the PDF writer draws (skia_pdf_geometry.hpp), anti-aliased into 8-bit masks.
[[nodiscard]] application::PdfCoverageRasterizer pdf_coverage_rasterizer();

}  // namespace vecto::renderer
