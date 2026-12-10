#include "preview_memory.hpp"
#include "render_budget.hpp"
#include <algorithm>

namespace vecto::solid {
PreviewAdmission preview_memory_admission(const RenderBudget& budget,std::span<const PreviewRaster> rasters) {
  // Keep half of each allowance for replacement overlap (a new film is allocated
  // before the old one is released), source textures and backend scratch. Film
  // channel layouts fit within 256 B/px with denoising (guides, filter images and
  // copies) and 160 B/px without; the shared CPU OIDN device reserves 256 MiB plus
  // host passes, only for denoised films. Actual reservations still enforce usage.
  const bool denoise=std::ranges::any_of(rasters,&PreviewRaster::denoise);
  const std::size_t oidn=denoise ? 256ULL<<20 : 0;
  const auto film_limit=budget.limit(RenderAllocation::films);
  const std::size_t film_room=film_limit>oidn ? film_limit-oidn : film_limit/2;
  std::size_t films{},bodies{},textures{};
  unsigned ring_width{},ring_height{};
  for (const auto& raster:rasters) {
    const auto pixels=std::size_t(raster.width)*raster.height;
    films+=pixels*raster.films*(raster.denoise ? 256 : 160);
    bodies+=pixels*raster.body_bytes_per_pixel;
    // Host and device mip chains, including visible/receiver prefixes.
    textures+=pixels*raster.films*128;
    ring_width=std::max(ring_width,raster.width);ring_height=std::max(ring_height,raster.height);
  }
  // Shared ring/snapshots and bounded host handoffs use cropped extents too.
  const auto staging=std::size_t(ring_width)*ring_height*13*8;
  PreviewAdmission result{films+bodies+textures+staging+oidn,budget.total()/2,false};
  // The default ledger partitions its classes; a device-sized one is a single
  // pool, where the class checks reduce to the total.
  result.fits=result.required<=result.available && films<=film_room/2 &&
      bodies<=budget.limit(RenderAllocation::bodies)/2 && textures<=budget.limit(RenderAllocation::textures)/2 &&
      staging<=budget.limit(RenderAllocation::staging)/2;
  return result;
}
}
