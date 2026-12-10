#pragma once
#include "particles_3d_state.hpp"
#include "include/core/SkRefCnt.h"
#include <array>
#include <span>
#include <string>
#include <vector>
class GrDirectContext;
class SkSurface;
namespace vecto::renderer::particles3d {
// The Sprites of the textured looks, in look order, each look's Sprites contiguous (looks with
// equal Sprites share one range): look word 2066 holds the first slot of a look's range plus
// one, and the atlas header lists the slots in this order.
[[nodiscard]] std::vector<const core::Particle3DLookSprite*> sprite_slots(const core::Particle3DFrame&);
// The first slot of `look`'s range in `slots`, or slots.size() without one.
[[nodiscard]] std::size_t sprite_first_slot(std::span<const core::Particle3DLookSprite* const> slots,const core::Particle3DLook& look);
// Edge classes 8, 16 … 1024 texels: one sampled image array each (tiles.comp binding 10).
inline constexpr std::uint32_t kSpriteClasses=8;
// Every frame of the Sprites of one edge class, one layer each, with all mip levels.
struct SpriteImage final {
  VkDevice device{};
  VkImage image{};
  VkDeviceMemory memory{};
  VkImageView view{};
  std::shared_ptr<solid::RenderBudget::Reservation> reservation;
  SpriteImage() = default;
  SpriteImage(const SpriteImage&) = delete;
  SpriteImage& operator=(const SpriteImage&) = delete;
  ~SpriteImage();
  bool allocate(VulkanDevices,std::uint32_t edge,std::uint32_t layers,const std::shared_ptr<solid::RenderBudget>&);
};
// The slot headers sprite.glsl reads and the image of each edge class; classes without
// artwork share one transparent texel.
struct SpriteAtlas final {
  Buffer header;
  std::array<std::shared_ptr<SpriteImage>,kSpriteClasses> images;
};
// Mip-mapped Sprite atlas (particles-3d.md 8.3). Ganesh rasterizes every frame at every
// level (vector art stays crisp at each size), then the GPU copies the levels into the
// image of the frame's edge class, sampled with hardware trilinear filtering; no CPU
// readback. The edge gives one texel per target pixel of the largest footprint, so
// zooming rebuilds only across powers of two. Artwork rebuilds only when it changes;
// timing edits rewrite the small header.
class SpriteAtlases final {
 public:
  // The atlas for `frame`, recording its upload into `command`; an empty atlas without
  // textured looks. `pinned` keeps the rasterized surfaces alive until that submission
  // completes. Null when the atlas cannot be built; `diagnostic` says why.
  std::shared_ptr<SpriteAtlas> prepare(GrDirectContext&,VulkanDevices,VkCommandBuffer,const core::Particle3DFrame&,
      float raster_scale,const std::shared_ptr<solid::RenderBudget>&,std::vector<sk_sp<SkSurface>>& pinned,
      std::string& diagnostic);
  // The zeroed atlas header for frames without artwork, cleared in `command` before use.
  std::shared_ptr<SpriteAtlas> empty(VulkanDevices,VkCommandBuffer,const std::shared_ptr<solid::RenderBudget>&);
  // A submission that recorded `atlas` completed recording; its build may be reused.
  void submitted(const std::shared_ptr<SpriteAtlas>& atlas);
 private:
  struct Entry final {
    std::shared_ptr<const core::Particle3DSprite> sprite;
    std::uint32_t edge{};
  };
  std::vector<Entry> entries_, pending_entries_;
  // The transparent texel image, cleared in the command that first records it.
  std::shared_ptr<SpriteImage> blank(VulkanDevices,VkCommandBuffer,const std::shared_ptr<solid::RenderBudget>&);
  std::shared_ptr<SpriteAtlas> atlas_, pending_, empty_;
  std::shared_ptr<SpriteImage> blank_;
  bool blank_cleared_{};
};
} // namespace vecto::renderer::particles3d
