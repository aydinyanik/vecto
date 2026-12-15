#include "property_presentation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/sound_effector.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/color_exposure.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace vecto::core {
namespace {

constexpr double optical_flow_display_scale(std::string_view id) noexcept {
  return id == "field.optical_flow.gain" ? 100.0 : 1.0;
}
// Ranges and steps in displayed units; percentages are scaled back below.
struct NumberSpec final {
  double minimum{-1'000'000.0};
  double maximum{1'000'000.0};
  double default_value{};
  double step{0.1};
  int decimals{3};
  bool integral{};
};

NumberSpec effector_field_number(std::string_view id) {
  for (const auto& spec : kAutomataResponseNumbers)
    if (id == spec.id) {
      const double scale = id == "field.automata.variation" ? 100.0 : 1.0;
      return {spec.minimum * scale, spec.maximum * scale, spec.initial * scale, 1., spec.discrete ? 0 : 3, spec.discrete};
    }
#define COLOR_RANGE_NUMBER(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE) \
  if (id == "field.color_range." #MEMBER) return {LOW * SCALE, HIGH * SCALE, DEFAULT * SCALE, 1.0, 3, false};
#define COLOR_RANGE_BOOL(MEMBER, DEFAULT, LABEL)
#include "vecto/core/color_range_field_properties.inc"
#undef COLOR_RANGE_NUMBER
#undef COLOR_RANGE_BOOL
#define VECTO_POPULATION_NUMBER(P, M, LABEL, LOW, HIGH, STEP) if (id == P) return {LOW, HIGH, PopulationFieldSettings{}.M, STEP, 6, false};
#define VECTO_POPULATION_BOOL(P, M, LABEL)
#define VECTO_POPULATION_CHOICE(P, M, LABEL, TYPE)
#include "vecto/core/population_field_properties.inc"
#undef VECTO_POPULATION_NUMBER
#undef VECTO_POPULATION_BOOL
#undef VECTO_POPULATION_CHOICE
#define VECTO_PATH_DATA_NUMBER(P, M, LABEL, LOW, HIGH, STEP) if (id == P) return {LOW, HIGH, PathFieldData{}.M, STEP, 3, false};
#define VECTO_PATH_DATA_CHOICE(P, M, LABEL, TYPE)
#include "vecto/core/path_field_properties.inc"
#undef VECTO_PATH_DATA_NUMBER
#undef VECTO_PATH_DATA_CHOICE
#define VECTO_OBJECT_FIELD_NUMBER(P, M, LABEL, LOW, HIGH, STEP) if (id == P) return {LOW, HIGH, ObjectFieldSettings{}.M, STEP, 3, false};
#define VECTO_OBJECT_FIELD_CHOICE(P, M, LABEL, TYPE)
#include "vecto/core/object_field_properties.inc"
#undef VECTO_OBJECT_FIELD_NUMBER
#undef VECTO_OBJECT_FIELD_CHOICE
#define VECTO_GROWTH_RANGE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (id == "field.growth." S) return {LOW * SCALE, HIGH * SCALE, GrowthFieldSettings{}.M * SCALE, \
      std::string_view(S) == "delay" ? 0.1 : 1.0, std::string_view(S) == "delay" ? 2 : 1, false};
#define VECTO_GROWTH_RANGE_CHOICE(S, M, LABEL, TYPE)
#define VECTO_GROWTH_RANGE_BOOL(S, M, LABEL)
  VECTO_GROWTH_FIELD_PROPERTIES(VECTO_GROWTH_RANGE_NUMBER, VECTO_GROWTH_RANGE_CHOICE, VECTO_GROWTH_RANGE_BOOL)
#undef VECTO_GROWTH_RANGE_NUMBER
#undef VECTO_GROWTH_RANGE_CHOICE
#undef VECTO_GROWTH_RANGE_BOOL
  // Rows step one at a time and show no decimals unless fractional; integers stay whole.
#define VECTO_DATA_SOURCE_RANGE_NUMBER(S, M, LABEL, LOW, HIGH) \
  if (id == "field.data_source." S) return {LOW, HIGH, DataSourceFieldSettings{}.M, 1.0, 3, false};
#define VECTO_DATA_SOURCE_RANGE_INTEGER(S, M, LABEL, LOW, HIGH) \
  if (id == "field.data_source." S) return {LOW, HIGH, double(DataSourceFieldSettings{}.M), 1.0, 0, true};
#define VECTO_DATA_SOURCE_RANGE_OTHER(S, M, LABEL, ...)
  VECTO_DATA_SOURCE_FIELD_PROPERTIES(VECTO_DATA_SOURCE_RANGE_NUMBER, VECTO_DATA_SOURCE_RANGE_INTEGER,
                                     VECTO_DATA_SOURCE_RANGE_OTHER, VECTO_DATA_SOURCE_RANGE_OTHER)
#undef VECTO_DATA_SOURCE_RANGE_NUMBER
#undef VECTO_DATA_SOURCE_RANGE_INTEGER
#undef VECTO_DATA_SOURCE_RANGE_OTHER
  // Distances step one unit, Falloff 0.1 and percentages one point (displayed units).
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (id == "field.curvature." S) return {LOW * SCALE, HIGH * SCALE, CurvatureSettings{}.M * SCALE, \
      std::string_view(S) == "spread" ? 0.01 : std::string_view(S) == "falloff" || std::string_view(S) == "bias" ? 0.1 : 1.0, \
      std::string_view(S) == "spread" ? 3 : SCALE > 1 ? 1 : 2, false};
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE)
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
  // Gain and Smoothness are percentages; Full Magnitude and Deadzone keep the shared step.
#define VECTO_OPTICAL_FLOW_NUMBER(P, M, LABEL, LOW, HIGH, STEP) \
  if (id == P) return {LOW * optical_flow_display_scale(P), HIGH * optical_flow_display_scale(P), \
      OpticalFlowFieldSettings{}.M * optical_flow_display_scale(P), 1.0, 2, false};
#define VECTO_OPTICAL_FLOW_CHOICE(P, M, LABEL, TYPE)
#include "vecto/core/optical_flow_field_properties.inc"
#undef VECTO_OPTICAL_FLOW_NUMBER
#undef VECTO_OPTICAL_FLOW_CHOICE
  if (id == kFieldOpticalFlowSmoothness) return {0.0, 100.0, OpticalFlowAnalysisSettings{}.smoothness * 100.0, 1.0, 1, false};
  if (id == kFieldOpticalFlowReferenceFrame) return {0.0, double(kMaxOpticalFlowReferenceFrame), 0.0, 1.0, 0, true};
  NumberSpec result;
  if (id == kEffectorSpeed)
    return {-1e6, 1e6, EffectorIntent{}.random_speed, 0.1, 3, false};
  if (id == kFieldIndexModulo)
    return {0.0, double(kMaxFieldIndexModulo), double(FieldIntent{}.index_modulo), 1.0, 0, true};
  if (const auto* p = text_effector_property(id); p && std::holds_alternative<double>(p->initial))
    return {p->minimum, p->maximum, std::get<double>(p->initial), p->step, p->step >= 1 ? 0 : 3,
            id.ends_with(".seed") || id.ends_with("caret.position")};
  for (const auto& property : kSoundRhythmNumbers) if (id == property.id) {
    result.minimum = property.minimum; result.maximum = property.maximum;
    result.default_value = SoundRhythmIntent{}.*property.member;
    result.decimals = 6; result.step = id == "effector.sound.bpm" ? 1.0 : 0.125;
    return result;
  }
  if (id == "effector.sound.beats_per_bar") return {1.0, 32.0, 4.0, 1.0, 0, true};
  if (id == "effector.sound.item_seed") return {0.0, 2147483647.0, 0.0, 1.0, 0, true};
  if (id == "effector.sound.phrase_bars") return {1.0, 1024.0, 8.0, 1.0, 3, false};
  for (const auto prefix : kSoundSectionPrefixes) for (const auto& p : kSoundSectionNumbers)
    if (id == std::string(prefix) + std::string(p.suffix)) return {p.minimum, p.maximum, SoundSectionIntent{}.*p.member, .25, 4, false};
  for (const auto& p : kSoundPatternIntegers) if (id == p.id)
    return {double(p.minimum), double(p.maximum), double(SoundPatternIntent{}.*p.member), 1.0, 0, true};
  for (const auto& p : kSoundPatternNumbers) if (id == p.id)
    return {p.minimum, p.maximum, SoundPatternIntent{}.*p.member, .01, 3, false};
  if (std::ranges::find(kSoundAccentProperties, id) != kSoundAccentProperties.end())
    return {0.0, 1.0, 1.0, .05, 3, false};
  for (const auto& property : kSoundAudioNumbers) if (id == property.id) {
    result.minimum = property.minimum; result.maximum = property.maximum;
    result.default_value = SoundAudioIntent{}.*property.member;
    result.decimals = 4; result.step = id.ends_with(".low") || id.ends_with(".high") ? 10.0 : 0.01;
    return result;
  }
  for (const auto prefix : kSoundBandPrefixes) if (id.starts_with(prefix))
    for (const auto& property : kSoundBandNumbers) if (id.substr(prefix.size()) == property.suffix) {
      result.minimum = property.minimum; result.maximum = property.maximum;
      result.default_value = SoundBandIntent{}.*property.member;
      result.decimals = 4; result.step = property.suffix == "low" || property.suffix == "high" ? 10.0 : 0.01;
      return result;
    }
  if (id == kEffectorSourceOffset || id == kEffectorSeed ||
      id == kFieldRandomSeed || id == kScalarNoiseSeed ||
      id == kEffectorSplineContour) {
    result.integral = true; result.decimals = 0; result.step = 1.0;
  }
  if (id == kEffectorSeed || id == kFieldRandomSeed ||
      id == kScalarNoiseSeed) {
    result.minimum = static_cast<double>((std::numeric_limits<std::int32_t>::min)());
    result.maximum = static_cast<double>((std::numeric_limits<std::int32_t>::max)());
  } else if (id == kEffectorSourceOffset) {
    result.minimum = -1'000.0; result.maximum = 1'000.0;
  } else if (id == kEffectorTimeOffset) {
    result.minimum = -10'000.0; result.maximum = 10'000.0; result.decimals = 2;
  } else if (id == kEffectorDrawOrder) {
    result.minimum = -kEffectorDrawOrderLimit; result.maximum = kEffectorDrawOrderLimit; result.decimals = 2;
  } else if (id == kEffectorSplineContour) {
    result.minimum = 0.0; result.maximum = 1'000'000.0;
  } else if (id == "effector.value" || id == kEffectorOpacity ||
             id == kEffectorSaturation || id == kEffectorLightness) {
    result.minimum = -100.0; result.maximum = 100.0;
  } else if (id == kEffectorStepStart || id == kEffectorStepEnd ||
             id == kEffectorSplineStart || id == kEffectorSplineEnd ||
             id == kFieldPathStart || id == kFieldPathEnd) {
    result.minimum = 0.0; result.maximum = 100.0;
    if (id == kEffectorStepEnd || id == kEffectorSplineEnd ||
        id == kFieldPathEnd) result.default_value = 100.0;
  } else if (id == kEffectorShaderSizeX || id == kEffectorShaderSizeY ||
             id == kFieldSizeX || id == kFieldSizeY || id == kFieldDepth ||
             id == kFieldPathRadius) {
    result.minimum = 0.000001; result.maximum = 1'000'000.0;
    result.default_value = id == kFieldPathRadius ? 50.0 : 200.0;
  } else if (id == kEffectorHue) {
    result.minimum = -360.0; result.maximum = 360.0;
  } else if (id == kEffectorRotation || id == kEffectorRotationX || id == kEffectorRotationY) {
    result.minimum = -3'600.0; result.maximum = 3'600.0;
  } else if (id == kScalarNoiseFrequency) {
    result.minimum = 0.01; result.maximum = kScalarNoiseMaxFrequency; result.default_value = 3.0;
  } else if (id == "scalar_noise.scale_x" || id == "scalar_noise.scale_y") {
    result.minimum = 1.0; result.maximum = 10'000.0; result.default_value = 100.0;
    result.step = 1.0; result.decimals = 2;
  } else if (id == "scalar_noise.rotation") {
    result.minimum = -1'000'000.0; result.maximum = 1'000'000.0; result.default_value = 0.0;
    result.step = 1.0; result.decimals = 2;
  } else if (id == kScalarNoiseOctaves) {
    result.minimum = 1.0; result.maximum = 8.0; result.default_value = 4.0;
    result.integral = true; result.decimals = 0; result.step = 1.0;
  } else if (id == kScalarNoiseContrast) {
    result.minimum = 0.0; result.maximum = 4.0; result.default_value = 1.0;
    result.step = 0.05;
  } else if (id == kScalarNoiseRoughness ||
             id == kScalarNoiseSmoothness) {
    result.minimum = 0.0; result.maximum = 1.0;
    result.default_value = id == kScalarNoiseRoughness ? 0.5 : 0.25;
    result.step = 0.01;
  } else if (id == kScalarNoiseMinkowski) {
    result.minimum = 1.0; result.maximum = 8.0; result.default_value = 2.0;
  } else if (id == kScalarNoiseGaborBandwidth) {
    result.minimum = 0.1; result.maximum = 1.0; result.default_value = 0.5;
    result.step = 0.01;
  } else if (id == kScalarNoiseGaborFrequency) {
    result.minimum = 0.0; result.maximum = 16.0; result.default_value = 2.0;
  } else if (id == kScalarNoiseGaborAnisotropy) {
    result.minimum = 1.0; result.maximum = 8.0; result.default_value = 1.0;
  } else if (id == kFieldPathOffset) {
    result.minimum = -1.0; result.maximum = 1.0; result.step = 0.01;
  } else if (id == kFieldPaintBlur) {
    result.minimum = 0.0; result.maximum = 10'000.0; result.default_value = 0.0;
  } else if (id == kTransformScaleX || id == kTransformScaleY) {
    result.default_value = 100.0;
  } else if (id == kEffectorScaleX || id == kEffectorScaleY || id == kEffectorScaleZ) {
    result.minimum = -100'000.0; result.maximum = 100'000.0;
  } else if (id == kEffectorPositionX || id == kEffectorPositionY) {
  }
  return result;
}

// Shown as percentages (stored 0-1) or with a unit.
std::pair<double, std::string_view> effector_field_display(std::string_view id) {
  if (id == "field.automata.variation") return {100.0, "%"};
  if (id == "scalar_noise.scale_x" || id == "scalar_noise.scale_y") return {1.0, "%"};
  if (id == "scalar_noise.rotation") return {1.0, "°"};
  if (id == "field.automata.duration" || id == "field.automata.delay") return {1.0, "s"};
#define COLOR_RANGE_NUMBER(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE) \
  if (id == "field.color_range." #MEMBER) return {SCALE, SCALE == 1.0 ? "°" : "%"};
#define COLOR_RANGE_BOOL(MEMBER, DEFAULT, LABEL)
#include "vecto/core/color_range_field_properties.inc"
#undef COLOR_RANGE_NUMBER
#undef COLOR_RANGE_BOOL
#define VECTO_GROWTH_SCALE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (id == "field.growth." S) return {SCALE, SCALE > 1 ? "%" : ""};
#define VECTO_GROWTH_SCALE_CHOICE(S, M, LABEL, TYPE)
#define VECTO_GROWTH_SCALE_BOOL(S, M, LABEL)
  VECTO_GROWTH_FIELD_PROPERTIES(VECTO_GROWTH_SCALE_NUMBER, VECTO_GROWTH_SCALE_CHOICE, VECTO_GROWTH_SCALE_BOOL)
#undef VECTO_GROWTH_SCALE_NUMBER
#undef VECTO_GROWTH_SCALE_CHOICE
#undef VECTO_GROWTH_SCALE_BOOL
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (id == "field.curvature." S) return {SCALE, SCALE > 1 ? "%" : ""};
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE)
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
  if (id.starts_with("field.optical_flow.")) {
    const double scale = id == kFieldOpticalFlowSmoothness ? 100.0 : optical_flow_display_scale(id);
    return {scale, scale == 100.0 ? "%" : id == "field.optical_flow.deadzone" ? " px" : ""};
  }
  if (id == "effector.value" || id == kEffectorOpacity || id == kEffectorSaturation ||
      id == kEffectorLightness || id == kEffectorStepStart || id == kEffectorStepEnd ||
      id == kEffectorSplineStart || id == kEffectorSplineEnd || id == kFieldPathStart ||
      id == kFieldPathEnd || id == kEffectorScaleX || id == kEffectorScaleY || id == kEffectorScaleZ)
    return {100.0, "%"};
  if (id == kEffectorHue || id == kEffectorRotation || id == kEffectorRotationX || id == kEffectorRotationY)
    return {1.0, "°"};
  if (id == kEffectorTimeOffset) return {1.0, " f"};
  if (id == "effector.sound.audio.offset" || id == "effector.sound.audio.trim_start" ||
      id == "effector.sound.audio.trim_end") return {1.0, " s"};
  if (id == "effector.sound.bpm") return {1.0, " BPM"};
  if (id == "effector.sound.duration" || id == "effector.sound.member_delay" ||
      id == "effector.sound.offset") return {1.0, " beats"};
  if (id == "effector.sound.phrase_bars") return {1.0, " bars"};
  return {1.0, {}};
}

template <class Names>
std::vector<PropertyChoice> named(const Names& names) {
  std::vector<PropertyChoice> result;
  for (const auto& name : names)
    result.push_back({static_cast<std::int64_t>(result.size()), std::string(name), std::string(name)});
  return result;
}

}  // namespace

void present_effector_field_properties(std::vector<PropertyDefinition>& definitions) {
  const EffectorIntent effector;
  for (auto& definition : definitions) {
    const auto id = definition.id;
    if (!id.starts_with("effector.") && !id.starts_with("field.") && !id.starts_with("scalar_noise."))
      continue;
    // Time Fields show frames or seconds; their tab converts per document rate.
    if (id.starts_with("field.time.")) continue;
    if (definition.type == PropertyType::string) {
      if (id == "effector.sampler.output")
        definition.options = named(std::array{sampler_output_name(SamplerOutput::color),
                                              sampler_output_name(SamplerOutput::scalar)});
      else if (id == "effector.sampler.channel") {
        std::vector<std::string_view> names;
        for (int index = 0; index <= static_cast<int>(SamplerChannel::value); ++index)
          names.push_back(sampler_channel_name(static_cast<SamplerChannel>(index)));
        definition.options = named(names);
      } else if (id.starts_with("effector.sound."))
        visit_sound_property(effector, id, [&](const auto& member) {
          using T = std::remove_cvref_t<decltype(member)>;
          if constexpr (std::is_enum_v<T>) definition.options = named(sound_enum_names<T>());
          return true;
        });
      continue;
    }
    if (definition.type != PropertyType::number) continue;
    const auto spec = effector_field_number(id);
    const auto [scale, unit] = effector_field_display(id);
    definition.minimum = spec.minimum / scale;
    definition.maximum = spec.maximum / scale;
    definition.step = spec.step / scale;
    definition.decimals = spec.decimals;
    definition.display_scale = scale;
    definition.unit = unit;
  }
}

}  // namespace vecto::core
