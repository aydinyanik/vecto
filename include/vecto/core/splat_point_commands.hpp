#pragma once
// Point commands of a Gaussian Splat object (gaussian-splats.md section 12): selecting its points,
// deleting the selected ones and meshing them (or all of them) into a glTF mesh object.
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

class EditorCore;
struct GaussianSplatSource;
struct ImageIntent;
struct ImagePixels;
class SplatMeshJob;

// The Mesh job as the inspector shows it.
struct SplatMeshProgress final {
  bool running{};
  Uuid owner;            // the Gaussian Splat being meshed
  std::string message;   // the running stage, then the result or the failure
  double fraction{};
};

// Owned by Editor as `splat_points`; borrows the owning Editor, which outlives it.
class SplatPointCommands final {
 public:
  explicit SplatPointCommands(EditorCore& editor) noexcept;
  ~SplatPointCommands();
  SplatPointCommands(const SplatPointCommands&) = delete;
  SplatPointCommands& operator=(const SplatPointCommands&) = delete;

  // --- Selection: transient session state like a Motion Tracker's selected tracks. It is not in
  // the document and not undoable, and it ends when the object shows another capture.

  // The selected points of `owner`: ascending indices into the capture it shows. Empty when
  // another object holds the selection or the capture changed since.
  [[nodiscard]] std::span<const std::uint32_t> selected(const Uuid& owner) const;
  // Replaces, adds to or toggles the selection with `points` (indices into the shown capture, any
  // order). Toggle adds them, or removes them when every one is already selected, as the Node
  // tool's Ctrl marquee does for anchors. Other gestures are refused.
  ActionResult select(const Uuid& owner, std::vector<std::uint32_t> points, SelectionGesture gesture);
  // The same with the points the object shows inside a box of its own space (the file's space,
  // like the crop box): `minimum` and `maximum` corners. For scripts; the canvas marquee selects
  // what is drawn inside it.
  ActionResult select_box(const Uuid& owner, const std::array<double, 3>& minimum, const std::array<double, 3>& maximum,
                          SelectionGesture gesture);
  void clear_selection() noexcept;
  // Changes whenever the selection does (the canvas overlay's cache key).
  [[nodiscard]] std::uint64_t selection_revision() const noexcept { return selection_revision_; }

  // --- Delete: one "Delete Points" undo step. The points join the object's deleted set
  // (GaussianSplatIntent::deleted); the linked file is not changed.
  ActionResult delete_selected(const Uuid& owner);

  // --- Mesh: a background job that reconstructs a surface (screened Poisson) from the selected
  // points of `owner`, or from all the points it shows when none is selected or `all` is set, and
  // writes it as a .glb into the saved document's Bakes folder. Refuses with the reason when it
  // cannot start.
  ActionResult mesh(const Uuid& owner, bool all = false);
  [[nodiscard]] bool meshing() const noexcept;
  // Stops the job; nothing is placed.
  void stop_mesh();
  // Advances the job; true when `progress()` changed. The desktop calls it from a timer.
  bool poll();
  [[nodiscard]] const SplatMeshProgress& progress() const noexcept { return progress_; }
  // The written mesh while it waits to be read (none otherwise): the desktop reads it as a glTF
  // reference and calls `place_mesh`, or `fail_mesh` with the reader's error. Placing is the one
  // "Mesh Points" undo step: a glTF reference named "Mesh" on the splat object's artboard, lying
  // exactly on its points. The splat object stays selected, so the next part can be selected and
  // meshed at once. An open edit refuses and the mesh keeps waiting.
  [[nodiscard]] std::optional<std::filesystem::path> mesh_file() const;
  ActionResult place_mesh(ImageIntent reference, std::shared_ptr<const ImagePixels> pixels);
  void fail_mesh(const std::string& message);

 private:
  [[nodiscard]] bool mesh_inputs_kept() const;
  void end_mesh();
  void finish_mesh(std::string message);

  EditorCore& editor_;

  Uuid selection_owner_;
  std::weak_ptr<const GaussianSplatSource> selection_capture_;
  std::vector<std::uint32_t> selection_;
  std::uint64_t selection_revision_{};

  std::unique_ptr<SplatMeshJob> mesh_job_;
  std::filesystem::path mesh_file_;
  Uuid mesh_document_;
  std::uint64_t mesh_generation_{};
  std::weak_ptr<const GaussianSplatSource> mesh_capture_;
  std::size_t mesh_points_{};
  std::size_t mesh_triangles_{};
  double mesh_seconds_{};
  SplatMeshProgress progress_;
};

}  // namespace vecto::core
