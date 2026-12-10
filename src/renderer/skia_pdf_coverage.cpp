#include "skia_pdf_coverage.hpp"
#include "skia_pdf_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkRect.h"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <cmath>

namespace vecto::renderer {

application::PdfCoverageRasterizer pdf_coverage_rasterizer() {
  return [](const core::CanonicalPath& path, const application::pdf::Stroke* stroke,
            const core::AffineTransform& to_pixels, std::uint32_t width, std::uint32_t height) {
    application::PdfCoverageMask mask;
    auto geometry = pdf_path_geometry(path, stroke);
    if (!geometry) return mask;
    const auto matrix = pdf_matrix(to_pixels);
    const SkRect local = geometry->style.getStyle() == SkPaint::kFill_Style
        ? geometry->path.getBounds()
        : geometry->style.computeFastStrokeBounds(geometry->path.getBounds(), nullptr);
    SkRect device = matrix.mapRect(local);
    if (!device.intersect(SkRect::MakeWH(static_cast<float>(width), static_cast<float>(height)))) return mask;
    const SkIRect area = device.roundOut();
    if (area.isEmpty()) return mask;
    mask.x = area.left();
    mask.y = area.top();
    mask.width = static_cast<std::uint32_t>(area.width());
    mask.height = static_cast<std::uint32_t>(area.height());
    mask.alpha.assign(static_cast<std::size_t>(mask.width) * mask.height, 0);
    const auto info = SkImageInfo::MakeA8(area.width(), area.height());
    auto canvas = SkCanvas::MakeRasterDirect(info, mask.alpha.data(), mask.width);
    if (!canvas) {
      mask.alpha.clear();
      return mask;
    }
    canvas->translate(static_cast<float>(-mask.x), static_cast<float>(-mask.y));
    canvas->concat(matrix);
    geometry->style.setAntiAlias(true);
    geometry->style.setColor(SK_ColorBLACK);
    canvas->drawPath(geometry->path, geometry->style);
    return mask;
  };
}

}  // namespace vecto::renderer
