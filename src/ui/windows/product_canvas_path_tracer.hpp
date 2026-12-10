#pragma once
// The canvas's 3D path tracer (docs/features/solids-3d.md). Off by default; transient
// per-canvas preview state, never document intent. While on, each adopted frame is
// gathered by a pointer scan and handed to the render worker without waiting; finished
// frames reach the presenter's traced layer and are re-presented without redrawing
// the scene. The tracer never touches the evaluator or blocks the UI thread.
#include "../../renderer/native_composition_presenter.hpp"
#include "path_tracer_representation.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/spatial.hpp"
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::ui::windows {
class PathTracerController final {
 public:
  // The traced artboard as the canvas shows it.
  struct View final {
    core::Uuid artboard;
    core::CameraView camera;          // Navigation view when active, else the output camera.
    core::AffineTransform board_to_world;
    core::CanvasProjection projection;
    unsigned physical_width{}, physical_height{};
  };
  struct ArtboardView final {
    core::Uuid artboard;
    std::optional<View> view; // Empty when hidden or no camera is available.
    std::string error;
  };
  // `refresh(scene_changed)` runs on the UI thread after a traced frame reached the
  // presenter's layer; `scene_changed` asks for a scene submission (cards of newly
  // traced solids are hidden), otherwise a presentation-only refresh suffices.
  // `report` receives each new error for the status line. `memory_full` receives a
  // warning once when rendering stops because films exceed the memory budget.
  PathTracerController(renderer::NativeCompositionPresenter& presenter,
                       std::function<void(bool scene_changed)> refresh,
                       std::function<void(const std::string&)> report,
                       std::function<void(const std::string&)> memory_full);
  ~PathTracerController();
  PathTracerController(const PathTracerController&) = delete;
  PathTracerController& operator=(const PathTracerController&) = delete;
  // Canvas-only preview quality from the 3D rail's cogwheel; never document intent and
  // never used by final renders. `sample_limit` 0 keeps each 3D Layer's own Samples;
  // `resolution_divisor` 1, 2 or 4 traces at full, half or quarter resolution.
  struct Preview final {
    unsigned sample_limit{};
    unsigned resolution_divisor{1};
    friend bool operator==(const Preview&, const Preview&) = default;
  };
  [[nodiscard]] Preview preview() const noexcept;
  void set_preview(Preview);
  // Built with the path tracer (VECTO_HAS_SOLID_RENDER).
  [[nodiscard]] static bool supported() noexcept;
  [[nodiscard]] bool enabled() const noexcept;
  void set_enabled(bool enabled);
  // GPU memory freed up after a pressure wait: layers stopped for memory retry now.
  void memory_freed();
  // On frame adoption: gathers and submits when the frame or view changed, and returns
  // the scene to present, suppressing cards of solid occurrences already represented
   // by a usable trace. Availability and camera failures are supplied per artboard.
  [[nodiscard]] const core::EvaluatedScene& frame(const core::EvaluatedScene& scene, const core::Document& sampled,
      std::span<const ArtboardView> views);
  // The tracer's error, else its status; empty while off.
  [[nodiscard]] std::string message() const;
  [[nodiscard]] bool failed() const;
  [[nodiscard]] bool ready(const core::EvaluatedScene&, bool settled = true) const;
  [[nodiscard]] std::string readiness(const core::EvaluatedScene&) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
