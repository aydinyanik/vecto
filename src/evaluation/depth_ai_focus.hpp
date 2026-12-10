#pragma once
// Depth of Field reading a Depth (AI) Field: the analysis frame at an evaluated frame, as
// camera distance pixels, and as the one-image scene the FX draws its depth from. The
// scene is built directly, because capturing the source would run the FX on its own
// object again when the FX sits on the video the Field reads.
#include "vecto/core/image_intent.hpp"
#include <memory>
#include <optional>
#include <stop_token>
namespace vecto::core {
class Document;
struct EvaluatedScene;
struct FieldIntent;

struct DepthAiFocusSample final {
  std::shared_ptr<const ImagePixels> pixels;  // Distance values; null until analyzed.
  const ImageIntent* image{};                 // The Field's source.
  bool pending{};                             // The analysis has not reached this frame yet.
};
// `images` supplies a still's pixels. With `wait`, blocks until the frame is analyzed
// or `stop` is requested.
// `shown` is the frame the picture draws, when known: while the decoder catches up that is an
// older frame than the clock says, and depth must match the picture or moved edges stay sharp.
[[nodiscard]] DepthAiFocusSample depth_ai_focus_sample(const Document&, const FieldIntent&, double frame,
                                                       const ImagePixelResolver& images, bool wait,
                                                       const ImagePixels* shown = nullptr,
                                                       std::stop_token stop = {});
// The same pixels and placement give the same scene, so the FX cache stays valid.
[[nodiscard]] std::shared_ptr<const EvaluatedScene> depth_ai_focus_scene(const Document&, const DepthAiFocusSample&);
// The source second a video shows at an evaluated frame; 0 for a still; nullopt outside the clip.
[[nodiscard]] std::optional<double> depth_ai_source_seconds(const Document&, const ImageIntent&, double frame);
} // namespace vecto::core
