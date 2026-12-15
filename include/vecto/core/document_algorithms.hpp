#pragma once

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

// Included by document.hpp after the authoritative document types are complete.
// Keep renderer-independent document validation, parsing, and transform APIs here.
namespace vecto::core {

void migrate_packing_field_references(GenerateModifierIntent& value);

// Candidate-only absolute reversal; stale stable anchors leave the recipe intact.
[[nodiscard]] bool set_blend_source_reversal(const Document& document,
    BlendIntent& blend, bool source_a, bool reversed) noexcept;

[[nodiscard]] bool is_finite(double value) noexcept;
[[nodiscard]] AffineTransform affine_from(const TransformIntent& value) noexcept;
[[nodiscard]] AffineTransform compose(AffineTransform parent, AffineTransform local) noexcept;
[[nodiscard]] std::optional<AffineTransform> inverse(AffineTransform value) noexcept;
[[nodiscard]] Point transform_point(AffineTransform value, Point point) noexcept;
[[nodiscard]] std::optional<TransformIntent> decompose(AffineTransform value,
                                                       Point origin = {}) noexcept;
[[nodiscard]] std::string_view visibility_name(Visibility value) noexcept;
[[nodiscard]] std::optional<Visibility> parse_visibility(std::string_view value) noexcept;
[[nodiscard]] std::string_view foundation_contract() noexcept;

[[nodiscard]] bool valid_utf8(std::string_view value) noexcept;
[[nodiscard]] bool utf8_boundary(std::string_view value, std::size_t offset) noexcept;
[[nodiscard]] bool valid_text_intent(const TextIntent& value) noexcept;
[[nodiscard]] std::vector<TextSpan> normalize_text_spans(
    std::vector<TextSpan> spans, const TextIntent& base);
[[nodiscard]] bool replace_text_range(TextIntent& value, std::size_t start,
                                      std::size_t end, std::string_view replacement,
                                      TextStyleOverride typing = {});
// Sets the whole content, replacing only the changed middle so the unchanged start
// and end keep their styles (the inspector's Text field).
[[nodiscard]] bool edit_text_content(TextIntent& value, std::string_view content);
[[nodiscard]] bool apply_text_style(TextIntent& value, std::size_t start,
                                    std::size_t end, TextStyleOverride style);
[[nodiscard]] std::string_view text_alignment_name(TextAlignment value) noexcept;
[[nodiscard]] std::optional<TextAlignment> parse_text_alignment(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view text_layout_mode_name(TextLayoutMode value) noexcept;
[[nodiscard]] std::optional<TextLayoutMode> parse_text_layout_mode(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view bend_axis_name(BendAxis value) noexcept;
[[nodiscard]] std::optional<BendAxis> parse_bend_axis(std::string_view value) noexcept;
[[nodiscard]] std::string_view bend_mode_name(BendMode value) noexcept;
[[nodiscard]] std::optional<BendMode> parse_bend_mode(std::string_view value) noexcept;
[[nodiscard]] std::string_view spline_fit_mode_name(SplineFitMode value) noexcept;
[[nodiscard]] std::optional<SplineFitMode> parse_spline_fit_mode(std::string_view value) noexcept;
[[nodiscard]] std::string_view spline_boundary_mode_name(SplineBoundaryMode value) noexcept;
[[nodiscard]] std::optional<SplineBoundaryMode> parse_spline_boundary_mode(std::string_view value) noexcept;
[[nodiscard]] std::string_view deformer_kind_name(DeformerKind value) noexcept;
[[nodiscard]] std::optional<DeformerKind> parse_deformer_kind(std::string_view value) noexcept;
[[nodiscard]] std::string_view deformer_targets_name(DeformerTargets value) noexcept;
[[nodiscard]] std::optional<DeformerTargets> parse_deformer_targets(
    std::string_view value) noexcept;
[[nodiscard]] DeformerTargets default_deformer_targets(DeformerKind kind) noexcept;
[[nodiscard]] bool deformer_targets_geometry(DeformerTargets value) noexcept;
[[nodiscard]] bool deformer_targets_material(DeformerTargets value) noexcept;
[[nodiscard]] std::string_view deformer_space_mode_name(
    DeformerSpaceMode value) noexcept;
[[nodiscard]] std::optional<DeformerSpaceMode> parse_deformer_space_mode(
    std::string_view value) noexcept;
[[nodiscard]] bool deformer_has_material_point_map(const BendIntent& value) noexcept;
[[nodiscard]] std::string_view deformer_material_mapping_reason(
    const BendIntent& value) noexcept;
[[nodiscard]] std::string_view noise_direction_name(NoiseDirection value) noexcept;
[[nodiscard]] std::optional<NoiseDirection> parse_noise_direction(std::string_view value) noexcept;
[[nodiscard]] std::vector<GridWarpKnot> make_identity_grid_warp(
    std::uint32_t columns, std::uint32_t rows);
[[nodiscard]] bool valid_deformer_intent(const BendIntent& value) noexcept;
[[nodiscard]] std::string_view boolean_mode_name(BooleanMode value) noexcept;
[[nodiscard]] std::optional<BooleanMode> parse_boolean_mode(std::string_view value) noexcept;
[[nodiscard]] std::string_view compound_winding_rule_name(
    CompoundWindingRule value) noexcept;
[[nodiscard]] std::optional<CompoundWindingRule> parse_compound_winding_rule(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view punch_exit_name(PunchExit value) noexcept;
[[nodiscard]] std::optional<PunchExit> parse_punch_exit(std::string_view value) noexcept;
[[nodiscard]] std::string_view punch_output_name(PunchOutput value) noexcept;
[[nodiscard]] std::optional<PunchOutput> parse_punch_output(std::string_view value) noexcept;
[[nodiscard]] std::string_view generate_modifier_kind_name(GenerateModifierKind value) noexcept;
[[nodiscard]] std::optional<GenerateModifierKind> parse_generate_modifier_kind(std::string_view value) noexcept;
[[nodiscard]] std::string_view cloner_distribution_name(ClonerDistribution value) noexcept;
[[nodiscard]] std::optional<ClonerDistribution> parse_cloner_distribution(std::string_view value) noexcept;
[[nodiscard]] std::string_view generate_line_join_name(GenerateLineJoin value) noexcept;
[[nodiscard]] std::string_view vertex_bevel_style_name(VertexBevelStyle value) noexcept;
[[nodiscard]] std::optional<VertexBevelStyle> parse_vertex_bevel_style(std::string_view value) noexcept;
[[nodiscard]] std::optional<GenerateLineJoin> parse_generate_line_join(std::string_view value) noexcept;
[[nodiscard]] std::string_view outline_output_mode_name(OutlineOutputMode value) noexcept;
[[nodiscard]] std::optional<OutlineOutputMode> parse_outline_output_mode(std::string_view value) noexcept;
[[nodiscard]] std::string_view outline_alignment_name(OutlineAlignment value) noexcept;
[[nodiscard]] std::optional<OutlineAlignment> parse_outline_alignment(std::string_view value) noexcept;
[[nodiscard]] std::string_view extrude_projection_name(ExtrudeProjection value) noexcept;
[[nodiscard]] std::optional<ExtrudeProjection> parse_extrude_projection(std::string_view value) noexcept;
[[nodiscard]] std::string_view resample_mode_name(ResampleMode value) noexcept;
[[nodiscard]] std::optional<ResampleMode> parse_resample_mode(std::string_view value) noexcept;
[[nodiscard]] std::string_view extend_curve_mode_name(ExtendCurveMode value) noexcept;
[[nodiscard]] std::optional<ExtendCurveMode> parse_extend_curve_mode(std::string_view value) noexcept;
[[nodiscard]] std::string_view range_distribution_name(RangeDistribution value) noexcept;
[[nodiscard]] std::optional<RangeDistribution> parse_range_distribution(std::string_view value) noexcept;
[[nodiscard]] std::string_view symmetry_pattern_name(SymmetryPattern value) noexcept;
[[nodiscard]] std::optional<SymmetryPattern> parse_symmetry_pattern(std::string_view value) noexcept;
[[nodiscard]] std::string_view primitive_kind_name(PrimitiveKind value) noexcept;
[[nodiscard]] std::optional<PrimitiveKind> parse_primitive_kind(std::string_view value) noexcept;
[[nodiscard]] std::string_view grid_spacing_mode_name(GridSpacingMode value) noexcept;
[[nodiscard]] std::optional<GridSpacingMode> parse_grid_spacing_mode(
    std::string_view value) noexcept;
[[nodiscard]] Point primitive_grid_spacing(const PrimitiveIntent& value) noexcept;
void set_primitive_grid_spacing(PrimitiveIntent& value, bool x_axis,
                                double spacing) noexcept;
void set_primitive_grid_segments(PrimitiveIntent& value, bool x_axis,
                                 std::uint32_t segments) noexcept;
[[nodiscard]] std::string_view stroke_cap_name(StrokeCap value) noexcept;
[[nodiscard]] std::optional<StrokeCap> parse_stroke_cap(std::string_view value) noexcept;
[[nodiscard]] std::string_view appearance_entry_kind_name(
    AppearanceEntryKind value) noexcept;
[[nodiscard]] std::optional<AppearanceEntryKind> parse_appearance_entry_kind(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view effect_type_name(EffectType value) noexcept;
[[nodiscard]] std::string_view effect_type_display_name(EffectType value) noexcept;
[[nodiscard]] EffectType parse_effect_type(std::string_view value) noexcept;
[[nodiscard]] EffectCategory effect_category(EffectType value) noexcept;
[[nodiscard]] std::string_view effect_category_name(EffectCategory value) noexcept;
[[nodiscard]] std::string_view radial_blur_mode_name(RadialBlurMode value) noexcept;
[[nodiscard]] std::optional<RadialBlurMode> parse_radial_blur_mode(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view film_grain_mapping_name(
    FilmGrainMapping value) noexcept;
[[nodiscard]] std::optional<FilmGrainMapping> parse_film_grain_mapping(
    std::string_view value) noexcept;
// Compatibility names for the shared BlendMode persistence API.
[[nodiscard]] std::string_view effect_blend_mode_name(EffectBlendMode value) noexcept;
[[nodiscard]] std::optional<EffectBlendMode> parse_effect_blend_mode(
    std::string_view value) noexcept;
[[nodiscard]] bool valid_appearance_entry(const AppearanceEntry& value) noexcept;
[[nodiscard]] bool valid_effect_entry(const EffectEntry& value) noexcept;
[[nodiscard]] bool valid_primitive_intent(const PrimitiveIntent& value) noexcept;
[[nodiscard]] bool valid_generate_modifier(const GenerateModifierIntent& value) noexcept;
[[nodiscard]] bool valid_path_intent(const PathIntent& value) noexcept;
void prune_point_selection_tags(PathIntent& path);
[[nodiscard]] std::string_view path_point_type_name(PathPointType value) noexcept;
[[nodiscard]] std::optional<PathPointType> parse_path_point_type(
    std::string_view value) noexcept;

}  // namespace vecto::core
