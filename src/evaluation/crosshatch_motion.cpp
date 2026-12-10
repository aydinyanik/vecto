#include "crosshatch_motion.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/optical_flow_analysis.hpp"
#include "vecto/core/video_time_map.hpp"
namespace vecto::core {
void bind_crosshatch_motion(const EvalContext& eval, const Document& document, Uuid owner,
    std::vector<EvaluatedStyleProgram>& styles) {
  const auto* image = document.raster.find_image(owner);
  for (auto& style : styles) for (auto& effect : style.effects) {
    if (effect.type != EffectType::crosshatch) continue;
    effect.crosshatch_motion.reset(); effect.crosshatch_image_bounds = {};
    if (!effect.enabled || effect.crosshatch.anchoring == CrosshatchAnchoring::object ||
        !image || !image->video || !image->video_source || image->width <= 0 || image->height <= 0 ||
        !eval.optical_flow) continue;
    const auto* board = document.owning_artboard(owner);
    const double fps = board ? board->timeline.fps : document.timeline().fps;
    if (!(fps > 0)) continue;
    const auto sample = video_time_sample(document, *image, eval.frame_of(document) / fps);
    if (!sample) continue;
    const std::uint8_t parts = effect.crosshatch.ink_color==CrosshatchInk::sample_image &&
        effect.crosshatch.anchoring==CrosshatchAnchoring::optical_flow ?
        std::uint8_t(kOpticalFlowInverse | kOpticalFlowForward) : kOpticalFlowInverse;
    effect.crosshatch_motion = eval.optical_flow(*image,
        optical_flow_analysis_key(*image, OpticalFlowAnalysisSettings{}, true), sample->source, parts);
    effect.crosshatch_image_bounds = {-image->width/2, -image->height/2, image->width, image->height};
  }
}
} // namespace vecto::core
