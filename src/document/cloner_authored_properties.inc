// Included by authored_properties.cpp: Cloner and Point Generator layout channels.
// References and colors are intentionally not discrete strings: they need stable
// component addressing / color-space interpolation rather than accidental enum animation.
const PointGenerationIntent* cloner_generation(const Document& document, const Uuid& owner) noexcept {
  if (const auto* point = document.find_point_generator(owner)) return point;
  const auto* generator = document.find_generate_modifier(owner);
  return generator && clones_child_sources(generator->kind) ? generator : nullptr;
}
PointGenerationIntent* mutable_cloner_generation(Document& document, const Uuid& owner) {
  if (auto* point = document.mutable_find<PointGeneratorIntent>(owner)) return point;
  auto* generator = document.mutable_find<GenerateModifierIntent>(owner);
  return generator && clones_child_sources(generator->kind) ? generator : nullptr;
}

template <typename T> constexpr std::int64_t cloner_enum_max() {
  if constexpr (std::is_same_v<T, ClonerDistribution>) return 3;
  else if constexpr (std::is_same_v<T, ClonerGridAnchor>) return 8;
  else if constexpr (std::is_same_v<T, ClonerRadialOrientation> ||
                     std::is_same_v<T, ClonerSingleCopyPosition>) return 2;
  else if constexpr (std::is_same_v<T, ClonerAreaShape>) return 8;
  else if constexpr (std::is_same_v<T, ClonerPathMethod>) return 3;
  else if constexpr (std::is_same_v<T, ClonerViewportDisplay>) return 4;
  else {
    static_assert(std::is_same_v<T, ClonerSourceMode> || std::is_same_v<T, ClonerRadialPattern> ||
        std::is_same_v<T, ClonerGridSpacingMode> || std::is_same_v<T, ClonerAreaPlacement> ||
        std::is_same_v<T, ClonerAreaAmount> || std::is_same_v<T, ClonerPathRangeScope> ||
        std::is_same_v<T, ClonerPathOrientation> || std::is_same_v<T, ClonerAppearanceScope>);
    return 1;
  }
}
template <typename T> constexpr AnimationValueType cloner_type() {
  if constexpr (std::is_same_v<T, bool>) return AnimationValueType::boolean;
  else if constexpr (std::is_enum_v<T> || std::is_integral_v<T>) return AnimationValueType::integer;
  else return AnimationValueType::number;
}
template <typename T> constexpr double cloner_minimum() {
  if constexpr (std::is_enum_v<T>) return 0.0;
  else if constexpr (std::is_integral_v<T>) return static_cast<double>(std::numeric_limits<T>::min());
  else return std::numeric_limits<double>::lowest();
}
template <typename T> constexpr double cloner_maximum() {
  if constexpr (std::is_enum_v<T>) return static_cast<double>(cloner_enum_max<T>());
  else if constexpr (std::is_integral_v<T>) return static_cast<double>(std::numeric_limits<T>::max());
  else return std::numeric_limits<double>::max();
}
// Scale converts stored radii to the diameters the UI and tracks use.
template <typename T> AnimationValue cloner_value(T member, double scale) {
  if constexpr (std::is_same_v<T, bool>) return member;
  else if constexpr (std::is_enum_v<T> || std::is_integral_v<T>) return static_cast<std::int64_t>(member);
  else return member * scale;
}
template <typename T> void store_cloner_value(T& member, const AnimationValue& value, double scale) {
  if constexpr (std::is_same_v<T, bool>) member = std::get<bool>(value);
  else if constexpr (std::is_enum_v<T> || std::is_integral_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
  else member = std::get<double>(value) * (1.0 / scale);
}
enum class ClonerRadiusSource : std::uint8_t { radial_y, area_width, other };
constexpr ClonerRadiusSource cloner_radius_source(std::string_view id) {
  return id == kClonerRadialRadiusY ? ClonerRadiusSource::radial_y
      : id == kClonerAreaWidth ? ClonerRadiusSource::area_width : ClonerRadiusSource::other;
}
// Linked radii follow the edited one; the whole intent must stay valid.
template <ClonerRadiusSource Source, class Assign>
bool write_cloner(Document& document, const Uuid& owner, Assign assign) {
  auto* source = mutable_cloner_generation(document, owner);
  if (!source) return false;
  PointGenerationIntent candidate = *source;
  assign(candidate);
  if (candidate.cloner_radial_linked_radii) {
    if constexpr (Source == ClonerRadiusSource::radial_y)
      candidate.cloner_radial_radius = candidate.cloner_radial_radius_y;
    else candidate.cloner_radial_radius_y = candidate.cloner_radial_radius;
  }
  if constexpr (Source == ClonerRadiusSource::area_width)
    if (candidate.cloner_area_linked_radii) candidate.cloner_area_radius.y = candidate.cloner_area_radius.x;
  if (!valid_cloner_intent(candidate)) return false;
  *source = std::move(candidate);
  return true;
}

#define VECTO_CLONER_T(MEMBER) std::remove_cvref_t<decltype(std::declval<PointGenerationIntent&>().MEMBER)>
#define VECTO_CLONER_FIELD(ID, MEMBER, SCALE)                                                  \
  AuthoredProperty{ID, cloner_type<VECTO_CLONER_T(MEMBER)>(), cloner_minimum<VECTO_CLONER_T(MEMBER)>(), \
      cloner_maximum<VECTO_CLONER_T(MEMBER)>(), false, false,                                    \
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept                                \
          -> std::optional<AnimationValue> {                                                   \
        const auto* cloner = cloner_generation(document, owner);                               \
        if (!cloner) return std::nullopt;                                                      \
        return cloner_value(cloner->MEMBER, SCALE);                                            \
      },                                                                                       \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {                 \
        return write_cloner<cloner_radius_source(ID)>(document, owner,                         \
            [&](PointGenerationIntent& cloner) { store_cloner_value(cloner.MEMBER, value, SCALE); }); \
      },                                                                                       \
      false, SamplePass::ordinary, nullptr, SampleFinalize::none, nullptr, nullptr,             \
      /* Decoding assigns without linking radii; the whole intent is validated afterwards. */  \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) { \
        auto* cloner = mutable_cloner_generation(document, owner);                             \
        if (!cloner) return false;                                                             \
        store_cloner_value(cloner->MEMBER, value, SCALE);                                      \
        return true;                                                                           \
      }}
constexpr AuthoredProperty kClonerProperties[]{
    VECTO_CLONER_FIELD(kClonerDistribution, cloner_distribution, 1.0),
    VECTO_CLONER_FIELD(kClonerSourceMode, cloner_source_mode, 1.0),
    VECTO_CLONER_FIELD(kClonerSourceSeed, cloner_source_seed, 1.0),
    VECTO_CLONER_FIELD(kClonerResetCoordinates, cloner_reset_coordinates, 1.0),
    VECTO_CLONER_FIELD(kClonerPositionX, cloner_position.x, 1.0),
    VECTO_CLONER_FIELD(kClonerPositionY, cloner_position.y, 1.0),
    VECTO_CLONER_FIELD(kClonerRotation, cloner_rotation, 1.0),
    VECTO_CLONER_FIELD(kClonerScaleX, cloner_scale.x, 1.0),
    VECTO_CLONER_FIELD(kClonerScaleY, cloner_scale.y, 1.0),
    VECTO_CLONER_FIELD(kClonerPositionZ, cloner_spatial.position_z, 1.0),
    VECTO_CLONER_FIELD(kClonerRotationX, cloner_spatial.rotation_x, 1.0),
    VECTO_CLONER_FIELD(kClonerRotationY, cloner_spatial.rotation_y, 1.0),
    VECTO_CLONER_FIELD(kClonerScaleZ, cloner_spatial.scale_z, 1.0),
    VECTO_CLONER_FIELD(kClonerUseBaseline, cloner_use_baseline, 1.0),
    VECTO_CLONER_FIELD(kClonerAppearanceScope, cloner_appearance_scope, 1.0),
    VECTO_CLONER_FIELD(kClonerViewportDisplay, cloner_viewport_display, 1.0),
    VECTO_CLONER_FIELD(kClonerShowIndices, cloner_show_indices, 1.0),
    VECTO_CLONER_FIELD(kClonerShowReference, cloner_show_reference, 1.0),
    VECTO_CLONER_FIELD("cloner.transform.value", cloner_value, 1.0),
    VECTO_CLONER_FIELD("cloner.transform.opacity", cloner_opacity, 1.0),
    VECTO_CLONER_FIELD(kClonerGridCountX, cloner_grid_count_x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridCountY, cloner_grid_count_y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridCountZ, cloner_grid_count_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridSpacingMode, cloner_grid_spacing_mode, 1.0),
    VECTO_CLONER_FIELD(kClonerGridSpacingX, cloner_grid_spacing.x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridSpacingY, cloner_grid_spacing.y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridSpacingZ, cloner_grid_spacing_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridWrapOffsets, cloner_grid_wrap_offsets, 1.0),
    VECTO_CLONER_FIELD(kClonerGridOddRowX, cloner_grid_odd_row_x_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerGridEvenRowX, cloner_grid_even_row_x_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerGridOddColumnY, cloner_grid_odd_column_y_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerGridEvenColumnY, cloner_grid_even_column_y_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepPositionX, cloner_grid_x_step.position.x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepPositionY, cloner_grid_x_step.position.y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepRotation, cloner_grid_x_step.rotation, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepScaleX, cloner_grid_x_step.scale.x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepScaleY, cloner_grid_x_step.scale.y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepPositionX, cloner_grid_y_step.position.x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepPositionY, cloner_grid_y_step.position.y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepRotation, cloner_grid_y_step.rotation, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepScaleX, cloner_grid_y_step.scale.x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepScaleY, cloner_grid_y_step.scale.y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepPositionZ, cloner_grid_x_step.spatial.position_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepRotationX, cloner_grid_x_step.spatial.rotation_x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepRotationY, cloner_grid_x_step.spatial.rotation_y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridXStepScaleZ, cloner_grid_x_step.spatial.scale_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepPositionZ, cloner_grid_y_step.spatial.position_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepRotationX, cloner_grid_y_step.spatial.rotation_x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepRotationY, cloner_grid_y_step.spatial.rotation_y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridYStepScaleZ, cloner_grid_y_step.spatial.scale_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepPositionX, cloner_grid_z_step.position.x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepPositionY, cloner_grid_z_step.position.y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepPositionZ, cloner_grid_z_step.spatial.position_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepRotation, cloner_grid_z_step.rotation, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepRotationX, cloner_grid_z_step.spatial.rotation_x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepRotationY, cloner_grid_z_step.spatial.rotation_y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepScaleX, cloner_grid_z_step.scale.x, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepScaleY, cloner_grid_z_step.scale.y, 1.0),
    VECTO_CLONER_FIELD(kClonerGridZStepScaleZ, cloner_grid_z_step.spatial.scale_z, 1.0),
    VECTO_CLONER_FIELD(kClonerGridAnchor, cloner_grid_anchor, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialCount, cloner_radial_count, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialRadius, cloner_radial_radius, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialRadiusY, cloner_radial_radius_y, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialLinkedRadii, cloner_radial_linked_radii, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialStartAngle, cloner_radial_start_angle, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialEndAngle, cloner_radial_end_angle, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialAlign, cloner_radial_align, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialOrientation, cloner_radial_orientation, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialFlip, cloner_radial_flip_direction, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialNormalOffset, cloner_radial_normal_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialPhase, cloner_radial_phase, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialVariation, cloner_radial_angular_variation, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialSeed, cloner_radial_seed, 1.0),
    VECTO_CLONER_FIELD(kClonerRadialSingle, cloner_radial_single_copy, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaShape, cloner_area_shape, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaInnerRadius, cloner_area_inner_radius, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaPlacement, cloner_area_placement, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaSpacingX, cloner_area_spacing.x, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaSpacingY, cloner_area_spacing.y, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaOddRowOffset, cloner_area_odd_row_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaEvenRowOffset, cloner_area_even_row_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaPhaseX, cloner_area_phase.x, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaPhaseY, cloner_area_phase.y, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaAmount, cloner_area_amount, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaCount, cloner_area_count, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaDensity, cloner_area_density, 1.0),
    VECTO_CLONER_FIELD(kClonerAreaSeed, cloner_area_seed, 1.0),
    VECTO_CLONER_FIELD(kClonerPathContour, cloner_path_contour, 1.0),
    VECTO_CLONER_FIELD(kClonerPathRangeScope, cloner_path_range_scope, 1.0),
    VECTO_CLONER_FIELD(kClonerPathMethod, cloner_path_method, 1.0),
    VECTO_CLONER_FIELD(kClonerPathCount, cloner_path_count, 1.0),
    VECTO_CLONER_FIELD(kClonerPathStep, cloner_path_step, 1.0),
    VECTO_CLONER_FIELD(kClonerPathPerSegment, cloner_path_per_segment, 1.0),
    VECTO_CLONER_FIELD(kClonerPathStart, cloner_path_start, 1.0),
    VECTO_CLONER_FIELD(kClonerPathEnd, cloner_path_end, 1.0),
    VECTO_CLONER_FIELD(kClonerPathAlongOffset, cloner_path_along_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerPathSpeed, cloner_path_speed, 1.0),
    VECTO_CLONER_FIELD(kClonerPathSpeedVariation, cloner_path_speed_variation, 1.0),
    VECTO_CLONER_FIELD(kClonerPathNormalOffset, cloner_path_normal_offset, 1.0),
    VECTO_CLONER_FIELD(kClonerPathLoop, cloner_path_loop, 1.0),
    VECTO_CLONER_FIELD(kClonerPathOrientation, cloner_path_orientation, 1.0),
    VECTO_CLONER_FIELD(kClonerPathReverse, cloner_path_reverse, 1.0),
    VECTO_CLONER_FIELD(kClonerPathVariation, cloner_path_offset_variation, 1.0),
    VECTO_CLONER_FIELD(kClonerPathSeed, cloner_path_seed, 1.0),
    VECTO_CLONER_FIELD(kClonerPathSingle, cloner_path_single_copy, 1.0),
    VECTO_CLONER_FIELD(kClonerPointCloudDensity, cloner_point_cloud_density, 1.0),
    VECTO_CLONER_FIELD(kClonerPointCloudSeed, cloner_point_cloud_seed, 1.0),
    VECTO_CLONER_FIELD(kClonerPointCloudUseRotation, cloner_point_cloud_use_rotation, 1.0),
#define VECTO_LAYOUT_NUMBER(ID, KEY, MEMBER, ...) VECTO_CLONER_FIELD(ID, MEMBER, 1.0),
#define VECTO_LAYOUT_COUNT VECTO_LAYOUT_NUMBER
#define VECTO_LAYOUT_BOOL VECTO_LAYOUT_NUMBER
#define VECTO_LAYOUT_ENUM VECTO_LAYOUT_NUMBER
#include "vecto/core/point_layout_properties.inc"
#undef VECTO_LAYOUT_NUMBER
#undef VECTO_LAYOUT_COUNT
#undef VECTO_LAYOUT_BOOL
#undef VECTO_LAYOUT_ENUM
    VECTO_CLONER_FIELD(kClonerAreaWidth, cloner_area_radius.x, 2.0),
    VECTO_CLONER_FIELD(kClonerAreaHeight, cloner_area_radius.y, 2.0),
};
#undef VECTO_CLONER_FIELD
#undef VECTO_CLONER_T
