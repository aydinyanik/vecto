#pragma once
#include "../../renderer/skia_scene_draw.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/editor_types.hpp"
#include <memory>
#include <optional>
#include <string>

namespace vecto::ui::windows {
// Output-resolution playback cache (Full Frames, Output resolution): renders the
// active artboard's frames with the export pipeline (application::evaluate_output,
// path tracer, renderer::OutputRenderer) on the cache workers and one output GPU
// thread, so Output can deliver them without rendering again.
class PlaybackOutputFrames final {
 public:
  explicit PlaybackOutputFrames(core::EditorServices&);
  ~PlaybackOutputFrames();
  PlaybackOutputFrames(const PlaybackOutputFrames&) = delete;
  PlaybackOutputFrames& operator=(const PlaybackOutputFrames&) = delete;
  // UI thread. Empty: Canvas Zoom frames (setting off). Display-only when Output cannot
  // capture the document (live physics, unresolved media) and for a document with 3D while
  // the viewport's path tracer is off: the canvas cache renders those.
  [[nodiscard]] std::optional<renderer::PlaybackOutputTarget> target();
  // UI thread: the viewport's path tracer toggle. Off (the default), frames of a document
  // with 3D come from the viewport's renderer instead of path-traced output frames, which
  // take seconds each at a 3D Layer's Samples.
  void set_path_tracing(bool enabled) noexcept { path_tracing_ = enabled; }
  // UI thread, from the canvas cache idle tick: starts frames the range still needs.
  void service();
 private:
  struct Shared;
  core::EditorServices& editor_;
  std::shared_ptr<Shared> shared_;
  bool path_tracing_{};
};
// UI thread, at capture: lets an export of `snapshot` reuse output-resolution cache
// frames of the same revision, board and pixel grid (never SVG/PDF, which are vectors).
void attach_playback_output_frames(const core::EditorServices&, application::OutputSnapshot&);
// Worker: the captured frame's cached Final working pixels, if resident in RAM.
[[nodiscard]] std::shared_ptr<const core::PlaybackPixels> cached_output_frame(
    const application::OutputSnapshot&, std::int64_t frame);
}  // namespace vecto::ui::windows
