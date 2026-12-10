#include "generate_interpolation.hpp"

#include "curve_interpolation.hpp"
#include "vecto/core/document_properties.hpp"

#include <cstdint>
#include <string_view>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::GenerateModifierKind;

bool spatial_fields(const GenerateEvaluationContext& context) noexcept {
  return context.parameter_influence || context.parameter_value || context.component_influence ||
      context.component_value;
}

// Field readers for one path. A zero mask returns zero, so masked anchors keep
// the source curve and untensioned Smooth.
CurveInterpolationFields anchor_fields(const GenerateEvaluationContext& context, const CanonicalPath& path,
                                       std::uint32_t index, const core::CurveInterpolationIntent& settings,
                                       std::string_view tension, std::string_view strength) {
  CurveInterpolationFields fields;
  if (!spatial_fields(context)) return fields;
  if (!tension.empty())
    fields.tension = [&context, &path, index, tension, base = settings.tension](core::Point anchor,
                                                                               std::size_t element) {
      return context.value(tension, base, anchor, index, path, element);
    };
  if (!strength.empty())
    fields.strength = [&context, &path, index, strength, base = settings.strength](core::Point anchor,
                                                                                  std::size_t element) {
      return context.value(strength, base, anchor, index, path, element);
    };
  return fields;
}

std::string_view tension_property(GenerateModifierKind kind) noexcept {
  switch (kind) {
    case GenerateModifierKind::interpolate: return core::kInterpolateTension;
    case GenerateModifierKind::resampler: return core::kResampleTension;
    case GenerateModifierKind::subdivide: return core::kSubdivideTension;
    case GenerateModifierKind::segmentize: return core::kSegmentizeTension;
    default: return {};
  }
}

}  // namespace

GenerateResult evaluate_interpolate(const std::vector<CanonicalPath>& input,
                                    const core::GenerateModifierIntent& intent,
                                    std::size_t max_output_segments, const GenerateEvaluationContext& context) {
  GenerateResult result;
  std::size_t used{};
  for (std::size_t index = 0; index < input.size(); ++index) {
    const auto& source = input[index];
    used += interpolated_element_bound(source, intent.interpolate.mode);
    if (used > max_output_segments) return {{}, true};
    const auto fields = anchor_fields(context, source, static_cast<std::uint32_t>(index), intent.interpolate,
                                      tension_property(intent.kind), core::kInterpolateStrength);
    result.paths.emplace_back(interpolate_curve(source, intent.interpolate, fields), GenerateRole::primary, index);
  }
  return result;
}

bool generate_kind_interpolates(GenerateModifierKind kind) noexcept {
  return kind == GenerateModifierKind::resampler || kind == GenerateModifierKind::subdivide ||
      kind == GenerateModifierKind::segmentize;
}

void interpolate_generate_result(GenerateResult& result, const core::GenerateModifierIntent& intent,
                                 std::size_t max_output_segments, const GenerateEvaluationContext& context) {
  const auto& settings = intent.interpolation;
  if (settings.mode == core::CurveInterpolation::keep || result.overflow) return;
  std::size_t used{};
  for (const auto& output : result.paths) used += interpolated_element_bound(output.path, settings.mode);
  if (used > max_output_segments) {
    result = {{}, true};
    return;
  }
  for (auto& output : result.paths) {
    if (output.role != GenerateRole::primary) continue;
    const auto index = static_cast<std::uint32_t>(output.source_index.value_or(0));
    const auto source = output.path;
    const auto fields = anchor_fields(context, source, index, settings, tension_property(intent.kind), {});
    output.path = interpolate_curve(source, settings, fields);
  }
}

}  // namespace vecto::geometry
