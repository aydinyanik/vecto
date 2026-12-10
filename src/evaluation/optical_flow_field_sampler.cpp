#include "optical_flow_field_sampler.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace vecto::core {
namespace {
double smoothstep(double edge0, double edge1, double value) noexcept {
  if (edge1 <= edge0) return value >= edge1 ? 1 : 0;
  const double t = std::clamp((value - edge0) / (edge1 - edge0), 0., 1.);
  return t * t * (3 - 2 * t);
}
} // namespace
PreparedOpticalFlowField prepare_optical_flow_field(const EvalContext& eval, const Document& document,
    AffineTransform owner_inverse, const FieldIntent& field, double frame) {
  PreparedOpticalFlowField result;
  result.settings = field.optical_flow;
  if (!field.image_reference) return result;
  const auto* image = document.raster.find_image(*field.image_reference);
  if (!image || !image->video || image->width <= 0 || image->height <= 0) return result;
  const auto world = document.world_matrix(image->id);
  const auto owner_world = inverse(owner_inverse);
  const auto image_inverse = world ? inverse(*world) : std::nullopt;
  if (!image_inverse || !owner_world) return result;
  result.owner_to_image = compose(*image_inverse, *owner_world);
  result.bounds = {-image->width / 2, -image->height / 2, image->width, image->height};
  result.valid = true;
  // FX maps rasterize at the analysis resolution, not a coarse procedural grid.
  const double cells = std::min(1., optical_flow_max_side(field.optical_flow_analysis.resolution) /
      std::max(image->width, image->height));
  const auto& m = result.owner_to_image;
  result.raster_density = {(std::abs(m.a) + std::abs(m.b)) * cells, (std::abs(m.c) + std::abs(m.d)) * cells};
  if (!eval.optical_flow || !image->video_source) return result;
  const auto* board = document.owning_artboard(image->id);
  const double fps = board ? board->timeline.fps : document.timeline().fps;
  if (!(fps > 0)) return result;
  const auto sample = video_time_sample(document, *image, frame / fps);
  if (!sample) return result;
  result.map = field.optical_flow.map != OpticalFlowMap::automatic ? field.optical_flow.map
      : eval.gather_fields ? OpticalFlowMap::inverse : OpticalFlowMap::forward;
  const bool accumulated = optical_flow_needs_accumulation(document, field);
  // Only the vectors this frame samples are decoded.
  const auto parts = field.optical_flow.mode != OpticalFlowMode::accumulated ? kOpticalFlowMotion
      : result.map == OpticalFlowMap::inverse ? kOpticalFlowInverse : kOpticalFlowForward;
  const auto grid = eval.optical_flow(*image, optical_flow_analysis_key(*image, field.optical_flow_analysis, accumulated),
      sample->source, parts);
  if (!grid || !grid->width || !grid->height) return result;
  result.grid = grid;
  // Cell -> image-local -> world -> owner-local, linear parts only.
  const double sx = image->width / double(grid->width), sy = image->height / double(grid->height);
  const auto to_owner = compose(owner_inverse, *world);
  result.cell_to_owner = {to_owner.a * sx, to_owner.b * sx, to_owner.c * sy, to_owner.d * sy};
  result.cell_source_pixels = std::sqrt(sx * sy);
  if (field.optical_flow.time_base == OpticalFlowTimeBase::timeline_frame && grid->source_frame_seconds > 0)
    result.time_scale = sample->velocity / fps / grid->source_frame_seconds;
  return result;
}
bool optical_flow_field_contains(const PreparedOpticalFlowField& field, Point position) noexcept {
  if (!field.valid || field.bounds.width <= 0 || field.bounds.height <= 0) return false;
  const auto local = transform_point(field.owner_to_image, position);
  const double u = (local.x - field.bounds.x) / field.bounds.width, v = (local.y - field.bounds.y) / field.bounds.height;
  return std::isfinite(u) && std::isfinite(v) && u >= 0 && u <= 1 && v >= 0 && v <= 1;
}
std::optional<OpticalFlowFieldSample> sample_optical_flow_field(const PreparedOpticalFlowField& field, Point position) noexcept {
  if (!field.valid || field.bounds.width <= 0 || field.bounds.height <= 0) return std::nullopt;
  const auto local = transform_point(field.owner_to_image, position);
  const double u = (local.x - field.bounds.x) / field.bounds.width, v = (local.y - field.bounds.y) / field.bounds.height;
  if (!std::isfinite(u) || !std::isfinite(v) || u < 0 || u > 1 || v < 0 || v > 1) return std::nullopt;
  OpticalFlowFieldSample sample;
  if (!field.grid) return sample;
  const auto& grid = *field.grid;
  const double gx = std::clamp(u * grid.width - .5, 0., double(grid.width - 1));
  const double gy = std::clamp(v * grid.height - .5, 0., double(grid.height - 1));
  const auto x0 = std::uint32_t(gx), y0 = std::uint32_t(gy);
  const auto x1 = std::min(x0 + 1, grid.width - 1), y1 = std::min(y0 + 1, grid.height - 1);
  const double fx = gx - x0, fy = gy - y0;
  const auto bilinear = [&](auto&& at) {
    return std::lerp(std::lerp(at(x0, y0), at(x1, y0), fx), std::lerp(at(x0, y1), at(x1, y1), fx), fy);
  };
  const auto index = [&](std::uint32_t x, std::uint32_t y) { return std::size_t(y) * grid.width + x; };
  const bool accumulated = field.settings.mode == OpticalFlowMode::accumulated;
  if (accumulated && !grid.has_accumulated()) return sample;
  const bool inverse = field.map == OpticalFlowMap::inverse;
  const auto& vectors = !accumulated ? grid.motion : inverse ? grid.inverse : grid.forward;
  const auto& confidence = !accumulated ? grid.confidence : inverse ? grid.inverse_confidence : grid.forward_confidence;
  const auto cells = std::size_t(grid.width) * grid.height;
  if (vectors.size() != cells * 2 || confidence.size() != cells) return sample;
  double dx = bilinear([&](auto x, auto y) { return double(vectors[index(x, y) * 2]); });
  double dy = bilinear([&](auto x, auto y) { return double(vectors[index(x, y) * 2 + 1]); });
  sample.confidence = bilinear([&](auto x, auto y) { return double(confidence[index(x, y)]); }) / 255;
  const auto& translation = accumulated ? grid.accumulated_translation : grid.translation;
  const auto& s = accumulated ? grid.accumulated_similarity : grid.similarity;
  if (field.settings.camera_motion == OpticalFlowCameraMotion::translation) {
    dx -= translation[0]; dy -= translation[1];
  } else if (field.settings.camera_motion == OpticalFlowCameraMotion::similarity) {
    const double X = gx + .5 - s[4], Y = gy + .5 - s[5];
    dx -= s[0] * X - s[1] * Y + s[2]; dy -= s[1] * X + s[0] * Y + s[3];
  }
  if (accumulated) {
    // Zero fades lost or revealed content back to its reference placement.
    if (field.settings.lost_content == OpticalFlowLostContent::zero) { dx *= sample.confidence; dy *= sample.confidence; }
  } else {
    dx *= field.time_scale; dy *= field.time_scale;
  }
  if (!accumulated && field.settings.deadzone > 0) {
    const double fade = smoothstep(field.settings.deadzone * .5, field.settings.deadzone,
        std::hypot(dx, dy) * field.cell_source_pixels);
    dx *= fade; dy *= fade;
  }
  const auto& m = field.cell_to_owner;
  const double gain = field.settings.gain;
  sample.motion = {gain * (m[0] * dx + m[2] * dy), gain * (m[1] * dx + m[3] * dy)};
  return sample;
}
Point optical_flow_field_extent(const PreparedOpticalFlowField& field) noexcept {
  if (!field.valid || !field.grid) return {};
  const auto& grid = *field.grid;
  const bool accumulated = field.settings.mode == OpticalFlowMode::accumulated;
  if (accumulated && !grid.has_accumulated()) return {};
  const auto& vectors = !accumulated ? grid.motion : field.map == OpticalFlowMap::inverse ? grid.inverse : grid.forward;
  if (vectors.size() != std::size_t(grid.width) * grid.height * 2) return {};
  const auto& translation = accumulated ? grid.accumulated_translation : grid.translation;
  const auto& s = accumulated ? grid.accumulated_similarity : grid.similarity;
  const auto camera = field.settings.camera_motion;
  const double scale = std::abs(field.settings.gain * (accumulated ? 1. : field.time_scale));
  const auto& m = field.cell_to_owner;
  double x{}, y{};
  for (std::uint32_t row = 0; row < grid.height; ++row)
    for (std::uint32_t column = 0; column < grid.width; ++column) {
      const auto i = std::size_t(row) * grid.width + column;
      double dx = vectors[i * 2], dy = vectors[i * 2 + 1];
      if (camera == OpticalFlowCameraMotion::translation) { dx -= translation[0]; dy -= translation[1]; }
      else if (camera == OpticalFlowCameraMotion::similarity) {
        const double X = column + .5 - s[4], Y = row + .5 - s[5];
        dx -= s[0] * X - s[1] * Y + s[2]; dy -= s[1] * X + s[0] * Y + s[3];
      }
      x = std::max(x, std::abs(m[0] * dx + m[2] * dy)); y = std::max(y, std::abs(m[1] * dx + m[3] * dy));
    }
  return {scale * x, scale * y};
}
double optical_flow_output(const OpticalFlowFieldSettings& settings, const OpticalFlowFieldSample& sample) noexcept {
  const double full = std::max(settings.full_magnitude, 1e-9);
  switch (settings.output) {
    case OpticalFlowOutput::magnitude: return std::clamp(std::hypot(sample.motion.x, sample.motion.y) / full, 0., 1.);
    case OpticalFlowOutput::direction:
      return (std::atan2(sample.motion.y, sample.motion.x) / std::numbers::pi + 1) / 2;
    case OpticalFlowOutput::x: return std::clamp(.5 + .5 * sample.motion.x / full, 0., 1.);
    case OpticalFlowOutput::y: return std::clamp(.5 + .5 * sample.motion.y / full, 0., 1.);
    case OpticalFlowOutput::confidence: return std::clamp(sample.confidence, 0., 1.);
  }
  return 0;
}
Point optical_flow_vector_signal(const OpticalFlowFieldSample& sample, Point low, Point high) noexcept {
  const auto signal = [](double motion, double from, double to) {
    return to == from ? 0. : std::clamp((motion - from) / (to - from), 0., 1.);
  };
  return {signal(sample.motion.x, low.x, high.x), signal(sample.motion.y, low.y, high.y)};
}
} // namespace vecto::core
