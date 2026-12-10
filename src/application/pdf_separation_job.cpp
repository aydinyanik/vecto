#include "pdf_separation_job.hpp"
#include "pdf_output_job.hpp"
#include "../renderer/skia_appearance_probe.hpp"
#include "../renderer/skia_output.hpp"
#include "../renderer/skia_pdf_coverage.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <thread>

namespace vecto::application {

std::vector<float> SeparationPreview::inks_at(core::Point board) const {
  return separation_inks_at(plates, {(board.x - board_rect.x) * points_per_unit,
                                     (board.y - board_rect.y) * points_per_unit});
}

SeparationPreview render_separation_preview(renderer::OutputRenderer& output, OutputSnapshot snapshot,
                                            double pixels_per_unit, std::stop_token stop) {
  if (!std::isfinite(pixels_per_unit) || pixels_per_unit <= 0)
    throw std::runtime_error("The separation preview scale is invalid");
  SeparationPreview preview;
  preview.artboard = snapshot.artboard;
  auto& pdf = snapshot.preset.pdf;
  preview.rgb_setting = !core::pdf_print_policy(pdf);
  if (preview.rgb_setting) {
    pdf.color = core::PdfColorMode::cmyk;
    pdf.standard = core::PdfStandard::none;
  }
  preview.mode = pdf.color;

  core::Document sampled;
  const auto scene = evaluate_output(snapshot, stop, renderer::make_appearance_renderer(), &sampled);
  const auto page = pdf_page_settings(snapshot, scene);
  const auto media = scene.artboard_bounds;
  if (!(media.width > 0) || !(media.height > 0)) throw std::runtime_error("The artboard has no area");
  // Bounded plate memory: lower the resolution of large boards.
  const double limit = static_cast<double>(kSeparationPixelLimit) * 0.98;
  const double scale = std::min(pixels_per_unit, std::sqrt(limit / (media.width * media.height)));
  const double pixels_per_point = scale / page.points_per_unit;
  // Rasterized effects need no more detail than the plates show.
  pdf.raster_ppi = std::clamp(std::min(pdf.raster_ppi, pixels_per_point * 72.0), 36.0, 2400.0);

  const auto setup = pdf_color_setup(snapshot);
  PdfPageStats stats;
  const auto plan = compile_pdf_page(scene, page, setup, pdf_output_rasterizer(output),
                                     pdf_output_fill_rasterizer(output), preview.findings, stats, stop);
  preview.color.output = setup.output_converter;
  if (setup.cmyk_source && !setup.preserve_cmyk_numbers)
    preview.color.source = core::resolve_cmyk_converter(setup.cmyk_source);
  preview.color.rgb_profile = setup.rgb_profile;
  if (setup.cmyk_output) {
    preview.output_condition = setup.cmyk_output->description.empty() ? std::string("Custom CMYK profile")
                                                                     : setup.cmyk_output->description;
  }
  preview.plates = render_pdf_separations(plan, preview.color, pixels_per_point,
                                          renderer::pdf_coverage_rasterizer(), stop);
  const auto* board = snapshot.document.find_artboard(snapshot.artboard);
  const auto bleed = board ? board->settings.bleed : decltype(board->settings.bleed){};
  preview.board_rect = {-bleed.left, -bleed.top, media.width, media.height};
  preview.points_per_unit = page.points_per_unit;
  return preview;
}

SeparationPreview render_separation_preview(OutputSnapshot snapshot, double pixels_per_unit) {
  SeparationPreview preview;
  std::exception_ptr failure;
  {
    // The output renderer lives and dies on its own thread.
    std::jthread worker([&] {
      try {
        renderer::OutputRenderer output;
        preview = render_separation_preview(output, std::move(snapshot), pixels_per_unit, {});
      } catch (...) {
        failure = std::current_exception();
      }
    });
  }
  if (failure) std::rethrow_exception(failure);
  return preview;
}

}  // namespace vecto::application
