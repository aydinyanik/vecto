#pragma once
#include "product_canvas_path_tracer.hpp"
#include <cstddef>
#include <optional>
namespace vecto::ui::windows {
class FilamentLayerController final {
 public:
  // `notice` receives non-fatal layer notes (e.g. displacement detail limited by memory) once
  // when they appear or change; `report` receives errors.
  FilamentLayerController(renderer::NativeCompositionPresenter&,std::function<void(bool)>,std::function<void(const std::string&)> report,
      std::function<void(const std::string&)> notice={});
  // Non-presenting: builds bodies for the playback cache fill (playback_layer_fill.hpp)
  // without touching a presenter. Its body builds never wait for the GPU: a particle draw
  // still in work makes the body provisional and it is built again until it settles.
  // `budget_bytes` bounds its render targets like the viewport controller's budget.
  FilamentLayerController(std::function<void(bool)> refresh,
      std::function<void(const std::string&)> report, std::size_t budget_bytes);
  ~FilamentLayerController();
  const core::EvaluatedScene& frame(const core::EvaluatedScene&,const core::Document&,std::span<const PathTracerController::ArtboardView>);
  // The owner activates this layer only after a complete replacement is ready.
  void activate();
  bool ready(const core::EvaluatedScene&, bool settled = true) const;
  std::string message() const;
  // The bodies adopted so far; valid until the next frame() or event-loop pass.
  [[nodiscard]] renderer::Layer3DDrawProvider provider() const noexcept;
  // The last frame() or a later render pass reported an error.
  [[nodiscard]] bool failed() const noexcept;
  // Every layer the last frame() kept has its whole, current body: none is deferred,
  // building or refining (particles still simulating count as refining). Unlike ready(),
  // layers without a view (hidden boards) do not count. A layer that waits for another
  // frame() call (its children, its previous build or its particles were not ready) is
  // not settled: call frame() again after the refresh callback ran.
  [[nodiscard]] bool settled() const;
  // Counts render passes, body rounds and finished preparations: a changing value means
  // the bodies still make progress.
  [[nodiscard]] std::uint64_t steps() const noexcept;
  // The next frame() builds every body again, whatever the layer revisions say: frames
  // of different cache lanes may carry equal revision counters for different content.
  void restart();
  // Paused, the controller starts no render pass or body round on this thread; passes
  // already with the layer renderer finish there and are taken up after resuming.
  void set_paused(bool paused) noexcept;
  // Diagnostics (VECTO_PLAYBACK_FILL_TRACE): the bytes the canvas device's 3D render ledger
  // holds for every 3D Layer renderer and particle simulation of the process, in total and
  // for body and particle buffers. Empty without a canvas GPU context.
  struct LedgerBytes final {
    std::size_t total{};
    std::size_t bodies{};
  };
  [[nodiscard]] static std::optional<LedgerBytes> ledger_bytes();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
