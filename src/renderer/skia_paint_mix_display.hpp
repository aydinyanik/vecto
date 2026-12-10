#pragma once
#include "vecto/core/paint_layer.hpp"
#include "include/core/SkPoint.h"
#include "include/core/SkRefCnt.h"
#include "include/gpu/ganesh/GrBackendSurface.h"

#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

class GrDirectContext;
class SkSurface;

namespace vecto::renderer::paint_mix {

// A GPU mixing stroke shown from the GPU. The mixer keeps two displayable
// copies of its working pages; a publication brings the copy no canvas reads
// up to date and hands out handles (core::PaintTile::Revision::gpu) instead of
// reading pixels back. A canvas context on the same VkDevice draws from the
// newest copy into its own tile slots (draw_gpu_pixels), so nothing crosses
// to the CPU until the stroke ends. Each side touches a copy only while the
// other cannot: the mixer writes only a copy no canvas reads, and a canvas
// reads only the newest copy, which the mixer finished writing.
class Display final : public std::enable_shared_from_this<Display> {
 public:
  static constexpr int kPageTiles = 4;  // the mixer's pages: 4 x 4 tiles laid out as on the layer

  // `device` identifies the mixer's GPU device; `context_mutex` guards the mixer context.
  Display(GrDirectContext* mixer, const void* device, std::mutex& context_mutex);
  ~Display();
  Display(const Display&) = delete;
  Display& operator=(const Display&) = delete;

  // Mixer side, with its context held.
  // Pixels of a tile (tile-local, inclusive) that the copies have yet to take.
  void changed(core::PaintTileKey key, const std::array<int, 4>& rect);
  // Brings the older copy up to date from the working pages; false while a
  // canvas still reads it.
  [[nodiscard]] bool update(const std::map<core::PaintTileKey, sk_sp<SkSurface>>& pages);
  [[nodiscard]] std::shared_ptr<const core::PaintTileGpuPixels> pixels(core::PaintTileKey key);
  // The stroke ended: its copies are freed once no canvas reads them.
  void retire();

  // Canvas side: the newest copy's page holding `key`, and the tile's pixel
  // origin in it; counted as read by `context` until release().
  struct Source { GrBackendTexture texture; SkIPoint cell; int copy{}; };
  [[nodiscard]] std::optional<Source> acquire(const GrDirectContext& context, core::PaintTileKey key);
  void release(int copy);
  [[nodiscard]] bool retired();

 private:
  struct Copy {
    std::map<core::PaintTileKey, std::pair<sk_sp<SkSurface>, GrBackendTexture>> pages;
    std::map<core::PaintTileKey, std::array<int, 4>> missing;  // per tile, inclusive
    int readers{};
  };
  void free_copies();  // with the mixer context held

  GrDirectContext* mixer_;
  const void* device_;
  std::mutex& context_mutex_;
  std::mutex mutex_;  // readers, newest_ and retired_; never held while taking context_mutex_
  std::array<Copy, 2> copies_;
  int newest_{-1};
  bool retired_{};
};

// Draws the GPU pixels that `tile` and its neighbours' facing edges carry
// (Revision::gpu) into one haloed atlas slot of `page` at `origin`, holding
// one pixel per 2^lod tile pixels as `format` stores it in the atlas. `rect`
// limits the tile's own pixels (slot pixels at `lod`, inclusive); none draws them all.
// Whether it drew any: pixels this context cannot read keep the slot's bytes.
bool draw_gpu_pixels(GrDirectContext& context, SkSurface& page, SkIPoint origin, int lod, core::PaintPixelFormat format,
                     const core::PaintTile& tile, const std::array<std::shared_ptr<const core::PaintTile>, 8>& neighbours,
                     const std::optional<std::array<int, 4>>& rect);
// Submits this frame's slot draws; each copy they read is released to the
// mixer once the GPU has run them.
void submit_gpu_pixels(GrDirectContext& context);

}  // namespace vecto::renderer::paint_mix
