// Included by authored_properties.cpp: Generate modifier channels (Trim, Extend
// Curve, Halftone, Circle Packing, Growth, Resampler, Flow Trails). Flow's
// generate.line_join is shared with the procedural Path Offset/Outline
// parameters and lives in the procedural family.
template <GenerateModifierKind Kind, class D>
match_const_t<D, GenerateModifierIntent>* generator_of(D& document, const Uuid& owner) {
  auto* generator = find_in<GenerateModifierIntent>(document, owner);
  return generator && generator->kind == Kind ? generator : nullptr;
}
// Growth channels belong to every growth kind in their mask.
template <unsigned Kinds, class D>
match_const_t<D, GenerateModifierIntent>* growth_generator_of(D& document, const Uuid& owner) {
  auto* generator = find_in<GenerateModifierIntent>(document, owner);
  return generator && (growth_kind_mask(generator->kind) & Kinds) != 0 ? generator : nullptr;
}
template <class Number>
AnimationValue generator_number(Number number) {
  if constexpr (std::is_integral_v<Number>) return static_cast<std::int64_t>(number);
  else return number;
}
template <class Number>
bool store_generator_number(Number& target, const AnimationValue& value) {
  if constexpr (std::is_same_v<Number, bool>) target = std::get<bool>(value);
  else if constexpr (std::is_integral_v<Number>) target = static_cast<Number>(std::get<std::int64_t>(value));
  else target = std::get<double>(value);
  return true;
}
// Growth stores integral channels as whole doubles.
template <bool Integral>
AnimationValue growth_value(double number) {
  if constexpr (Integral) return static_cast<std::int64_t>(number);
  else return number;
}
template <bool Integral>
bool store_growth_value(double& target, const AnimationValue& value) {
  if constexpr (Integral) target = static_cast<double>(std::get<std::int64_t>(value));
  else target = std::get<double>(value);
  return true;
}
template <class Enum>
bool store_generator_choice(Enum& target, std::optional<Enum> parsed) {
  if (parsed) target = *parsed;
  return parsed.has_value();
}
template <class Valid>
bool store_halftone_text(std::string& target, const AnimationValue& value, Valid&& valid) {
  const auto& text = std::get<std::string>(value);
  if (!valid(text)) return false;
  target = text;
  return true;
}
template <class Enum, std::size_t N>
std::optional<Enum> generator_choice(std::string_view name, const std::array<std::string_view, N>& names) {
  const auto found = std::ranges::find(names, name);
  return found == names.end() ? std::nullopt : std::optional{static_cast<Enum>(found - names.begin())};
}

// LOOKUP(document, owner) returns the owning intent for const and mutable documents.
#define VECTO_GENERATOR_FIELD(LOOKUP, ID, TYPE, LOW, HIGH, READ, WRITE)               \
  AuthoredProperty{ID, TYPE, LOW, HIGH, false, false,                                \
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept                         \
          -> std::optional<AnimationValue> {                                            \
        const auto* generator = LOOKUP(document, owner);                                \
        if (!generator) return std::nullopt;                                            \
        return READ;                                                                    \
      },                                                                                \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {          \
        auto* generator = LOOKUP(document, owner);                                      \
        return generator && WRITE;                                                      \
      }}
#define VECTO_TRIM generator_of<GenerateModifierKind::trim>
#define VECTO_EXTEND generator_of<GenerateModifierKind::extend_curve>
#define VECTO_HALFTONE generator_of<GenerateModifierKind::halftone>
#define VECTO_SPEED_LINES generator_of<GenerateModifierKind::speed_lines>
#define VECTO_PACKING generator_of<GenerateModifierKind::circle_packing>
#define VECTO_RESAMPLER generator_of<GenerateModifierKind::resampler>
#define VECTO_FLOW generator_of<GenerateModifierKind::flow_trails>
constexpr double kGeneratorUnbounded = std::numeric_limits<double>::max();
// Smallest positive double: "greater than zero" as an inclusive bound.
constexpr double kGeneratorPositive = std::numeric_limits<double>::denorm_min();
constexpr AuthoredProperty kGenerateProperties[]{
    // Trim.
    VECTO_GENERATOR_FIELD(VECTO_TRIM, kTrimStart, AnimationValueType::number, 0.0, 1.0,
        generator->start, store_generator_number(generator->start, value)),
    VECTO_GENERATOR_FIELD(VECTO_TRIM, kTrimEnd, AnimationValueType::number, 0.0, 1.0,
        generator->end, store_generator_number(generator->end, value)),
    VECTO_GENERATOR_FIELD(VECTO_TRIM, kTrimOffset, AnimationValueType::number, -kGeneratorUnbounded,
        kGeneratorUnbounded, generator->range_offset, store_generator_number(generator->range_offset, value)),
    VECTO_GENERATOR_FIELD(VECTO_TRIM, kTrimDistribution, AnimationValueType::text, 0.0, 0.0,
        std::string(range_distribution_name(generator->distribution)),
        store_generator_choice(generator->distribution, parse_range_distribution(std::get<std::string>(value)))),
    VECTO_GENERATOR_FIELD(VECTO_TRIM, "trim.reverse", AnimationValueType::boolean, 0.0, 0.0,
        generator->trim.reverse, store_generator_number(generator->trim.reverse, value)),
    VECTO_GENERATOR_FIELD(VECTO_TRIM, kTrimConnectedNetwork, AnimationValueType::boolean, 0.0, 0.0,
        generator->trim.connected_network, store_generator_number(generator->trim.connected_network, value)),
    VECTO_GENERATOR_FIELD(VECTO_TRIM, "trim.units", AnimationValueType::text, 0.0, 0.0,
        std::string(trim_units_name(generator->trim.units)),
        store_generator_choice(generator->trim.units, trim_units_from_name(std::get<std::string>(value)))),
#define VECTO_TRIM_PROPERTY(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER)                              \
    VECTO_GENERATOR_FIELD(VECTO_TRIM, "trim." ID, INTEGER ? AnimationValueType::integer : AnimationValueType::number, \
        double(LOW), double(HIGH), generator_number(generator->trim.MEMBER),                                \
        store_generator_number(generator->trim.MEMBER, value)),
#include "vecto/core/trim_properties.inc"
#undef VECTO_TRIM_PROPERTY
    // Extend Curve: mode keys store validated names and sample discretely.
    VECTO_GENERATOR_FIELD(VECTO_EXTEND, kExtendDistance, AnimationValueType::number, 0.0, kGeneratorUnbounded,
        generator->extend_distance, store_generator_number(generator->extend_distance, value)),
    VECTO_GENERATOR_FIELD(VECTO_EXTEND, kExtendStart, AnimationValueType::boolean, 0.0, 0.0,
        generator->extend_start, store_generator_number(generator->extend_start, value)),
    VECTO_GENERATOR_FIELD(VECTO_EXTEND, kExtendEnd, AnimationValueType::boolean, 0.0, 0.0,
        generator->extend_end, store_generator_number(generator->extend_end, value)),
    VECTO_GENERATOR_FIELD(VECTO_EXTEND, kExtendStabilize, AnimationValueType::boolean, 0.0, 0.0,
        generator->extend_stabilize, store_generator_number(generator->extend_stabilize, value)),
    VECTO_GENERATOR_FIELD(VECTO_EXTEND, kExtendFramesBack, AnimationValueType::integer, 0.0,
        double(kMaximumExtendStabilizationFrames), generator_number(generator->extend_frames_back),
        store_generator_number(generator->extend_frames_back, value)),
    VECTO_GENERATOR_FIELD(VECTO_EXTEND, kExtendFramesForward, AnimationValueType::integer, 0.0,
        double(kMaximumExtendStabilizationFrames), generator_number(generator->extend_frames_forward),
        store_generator_number(generator->extend_frames_forward, value)),
    VECTO_GENERATOR_FIELD(VECTO_EXTEND, kExtendMode, AnimationValueType::text, 0.0, 0.0,
        std::string(extend_curve_mode_name(generator->extend_mode)),
        store_generator_choice(generator->extend_mode, parse_extend_curve_mode(std::get<std::string>(value)))),
    // Halftone.
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.invert", AnimationValueType::boolean, 0.0, 0.0,
        generator->halftone.invert, store_generator_number(generator->halftone.invert, value)),
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.preserve_colors", AnimationValueType::boolean, 0.0, 0.0,
        generator->halftone.preserve_colors, store_generator_number(generator->halftone.preserve_colors, value)),
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.shape", AnimationValueType::text, 0.0, 0.0,
        std::string(kHalftoneShapes[static_cast<std::size_t>(generator->halftone.shape)]),
        store_generator_choice(generator->halftone.shape,
            generator_choice<HalftoneShape>(std::get<std::string>(value), kHalftoneShapes))),
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.channel", AnimationValueType::text, 0.0, 0.0,
        std::string(kHalftoneChannels[static_cast<std::size_t>(generator->halftone.channel)]),
        store_generator_choice(generator->halftone.channel,
            generator_choice<HalftoneChannel>(std::get<std::string>(value), kHalftoneChannels))),
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.order", AnimationValueType::text, 0.0, 0.0,
        std::string(halftone_mark_name(generator->halftone.order)),
        store_generator_choice(generator->halftone.order,
            parse_halftone_mark<HalftoneGlyphOrder>(std::get<std::string>(value)))),
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.fit", AnimationValueType::text, 0.0, 0.0,
        std::string(halftone_mark_name(generator->halftone.fit)),
        store_generator_choice(generator->halftone.fit,
            parse_halftone_mark<HalftoneGlyphFit>(std::get<std::string>(value)))),
    // Glyph text: discrete Step values, validated like the Halftone FX.
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.characters", AnimationValueType::text, 0.0, 0.0,
        generator->halftone.characters,
        store_halftone_text(generator->halftone.characters, value, valid_halftone_characters)),
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.font_family", AnimationValueType::text, 0.0, 0.0,
        generator->halftone.font_family,
        store_halftone_text(generator->halftone.font_family, value, [](std::string_view text) {
          return valid_halftone_font_name(text, false);
        })),
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone.font_style", AnimationValueType::text, 0.0, 0.0,
        generator->halftone.font_style,
        store_halftone_text(generator->halftone.font_style, value, [](std::string_view text) {
          return valid_halftone_font_name(text, true);
        })),
#define VECTO_HALFTONE_NUMBER(M, L, LOW, HIGH, D, I)                                                      \
    VECTO_GENERATOR_FIELD(VECTO_HALFTONE, "halftone." #M, I ? AnimationValueType::integer : AnimationValueType::number, \
        double(LOW), double(HIGH), generator_number(generator->halftone.M),                                 \
        store_generator_number(generator->halftone.M, value)),
#include "vecto/core/halftone_properties.inc"
#undef VECTO_HALFTONE_NUMBER
    // Speed Lines.
    VECTO_GENERATOR_FIELD(VECTO_SPEED_LINES, "speed_lines.frame_width", AnimationValueType::number, 1.0, kSpeedLinesMaximumFrame,
        generator->speed_lines.frame_width, store_generator_number(generator->speed_lines.frame_width, value)),
    VECTO_GENERATOR_FIELD(VECTO_SPEED_LINES, "speed_lines.frame_height", AnimationValueType::number, 1.0, kSpeedLinesMaximumFrame,
        generator->speed_lines.frame_height, store_generator_number(generator->speed_lines.frame_height, value)),
    VECTO_GENERATOR_FIELD(VECTO_SPEED_LINES, "speed_lines.layout", AnimationValueType::text, 0.0, 0.0,
        std::string(speed_lines_enum_name(generator->speed_lines.lines.layout)),
        store_generator_choice(generator->speed_lines.lines.layout,
            parse_speed_lines_enum<SpeedLinesLayout>(std::get<std::string>(value)))),
    VECTO_GENERATOR_FIELD(VECTO_SPEED_LINES, "speed_lines.style", AnimationValueType::text, 0.0, 0.0,
        std::string(speed_lines_enum_name(generator->speed_lines.lines.style)),
        store_generator_choice(generator->speed_lines.lines.style,
            parse_speed_lines_enum<SpeedLinesStyle>(std::get<std::string>(value)))),
    VECTO_GENERATOR_FIELD(VECTO_SPEED_LINES, "speed_lines.grow_from", AnimationValueType::text, 0.0, 0.0,
        std::string(speed_lines_enum_name(generator->speed_lines.lines.grow_from)),
        store_generator_choice(generator->speed_lines.lines.grow_from,
            parse_speed_lines_enum<SpeedLinesGrowFrom>(std::get<std::string>(value)))),
#define VECTO_SPEED_LINES_GENERATOR_NUMBER(M, D, LOW, HIGH, ...)                                          \
    VECTO_GENERATOR_FIELD(VECTO_SPEED_LINES, "speed_lines." #M, AnimationValueType::number, double(LOW), double(HIGH), \
        generator->speed_lines.lines.M, store_generator_number(generator->speed_lines.lines.M, value)),
    VECTO_SPEED_LINES_PROPERTIES(VECTO_SPEED_LINES_GENERATOR_NUMBER)
#undef VECTO_SPEED_LINES_GENERATOR_NUMBER
#define VECTO_SPEED_LINES_GENERATOR_INTEGER(M, D, LOW, HIGH, ...)                                         \
    VECTO_GENERATOR_FIELD(VECTO_SPEED_LINES, "speed_lines." #M, AnimationValueType::integer, double(LOW), double(HIGH), \
        generator_number(generator->speed_lines.lines.M), store_generator_number(generator->speed_lines.lines.M, value)),
    VECTO_SPEED_LINES_INTEGERS(VECTO_SPEED_LINES_GENERATOR_INTEGER)
#undef VECTO_SPEED_LINES_GENERATOR_INTEGER
    // Circle Packing.
#define VECTO_CIRCLE_NUMBER(M, L, LOW, HIGH, D, I)                                                        \
    VECTO_GENERATOR_FIELD(VECTO_PACKING, "circle_packing." #M, I ? AnimationValueType::integer : AnimationValueType::number, \
        double(LOW), double(HIGH), generator_number(generator->circle_packing.M),                           \
        store_generator_number(generator->circle_packing.M, value)),
#include "vecto/core/circle_packing_numbers.inc"
#undef VECTO_CIRCLE_NUMBER
#define VECTO_CIRCLE_CHOICE(M, L, T, D, N)                                                                \
    VECTO_GENERATOR_FIELD(VECTO_PACKING, "circle_packing." #M, AnimationValueType::text, 0.0, 0.0,         \
        std::string(N[static_cast<unsigned>(generator->circle_packing.M)]),                                 \
        store_generator_choice(generator->circle_packing.M, generator_choice<T>(std::get<std::string>(value), N))),
#include "vecto/core/circle_packing_choices.inc"
#undef VECTO_CIRCLE_CHOICE
    // Growth.
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K)                                               \
    VECTO_GENERATOR_FIELD(growth_generator_of<K>, "growth." #M,                                             \
        I ? AnimationValueType::integer : AnimationValueType::number, double(LOW), double(HIGH),            \
        growth_value<I>(generator->growth.M), store_growth_value<I>(generator->growth.M, value)),
#define VECTO_GROWTH_BOOL(M, L, S, D, K)                                                                  \
    VECTO_GENERATOR_FIELD(growth_generator_of<K>, "growth." #M, AnimationValueType::boolean, 0.0, 0.0,      \
        generator->growth.M, store_generator_number(generator->growth.M, value)),
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
    // Resampler.
    VECTO_GENERATOR_FIELD(VECTO_RESAMPLER, kResampleMode, AnimationValueType::text, 0.0, 0.0,
        std::string(resample_mode_name(generator->resample_mode)),
        store_generator_choice(generator->resample_mode, parse_resample_mode(std::get<std::string>(value)))),
    VECTO_GENERATOR_FIELD(VECTO_RESAMPLER, kResampleSpacing, AnimationValueType::number, kGeneratorPositive,
        kGeneratorUnbounded, generator->spacing, store_generator_number(generator->spacing, value)),
    VECTO_GENERATOR_FIELD(VECTO_RESAMPLER, kResampleTolerance, AnimationValueType::number, kGeneratorPositive,
        kGeneratorUnbounded, generator->tolerance, store_generator_number(generator->tolerance, value)),
    // Flow Trails.
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowNoiseEnabled, AnimationValueType::boolean, 0.0, 0.0,
        generator->trail_noise_enabled, store_generator_number(generator->trail_noise_enabled, value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowAlignment, AnimationValueType::text, 0.0, 0.0,
        std::string(outline_alignment_name(generator->trail_alignment)),
        store_generator_choice(generator->trail_alignment, parse_outline_alignment(std::get<std::string>(value)))),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowCopies, AnimationValueType::integer, 1.0, 256.0,
        generator_number(generator->trail_copies), store_generator_number(generator->trail_copies, value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowSeed, AnimationValueType::integer, 0.0,
        double(std::numeric_limits<std::uint32_t>::max()), generator_number(generator->trail_seed),
        store_generator_number(generator->trail_seed, value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowWarpDetail, AnimationValueType::integer, 1.0, 32.0,
        generator_number(generator->trail_warp_detail), store_generator_number(generator->trail_warp_detail, value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowStrength, AnimationValueType::number, 0.0, kGeneratorUnbounded,
        generator->trail_strength, store_generator_number(generator->trail_strength, value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowNormalOffset, AnimationValueType::number, -kGeneratorUnbounded,
        kGeneratorUnbounded, generator->trail_normal_offset, store_generator_number(generator->trail_normal_offset, value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowProfileStart, AnimationValueType::number, 0.0, 1.0,
        generator->trail_profile[0], store_generator_number(generator->trail_profile[0], value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowProfileMiddle, AnimationValueType::number, 0.0, 1.0,
        generator->trail_profile[1], store_generator_number(generator->trail_profile[1], value)),
    VECTO_GENERATOR_FIELD(VECTO_FLOW, kFlowProfileEnd, AnimationValueType::number, 0.0, 1.0,
        generator->trail_profile[2], store_generator_number(generator->trail_profile[2], value)),
};
#undef VECTO_GENERATOR_FIELD
#undef VECTO_TRIM
#undef VECTO_EXTEND
#undef VECTO_HALFTONE
#undef VECTO_SPEED_LINES
#undef VECTO_PACKING
#undef VECTO_RESAMPLER
#undef VECTO_FLOW
