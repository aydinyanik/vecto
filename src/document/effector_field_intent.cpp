#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/field_vector_targets.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
bool finite(double value) noexcept { return std::isfinite(value); }
bool finite(Point value) noexcept { return finite(value.x) && finite(value.y); }
bool valid_profile(const std::vector<SplineProfilePoint>& profile,
                   double maximum_value = 1.0, bool nonnegative = false) noexcept {
  if (profile.size() < 2 || profile.size() > 64) return false;
  double previous = -1.0;
  for (std::size_t index = 0; index < profile.size(); ++index) {
    const auto& point = profile[index];
    if (point.id.text().empty() || !finite(point.position) || !finite(point.value) ||
        !finite(point.in_handle) || !finite(point.out_handle) || point.position < 0.0 ||
        point.position > 1.0 || point.position <= previous ||
        std::abs(point.value) > maximum_value || (nonnegative && point.value < 0.0) ||
        point.in_handle.x < -1.0 || point.in_handle.x > 0.0 ||
        point.out_handle.x < 0.0 || point.out_handle.x > 1.0 ||
        std::abs(point.in_handle.y) > maximum_value * 2.0 ||
        std::abs(point.out_handle.y) > maximum_value * 2.0 ||
        std::abs(point.value + point.in_handle.y) > maximum_value ||
        std::abs(point.value + point.out_handle.y) > maximum_value) return false;
    if (index > 0) {
      const auto& prior = profile[index - 1];
      if (prior.position + prior.out_handle.x > point.position ||
          point.position + point.in_handle.x < prior.position) return false;
    }
    previous = point.position;
  }
  return profile.front().position == 0.0 && profile.back().position == 1.0;
}
}

std::string_view effector_aim_axis_name(EffectorAimAxis value) noexcept {
  static constexpr std::array names{"x+", "x-", "y+", "y-"};
  return names[static_cast<std::size_t>(value)];
}
std::optional<EffectorAimAxis> parse_effector_aim_axis(std::string_view value) noexcept {
  for (std::size_t index = 0; index < 4; ++index)
    if (effector_aim_axis_name(static_cast<EffectorAimAxis>(index)) == value)
      return static_cast<EffectorAimAxis>(index);
  return std::nullopt;
}
std::string_view spline_effector_orientation_name(SplineEffectorOrientation value) noexcept {
  return value == SplineEffectorOrientation::fixed ? "fixed" : "tangent";
}
std::optional<SplineEffectorOrientation> parse_spline_effector_orientation(std::string_view value) noexcept {
  if (value == "fixed") return SplineEffectorOrientation::fixed;
  if (value == "tangent") return SplineEffectorOrientation::tangent;
  return std::nullopt;
}
std::string_view spline_single_copy_name(SplineSingleCopyPosition value) noexcept {
  static constexpr std::array names{"start", "middle", "end"};
  return names[static_cast<std::size_t>(value)];
}
std::optional<SplineSingleCopyPosition> parse_spline_single_copy(std::string_view value) noexcept {
  for (std::size_t index = 0; index < 3; ++index)
    if (spline_single_copy_name(static_cast<SplineSingleCopyPosition>(index)) == value)
      return static_cast<SplineSingleCopyPosition>(index);
  return std::nullopt;
}

std::string_view effector_kind_name(EffectorKind kind) noexcept {
  static constexpr std::array names{
      "plain", "random", "step", "shader", "target", "spline", "delete", "sampler", "sound", "text"};
  const auto index = static_cast<std::size_t>(kind);
  return index < names.size() ? std::string_view(names[index]) : std::string_view{};
}
std::optional<EffectorKind> parse_effector_kind(std::string_view value) noexcept {
  for (std::size_t index = 0; index <= static_cast<std::size_t>(EffectorKind::text); ++index)
    if (effector_kind_name(static_cast<EffectorKind>(index)) == value)
      return static_cast<EffectorKind>(index);
  return std::nullopt;
}
std::string_view text_effector_grouping_name(TextEffectorGrouping value) noexcept {
  return value == TextEffectorGrouping::line ? "line" : value == TextEffectorGrouping::word ? "word" : "character";
}
std::optional<TextEffectorGrouping> parse_text_effector_grouping(
    std::string_view value) noexcept {
  if (value == "character") return TextEffectorGrouping::character;
  if (value == "word") return TextEffectorGrouping::word;
  if (value == "line") return TextEffectorGrouping::line;
  return std::nullopt;
}
std::string_view generated_member_transform_space_name(
    GeneratedMemberTransformSpace value) noexcept {
  static constexpr std::array names{"member", "effector", "document", "distribution"};
  return names[static_cast<std::size_t>(value)];
}
std::optional<GeneratedMemberTransformSpace> parse_generated_member_transform_space(
    std::string_view value) noexcept {
  for (std::size_t index = 0; index < 4; ++index)
    if (generated_member_transform_space_name(
            static_cast<GeneratedMemberTransformSpace>(index)) == value)
      return static_cast<GeneratedMemberTransformSpace>(index);
  return std::nullopt;
}
std::string_view generated_member_anchor_name(GeneratedMemberAnchor value) noexcept {
  static constexpr std::array names{
      "pivot", "top-left", "top-center", "top-right", "left", "center",
      "right", "bottom-left", "bottom-center", "bottom-right", "baseline"};
  return names[static_cast<std::size_t>(value)];
}
std::optional<GeneratedMemberAnchor> parse_generated_member_anchor(
    std::string_view value) noexcept {
  for (std::size_t index = 0; index < 11; ++index)
    if (generated_member_anchor_name(static_cast<GeneratedMemberAnchor>(index)) == value)
      return static_cast<GeneratedMemberAnchor>(index);
  return std::nullopt;
}
std::string_view field_kind_name(FieldKind kind) noexcept {
  static constexpr std::array names{"linear", "radial", "ellipse", "rectangle", "path", "noise", "random", "image", "selection_set", "index", "time", "paint", "sound", "point", "particle_property", "color_range", "optical_flow", "object", "curvature", "automata_data", "growth", "depth_ai", "data_source"};
  const auto index = static_cast<std::size_t>(kind);
  return index < names.size() ? names[index] : std::string_view{};
}
std::optional<FieldKind> parse_field_kind(std::string_view value) noexcept {
  for (std::size_t index = 0; index <= static_cast<std::size_t>(kLastFieldKind); ++index)
    if (field_kind_name(static_cast<FieldKind>(index)) == value)
      return static_cast<FieldKind>(index);
  return std::nullopt;
}
std::string_view field_blend_mode_name(FieldBlendMode mode) noexcept {
  static constexpr std::array names{"add", "subtract", "multiply", "divide", "min", "max",
                                     "difference", "exclude", "replace", "average", "power"};
  return names[static_cast<std::size_t>(mode)];
}
std::optional<FieldBlendMode> parse_field_blend_mode(std::string_view value) noexcept {
  for (std::size_t index = 0; index < 11; ++index)
    if (field_blend_mode_name(static_cast<FieldBlendMode>(index)) == value)
      return static_cast<FieldBlendMode>(index);
  return std::nullopt;
}

bool field_assignment_affects(const FieldAssignment& assignment,
                              std::string_view property) noexcept {
  const auto contains = [&](std::string_view target) {
    return std::ranges::find(assignment.target_properties, target) != assignment.target_properties.end();
  };
  if (contains("*") || contains(property)) return true;
  for (const auto& vector : kFieldVectorTargets)
    if (property == vector.x || property == vector.y) return contains(vector.property);

  // Match tag-qualified component aliases without constructing owning addresses.
  constexpr std::string_view prefix = "surface_material_tag.";
  const auto mapping = property.find(".mapping.", prefix.size());
  if (!property.starts_with(prefix) || mapping == std::string_view::npos || mapping == prefix.size()) return false;
  const auto member = property.substr(mapping + 9);
  std::string_view compound;
  if (member == "scale_u" || member == "scale_v") compound = "scale";
  else if (member == "offset_u" || member == "offset_v") compound = "position";
  else return false;
  const auto base = property.substr(0, mapping + 9);
  return std::ranges::any_of(assignment.target_properties, [&](std::string_view target) {
    return target.size() == base.size() + compound.size() &&
        target.starts_with(base) && target.ends_with(compound);
  });
}

bool valid_field_layers(const std::vector<FieldAssignment>& layers) noexcept {
  if (layers.size() > 256) return false;
  std::vector<Uuid> identities;
  for (const auto& layer : layers) {
    if (layer.id.text().empty() || std::ranges::find(identities, layer.id) != identities.end() ||
        layer.kind > FieldLayerKind::echo || layer.mode > FieldLayerMode::value || layer.value_type > FieldValueType::text ||
        layer.blend_mode > FieldBlendMode::power ||
        layer.clone_space > FieldCloneSpace::final_clone || layer.point_sampling > FieldPointSampling::per_object ||
        layer.probe_position < 0 || layer.probe_position > 31 ||
        layer.point_detail > FieldPointDetail::fast ||
        layer.growth_output > FieldGrowthOutput::direction ||
        !finite(layer.strength) ||
        layer.strength < 0 || layer.strength > 1 || layer.name.size() > 256 ||
        (layer.kind == FieldLayerKind::source && layer.field_id.text().empty())) return false;
    if (!valid_color(layer.color_low) || !valid_color(layer.color_high)) return false;
    for (const double number : {layer.low, layer.high, layer.input_low, layer.input_high,
         layer.vector_low.x, layer.vector_low.y, layer.vector_high.x, layer.vector_high.y})
      if (!finite(number) || std::abs(number) > 1e9) return false;
    if (layer.echo_response > FieldEchoResponse::trail_spring ||
        layer.echo_frames < 1 || layer.echo_frames > kMaxFieldEchoFrames ||
        !finite(layer.echo_fade) || layer.echo_fade < 0 || layer.echo_fade > 1 ||
        !finite(layer.echo_spring) || layer.echo_spring < 1 || layer.echo_spring > 120 ||
        !finite(layer.echo_damping) || layer.echo_damping < 0 || layer.echo_damping > 1) return false;
    if (layer.remap.size() > 64 || (!layer.remap.empty() && !valid_profile(layer.remap, 1.0, true))) return false;
    std::vector<std::string> targets;
    for (const auto& target : layer.target_properties) {
      if (target.empty() || target.size() > 128 || targets.size() >= 64 ||
          (target == "*" && layer.target_properties.size() != 1) ||
          std::ranges::find(targets, target) != targets.end()) return false;
      targets.push_back(target);
    }
    auto parent = layer.parent_id;
    std::size_t depth{};
    while (parent) {
      const auto found = std::ranges::find(layers, *parent, &FieldAssignment::id);
      if (++depth > 16 || found == layers.end() || found->kind != FieldLayerKind::group ||
          std::ranges::find(identities, *parent) == identities.end()) return false;
      parent = found->parent_id;
    }
    identities.push_back(layer.id);
  }
  return true;
}

std::vector<FieldAssignment> field_layers_for_target(
    const std::vector<FieldAssignment>& layers, std::string_view property) {
  std::vector<FieldAssignment> result;
  for (const auto& layer : layers) {
    auto vector = field_vector_target(property);
    if (!field_assignment_affects(layer, property) && !(vector &&
        (field_assignment_affects(layer, vector->x) || field_assignment_affects(layer, vector->y)))) continue;
    if (layer.parent_id && std::ranges::find(result, *layer.parent_id, &FieldAssignment::id) == result.end()) continue;
    result.push_back(layer);
  }
  return result;
}

bool valid_effector_intent(const EffectorIntent& value) noexcept {
  if(!is_finite(value.channels.value)||std::abs(value.channels.value)>1)return false;

  if (!valid_text_effector(value) || value.kind > EffectorKind::text ||
      value.transform_space > GeneratedMemberTransformSpace::distribution)
    return false;
  const auto& channel = value.channels;
  if (!finite(channel.position) || std::abs(channel.position.x) > 1'000'000.0 ||
      std::abs(channel.position.y) > 1'000'000.0 || !finite(channel.rotation) ||
      std::abs(channel.rotation) > 3'600.0 || !finite(channel.scale) ||
      std::abs(channel.scale.x) > 1'000.0 || std::abs(channel.scale.y) > 1'000.0 ||
      !finite(channel.legacy_density) || std::abs(channel.legacy_density) > 1.0 ||
      !finite(channel.source_offset) || std::floor(channel.source_offset) != channel.source_offset ||
      std::abs(channel.source_offset) > 1'000.0 || !finite(channel.time_offset) ||
      std::abs(channel.time_offset) > 10'000.0 || !finite(channel.draw_order) ||
      std::abs(channel.draw_order) > kEffectorDrawOrderLimit || !finite(channel.opacity) ||
      std::abs(channel.opacity) > 1.0 || !finite(channel.hue) || std::abs(channel.hue) > 360.0 ||
      !finite(channel.saturation) || std::abs(channel.saturation) > 1.0 ||
      !finite(channel.lightness) || std::abs(channel.lightness) > 1.0 ||
      !finite(value.random_phase) || std::abs(value.random_phase) > 1'000'000.0 ||
      !finite(value.random_speed) || std::abs(value.random_speed) > 1'000'000.0 ||
      !finite(value.step_start) || value.step_start < 0.0 || value.step_start > 1.0 ||
      !finite(value.step_end) || value.step_end < 0.0 || value.step_end > 1.0 ||
      !finite(value.shader_size) || value.shader_size.x < 1e-6 || value.shader_size.y < 1e-6 ||
      value.shader_size.x > 1'000'000.0 || value.shader_size.y > 1'000'000.0 ||
      !finite(value.shader_phase) || std::abs(value.shader_phase) > 1'000'000.0 ||
      !finite(value.target_point) || std::abs(value.target_point.x) > 1'000'000.0 ||
      std::abs(value.target_point.y) > 1'000'000.0 || !finite(value.spline_start) ||
      value.spline_start < 0.0 || value.spline_start > 1.0 || !finite(value.spline_end) ||
      value.spline_end <= value.spline_start || value.spline_end > 1.0 ||
      !finite(value.spline_along_offset) || std::abs(value.spline_along_offset) > 1'000'000.0 ||
      !finite(value.spline_normal_offset) || std::abs(value.spline_normal_offset) > 1'000'000.0 ||
      !finite(value.spline_offset_variation) || std::abs(value.spline_offset_variation) > 1'000'000.0 ||
      !finite(value.spline_normal_offset_variation) ||
      std::abs(value.spline_normal_offset_variation) > 1'000'000.0) return false;
  if (value.kind == EffectorKind::step && !valid_profile(value.step_progress_remap, 1.0, true)) return false;
  if (value.kind == EffectorKind::sound && !valid_sound_intent(value)) return false;
  if (value.kind == EffectorKind::sampler &&
      (value.sampler_output > SamplerOutput::scalar || value.sampler_channel > SamplerChannel::value ||
       !valid_profile(value.sampler_remap, 1.0, true))) return false;
  if (value.kind == EffectorKind::shader && !valid_scalar_noise_settings(value.shader_noise)) return false;
  if (!valid_field_layers(value.fields)) return false;
  return true;
}

std::string_view image_field_channel_name(ImageFieldChannel channel) noexcept {
  static constexpr std::array names{"red", "green", "blue", "alpha", "hue", "saturation", "luma", "value"};
  const auto index = static_cast<std::size_t>(channel);
  return index < names.size() ? names[index] : "";
}
std::optional<ImageFieldChannel> parse_image_field_channel(std::string_view name) noexcept {
  for (unsigned i = 0; i < 8; ++i)
    if (image_field_channel_name(static_cast<ImageFieldChannel>(i)) == name)
      return static_cast<ImageFieldChannel>(i);
  return std::nullopt;
}
std::string_view sampler_output_name(SamplerOutput value) noexcept {
  return value == SamplerOutput::color ? "color" : value == SamplerOutput::scalar ? "scalar" : "";
}
std::string_view sampler_channel_name(SamplerChannel value) noexcept {
  static constexpr std::array names{"red","green","blue","alpha","luminance","hue","saturation","value"};
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : "";
}
std::optional<SamplerOutput> parse_sampler_output(std::string_view text) noexcept {
  for (unsigned i=0;i<2;++i) if (sampler_output_name(SamplerOutput(i)) == text) return SamplerOutput(i);
  return std::nullopt;
}
std::optional<SamplerChannel> parse_sampler_channel(std::string_view text) noexcept {
  for (unsigned i=0;i<8;++i) if (sampler_channel_name(SamplerChannel(i)) == text) return SamplerChannel(i);
  return std::nullopt;
}
bool valid_sound_intent(const SoundObjectIntent& value) noexcept {
  return value.sound_signal <= SoundSignal::event_gate && valid_sound_rhythm(value.sound) &&
      valid_sound_audio(value.sound_audio) && valid_sound_beats(value.sound_beats) &&
      valid_profile(value.sound_response, 1.0, true) && valid_profile(value.sound_envelope, 1.0, true);
}

bool sound_field_property(std::string_view property) noexcept {
  return property.starts_with("effector.sound.") && property != "effector.sound.item_timing" &&
      property != "effector.sound.member_delay" && property != "effector.sound.item_seed" &&
      !property.ends_with(".output") && !property.ends_with(".distribution") &&
      !property.ends_with(".overlap");
}

bool valid_field_intent(const FieldIntent& value) noexcept {
  if (!valid_automata_response(value.automata)) return false;
  if (!valid_color_range_field(value.color_range)) return false;
  if (!valid_optical_flow_field(value.optical_flow) || !valid_optical_flow_analysis(value.optical_flow_analysis)) return false;
  if (!valid_depth_ai_model_id(value.depth_ai_model)) return false;
  if (!valid_object_field(value.object) || value.object_sources.size() > kMaxObjectFieldObjects) return false;
  for (std::size_t i = 0; i < value.object_sources.size(); ++i)
    if (!is_uuid_v7(value.object_sources[i].text()) ||
        std::find(value.object_sources.begin(), value.object_sources.begin() + i, value.object_sources[i]) !=
            value.object_sources.begin() + i) return false;
  if (!valid_curvature_settings(value.curvature)) return false;
  if (!valid_growth_field(value.growth)) return false;
  if (!valid_data_source_field(value.data_source)) return false;
  for (const auto* list : {&value.curvature_sources, &value.curvature_occluders,
                           &value.growth_sources, &value.growth_seeds, &value.growth_bridges}) {
    if (list->size() > kMaxObjectFieldObjects) return false;
    for (std::size_t i = 0; i < list->size(); ++i)
      if (!is_uuid_v7((*list)[i].text()) || std::find(list->begin(), list->begin() + i, (*list)[i]) != list->begin() + i)
        return false;
  }
  if (!valid_sound_intent(value)) return false;
  if (!valid_modifier_input(value.input)) return false;
  if (!valid_time_field(value.time) || !valid_population_field(value.population) ||
      (value.point_reference && !is_uuid_v7(value.point_reference->text())) || value.kind > kLastFieldKind ||
      !valid_paint_field_grid(value.paint_grid) || !std::isfinite(value.paint_blur) ||
      value.paint_blur < 0.0 || value.paint_blur > kMaxPaintFieldBlur || value.image_channel > ImageFieldChannel::value ||
      value.index_modulo > kMaxFieldIndexModulo || index_field_population_name(value.index_population).empty() ||
      (value.image_reference && !is_uuid_v7(value.image_reference->text()))) return false;
  if (!finite(value.size) || value.size.x < 1e-6 || value.size.y < 1e-6 ||
      value.size.x > 1'000'000.0 || value.size.y > 1'000'000.0 ||
      !std::isfinite(value.depth) || value.depth < 1e-6 || value.depth > 1'000'000.0 ||
      !valid_profile(value.remap, 1.0, true)) return false;
  if (value.kind == FieldKind::path)
    return finite(value.path_radius) && value.path_radius > 0.0 &&
        value.path_radius <= 1'000'000.0 && finite(value.path_start) &&
        value.path_start >= 0.0 && value.path_start <= 1.0 && finite(value.path_end) &&
        value.path_end > value.path_start && value.path_end <= 1.0 &&
        finite(value.path_offset) && value.path_offset >= -1.0 && value.path_offset <= 1.0 &&
        valid_profile(value.path_along_remap, 1.0, true) && valid_path_field_data(value.path_data);
  return value.kind != FieldKind::noise || valid_scalar_noise_settings(value.noise);
}

}  // namespace vecto::core
