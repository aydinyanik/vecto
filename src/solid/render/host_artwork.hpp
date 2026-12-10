#pragma once
// Host copies of artwork planes for renderers without the GPU interop (the CPU
// renderer, a CUDA device other than the presenter's, and Final output). The same
// conversion as the presenter-artwork kernels (shading_kernel.cu solid_artwork/
// solid_artwork_level).
#include "scene.hpp"
#include "vecto/core/rendering_space.hpp"
#include <array>
#include <span>

namespace vecto::solid {
// Builds a CanvasTexture level chain from untagged linear Rec.709 premultiplied rows
// (row 0 on top), converted into `space`. Values stay radiometric: HDR and signed
// wide-gamut colour is kept (the bounce-0 foreground and catcher terms composite it
// exactly; material scattering clamps its own reflectance), only coverage is clamped
// to [0,1] and non-finite texels become transparent. Mips are 2x2 boxes down to 1x1.
class HostArtworkLevels final {
 public:
  HostArtworkLevels(unsigned width, unsigned height, core::RenderingSpace space,bool signed_prefix=false,bool source_values=false);
  // Rows y .. y + pixels.size() / width - 1 of the base level.
  void rows(unsigned y, std::span<const std::array<float,4>> pixels);
  // The chain (base level as delivered; undelivered rows stay transparent).
  [[nodiscard]] std::vector<Pixel> finish() &&;
 private:
  unsigned width_{}, height_{};
  bool signed_prefix_{};
  float matrix_[9]{};
  std::vector<Pixel> levels_;
};
// Whole-image convenience form of HostArtworkLevels.
[[nodiscard]] std::vector<Pixel> host_artwork_levels(std::span<const std::array<float,4>> rgba, unsigned width,
    unsigned height, core::RenderingSpace space);
}
