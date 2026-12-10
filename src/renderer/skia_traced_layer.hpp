#pragma once
// Region handoff storage and the atomically adopted complete 3D Layer body.
// The presenter draws the body through the published scene program; refinements
// invalidate retained scene input independently of authored paint identity.
#include "vecto/core/document_value_types.hpp"
#include "skia_layer_3d_draw.hpp"
#include "include/core/SkRefCnt.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class GrDirectContext;
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct CanvasProjection; }
namespace vecto::renderer {
namespace linux_platform { class SolidPresentRing; }

// Owned by the canvas (UI thread only), shared with its presenter. Frames arrive
// either in a slot of a GPU interop ring (CUDA wrote it) or as host F16 pixels (CPU
// renderer, or a CUDA device other than the Vulkan device), which are uploaded into a
// texture. A frame covers `world` (workspace units), so canvas pan and zoom move a
// frame with the artwork until the next one arrives. Nothing here waits on the CPU
// for the GPU: replaced rings and textures are freed by Skia once their work is done.
//
// Ring slot life cycle: released -> offered (to the render worker) -> written (CUDA
// signalled `ready`) -> shown (Vulkan waited) -> released (Vulkan signalled
// `released`). A written slot that is superseded or not shown is consumed at once
// (wait + release). A lost slot (the worker failed mid-presentation) is never waited
// for nor offered again.
class TracedLayer final {
 public:
  TracedLayer();
  void set_memory_admission(std::function<std::shared_ptr<void>(std::size_t)>);
  [[nodiscard]] std::shared_ptr<void> prepared_allocation() const {return host_allocation_;}
  ~TracedLayer();
  TracedLayer(const TracedLayer&) = delete;
  TracedLayer& operator=(const TracedLayer&) = delete;

  // Makes `ring` (identified by `id`, never zero) current; a replaced ring is retired
  // once its shown frame is replaced and every slot the worker held came back.
  void set_ring(std::shared_ptr<linux_platform::SolidPresentRing> ring, std::uint64_t id);
  [[nodiscard]] std::uint64_t ring_id() const noexcept;
  [[nodiscard]] const std::shared_ptr<linux_platform::SolidPresentRing>& ring() const noexcept;
  // Released slots of the current ring, now marked offered to the worker.
  [[nodiscard]] std::vector<unsigned> take_offers();
  // Called (UI thread) whenever a slot of the current ring becomes released.
  void set_released_callback(std::function<void()>);
  // An offered slot came back unused.
  void revoked(std::uint64_t ring, unsigned slot);
  // CUDA wrote `slot` of `ring` and signalled its ready semaphore. With `show` false
  // (a stale or hidden frame) the slot is only consumed.
  void written(std::uint64_t ring, unsigned slot, unsigned width, unsigned height, core::Rect world,
               std::uint64_t generation, bool show);
  // The worker took `slot` but could not present it: its semaphores are unusable.
  void lost(std::uint64_t ring, unsigned slot);
  // Host path: `pixels` are width*height RGBA half floats, linear premultiplied.
  [[nodiscard]] bool upload(const std::uint16_t* pixels, unsigned width, unsigned height, core::Rect world,
                            std::uint64_t generation);
  // Stops showing frames until the next one; rings and their protocol continue.
  void hide() noexcept;
  [[nodiscard]] bool visible() const noexcept;
  // Generation of the usable image; a pending replacement does not change it.
  [[nodiscard]] std::uint64_t generation() const noexcept;

  // Validate a staged frame and record its wait before committing it. The controller
  // also calls this before committing card suppression and submitting the scene.
  [[nodiscard]] bool prepare(GrDirectContext&);
  [[nodiscard]] sk_sp<SkImage> prepared_image() const;
  void adopt_body(PreparedLayer3DBody);
  void adopt_bodies(std::vector<PreparedLayer3DBody>);
  void retire_body(const solid::LayerRenderKey&, std::uint64_t retirement);
  // Marks the adopted bodies repeatable (Layer3DDrawProvider::repeatable).
  void set_repeatable(bool repeatable) noexcept { repeatable_ = repeatable; }
  // The scene generation the adopted bodies are complete for, or nullopt while they are
  // being built (Layer3DDrawProvider::settled_scene). Once called, the provider reports it.
  void set_settled_scene(std::optional<std::uint64_t> scene) noexcept {
    reports_settlement_ = true;
    settled_scene_ = scene;
  }
  [[nodiscard]] Layer3DDrawProvider provider() const noexcept;
  // After recording/submitting composition: release replaced slots. Their release
  // submits work, so it must not steal a newly prepared frame's wait before its draw.
  void finish();
  // `scene` with the traced pixels composited over it at their place in `projection`.
  [[nodiscard]] sk_sp<SkShader> composite(sk_sp<SkShader> scene, const core::CanvasProjection& projection) const;

 private:
   std::vector<PreparedLayer3DBody> bodies_;
   std::uint64_t presentation_revision_{};
  bool repeatable_{};
  bool reports_settlement_{};
  std::optional<std::uint64_t> settled_scene_;
  enum class SlotState : std::uint8_t { released, offered, written, shown, lost };
  struct Ring final {
    std::shared_ptr<linux_platform::SolidPresentRing> ring;
    std::uint64_t id{};
    std::array<SlotState,3> states{};
  };
  struct Frame final {
    unsigned width{}, height{};
    core::Rect world{};
    std::uint64_t generation{};
  };
  struct SlotFrame final {
    std::uint64_t ring{};
    unsigned slot{};
    Frame frame;
  };
  Ring* find(std::uint64_t id) noexcept;
  void consume(Ring&, unsigned slot);
  void release(Ring&, unsigned slot);
  void collect() noexcept;
  std::vector<Ring> rings_; // back() is current
  std::optional<SlotFrame> pending_, shown_;
  std::vector<SlotFrame> replaced_;
  std::function<void()> released_;
  bool released_pending_{};
  sk_sp<SkSurface> host_surface_, host_staging_;
  sk_sp<SkImage> host_;
  std::function<std::shared_ptr<void>(std::size_t)> memory_admission_;
  std::shared_ptr<void> host_allocation_;
  bool host_shown_{}, hidden_{};
  Frame frame_;
};
}
