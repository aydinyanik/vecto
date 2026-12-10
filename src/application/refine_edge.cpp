#include "vecto/application/refine_edge.hpp"

#include "smart_pixel_selection_internal.hpp"

#include <algorithm>
#include <stdexcept>

namespace vecto::application {

RefineEdgeOutcome refine_edge(const RefineEdgeInput& input, const core::RefineEdgeMatteSolver& solver,
                              std::stop_token stop) {
  if (input.selection.empty()) throw std::runtime_error("Refine Edge needs an active pixel selection");
  const auto brush = input.add.empty() ? input.erase : input.add;
  const auto rect = core::refine_edge_domain(input.selection, brush, input.settings, input.layer_domain);
  if (rect.empty()) throw std::runtime_error("The selection lies outside the layer");
  core::check_pixel_selection_work(rect, stop);
  const auto count = std::size_t(rect.width) * std::size_t(rect.height);
  std::vector<std::uint8_t> rgba(count * 4);
  detail::for_each_layer_pixel_parallel(input.layer, rect, 64, stop, [&](int x, int y, const std::array<std::uint8_t, 4>& pixel) {
    const auto index = (std::size_t(y - rect.y) * std::size_t(rect.width) + std::size_t(x - rect.x)) * 4;
    std::copy(pixel.begin(), pixel.end(), rgba.begin() + std::ptrdiff_t(index));
  });
  const auto trimap = core::refine_edge_trimap(rect, input.selection, rgba, input.add, input.erase, input.settings, stop);
  const bool decontaminate = input.output == core::RefineEdgeOutput::paint_layer && input.settings.decontaminate > 0;
  core::RefineEdgeMatteResult solved;
  if (std::ranges::find(trimap, core::kTrimapUnknown) != trimap.end()) {
    if (!solver) throw std::runtime_error("Refine Edge needs the GPU, which is unavailable here");
    solved = solver({rect.width, rect.height, rgba, trimap, decontaminate}, stop);
    core::check_pixel_selection_work(rect, stop);
    if (!solved.error.empty()) throw std::runtime_error(solved.error);
    if (solved.alpha.size() != count) throw std::runtime_error("Refine Edge received no matte");
  } else {
    solved.alpha.assign(count, 0);
  }
  RefineEdgeOutcome outcome;
  outcome.mask = core::finish_refine_edge(rect, input.selection, trimap, solved.alpha, input.settings, stop);
  switch (input.output) {
    case core::RefineEdgeOutput::selection:
      break;
    case core::RefineEdgeOutput::paint_layer:
      outcome.pixels = core::refine_edge_layer_pixels(input.layer, outcome.mask, rect, solved.foreground,
                                                      decontaminate ? input.settings.decontaminate : 0, stop);
      break;
    case core::RefineEdgeOutput::mask:
    case core::RefineEdgeOutput::paint_field:
      outcome.field = core::pixel_mask_paint_field(outcome.mask, input.layer.density, stop);
      break;
  }
  return outcome;
}

}  // namespace vecto::application
