#pragma once

#include "vecto/core/editor_types.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

namespace vecto::application { struct OutputSnapshot; }

namespace vecto::ui::windows {

// The Thumbnail.png a Save writes into the project, for Explorer and file browsers:
// the active artboard at the current frame through the Final Output path (3D
// included), fitted to 512 pixels. Renders run on an owned output worker.
class DocumentThumbnails final {
 public:
  using Capture = std::shared_ptr<const application::OutputSnapshot>;

  DocumentThumbnails();
  ~DocumentThumbnails();
  DocumentThumbnails(const DocumentThumbnails&) = delete;
  DocumentThumbnails& operator=(const DocumentThumbnails&) = delete;

  // UI thread, together with the save snapshot. Null when the artboard cannot be
  // captured (for example live physics); the save then keeps the previous thumbnail.
  [[nodiscard]] static Capture capture(core::EditorServices&);

  // Any thread. PNG bytes of `capture`, or, when it is null, fails or takes longer than
  // `budget`, the thumbnail already stored in `previous` (empty when it has none).
  [[nodiscard]] std::string render(Capture capture, const std::filesystem::path& previous,
                                   std::chrono::milliseconds budget = std::chrono::seconds(3));

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace vecto::ui::windows
