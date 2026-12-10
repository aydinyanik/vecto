// Included by authored_properties.cpp: primitive shape channels,
// including the QR Code and Pattern Grid spec tables. A shape channel is carried
// by the kinds primitive_property_kinds names. Primitive writes edit a copy and
// keep it only while the whole intent stays valid; decoding stores plain values
// and validates each intent once every record is stored. bend.strength is a
// procedural deformer parameter (Bend and Twist) and migrates with that family.
void link_grid_spacing(PrimitiveIntent& primitive, bool linked) noexcept {
  primitive.grid_spacing_linked = linked;
  if (linked && primitive.grid_x_segments && primitive.grid_y_segments)
    primitive.height = primitive_grid_spacing(primitive).x * primitive.grid_y_segments;
}
template <class Assign>
bool write_primitive(Document& document, const Uuid& owner, Assign assign) {
  auto* source = document.mutable_find<PrimitiveIntent>(owner);
  if (!source) return false;
  PrimitiveIntent primitive = *source;
  if (!assign(primitive) || !valid_primitive_intent(primitive)) return false;
  *source = std::move(primitive);
  return true;
}

// ASSIGN applies a sample and may maintain derived fields; STORE assigns a
// decoded value as is.
#define VECTO_PRIMITIVE_FIELD(ID, TYPE, LOW, HIGH, READ, ASSIGN, STORE, TWEEN, PASS)            \
  with_store(AuthoredProperty{ID, TYPE, LOW, HIGH, false, false,                              \
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept       \
          -> std::optional<AnimationValue> {                                                     \
        constexpr std::uint64_t kinds = primitive_property_kinds(ID);                            \
        const auto* found = document.find_primitive(owner);                                      \
        if (!found || !primitive_kind_in(kinds, found->kind)) return std::nullopt;               \
        const auto& primitive = *found;                                                          \
        return READ;                                                                             \
      },                                                                                         \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) { \
        static constexpr std::uint64_t kinds = primitive_property_kinds(ID);                     \
        return write_primitive(document, owner, [&](PrimitiveIntent& primitive) {                \
          if (!primitive_kind_in(kinds, primitive.kind)) return false;                           \
          ASSIGN;                                                                                \
          return true;                                                                           \
        });                                                                                      \
      },                                                                                         \
      TWEEN, PASS},                                                                              \
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) { \
        constexpr std::uint64_t kinds = primitive_property_kinds(ID);                            \
        auto* found = document.mutable_find<PrimitiveIntent>(owner);                             \
        if (!found || !primitive_kind_in(kinds, found->kind)) return false;                      \
        auto& primitive = *found;                                                                \
        STORE;                                                                                   \
        return true;                                                                             \
      })
#define VECTO_PRIMITIVE_NUMBER(ID, MEMBER)                                                       \
  VECTO_PRIMITIVE_FIELD(ID, AnimationValueType::number, std::numeric_limits<double>::lowest(),     \
      std::numeric_limits<double>::max(), primitive.MEMBER, primitive.MEMBER = std::get<double>(value), \
      primitive.MEMBER = std::get<double>(value), false, SamplePass::ordinary)
#define VECTO_PRIMITIVE_COUNT(ID, MEMBER)                                                        \
  VECTO_PRIMITIVE_FIELD(ID, AnimationValueType::integer, 0.0,                                    \
      double(std::numeric_limits<std::uint32_t>::max()), static_cast<std::int64_t>(primitive.MEMBER), \
      primitive.MEMBER = static_cast<std::uint32_t>(std::get<std::int64_t>(value)),              \
      primitive.MEMBER = static_cast<std::uint32_t>(std::get<std::int64_t>(value)), false,       \
      SamplePass::ordinary)
// Grid modes and linking govern numeric sampling, so they apply first.
#define VECTO_PRIMITIVE_MODE(ID, MEMBER)                                                         \
  VECTO_PRIMITIVE_FIELD(ID, AnimationValueType::boolean, 0.0, 0.0, primitive.MEMBER,             \
      primitive.MEMBER = std::get<bool>(value), primitive.MEMBER = std::get<bool>(value), false, \
      SamplePass::modes)

constexpr AuthoredProperty kPrimitiveProperties[]{
    // Shape geometry.
    VECTO_PRIMITIVE_NUMBER(kPrimitiveWidth, width),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveSize, size),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveHeight, height),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveLissajousPhase, lissajous_phase),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveHypocycloidPhase, hypocycloid_phase),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveRadius, radius),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveInnerRadius, inner_radius),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveStartAngle, start_angle),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveSweepAngle, sweep_angle),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveCornerRadius, corner_radius),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveInnerCornerRadius, inner_corner_radius),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveThickness, thickness),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveHeadLength, head_length),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveHoleRadius, hole_radius),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveTopWidth, top_width),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveSkew, skew),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveMaterialDisplacementScale, material_displacement_scale),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveMaterialDisplacementMidlevel, material_displacement_midlevel),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveGridRandomOffsetX, grid_random_offset.x),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveGridRandomOffsetY, grid_random_offset.y),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveGridRandomScale, grid_random_scale),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveGridRandomScaleBias, grid_random_scale_bias),
    VECTO_PRIMITIVE_NUMBER(kPrimitiveGridRandomRotation, grid_random_rotation),
    // Counts. Point and segment counts interpolate and round.
    VECTO_PRIMITIVE_FIELD(kPrimitivePointCount, AnimationValueType::integer, 3.0, 1024.0,
        static_cast<std::int64_t>(primitive.point_count),
        primitive.point_count = static_cast<std::uint32_t>(std::get<std::int64_t>(value)),
        primitive.point_count = static_cast<std::uint32_t>(std::get<std::int64_t>(value)), true,
        SamplePass::ordinary),
    VECTO_PRIMITIVE_COUNT(kPrimitiveRoseNumerator, rose_numerator),
    VECTO_PRIMITIVE_COUNT(kPrimitiveRoseDenominator, rose_denominator),
    VECTO_PRIMITIVE_COUNT(kPrimitiveMaurerRoseN, maurer_rose_n),
    VECTO_PRIMITIVE_COUNT(kPrimitiveMaurerRoseD, maurer_rose_d),
    VECTO_PRIMITIVE_COUNT(kPrimitiveLissajousFrequencyX, lissajous_frequency_x),
    VECTO_PRIMITIVE_COUNT(kPrimitiveLissajousFrequencyY, lissajous_frequency_y),
    VECTO_PRIMITIVE_COUNT(kPrimitiveHypocycloidCusps, hypocycloid_cusps),
    VECTO_PRIMITIVE_COUNT(kPrimitiveHypocycloidLevels, hypocycloid_levels),
    VECTO_PRIMITIVE_COUNT(kPrimitiveFractalOrder, fractal_order),
    VECTO_PRIMITIVE_COUNT(kPrimitiveSeed, seed),
    VECTO_PRIMITIVE_FIELD(kPrimitiveGridXSegments, AnimationValueType::integer, 0.0, 256.0,
        static_cast<std::int64_t>(primitive.grid_x_segments),
        set_primitive_grid_segments(primitive, true, static_cast<std::uint32_t>(std::get<std::int64_t>(value))),
        primitive.grid_x_segments = static_cast<std::uint32_t>(std::get<std::int64_t>(value)), true,
        SamplePass::ordinary),
    VECTO_PRIMITIVE_FIELD(kPrimitiveGridYSegments, AnimationValueType::integer, 0.0, 256.0,
        static_cast<std::int64_t>(primitive.grid_y_segments),
        set_primitive_grid_segments(primitive, false, static_cast<std::uint32_t>(std::get<std::int64_t>(value))),
        primitive.grid_y_segments = static_cast<std::uint32_t>(std::get<std::int64_t>(value)), true,
        SamplePass::ordinary),
    // Modes.
    VECTO_PRIMITIVE_MODE(kPrimitiveDoubleSided, double_sided),
    VECTO_PRIMITIVE_MODE(kPrimitiveGridVerticalLines, grid_vertical_lines),
    VECTO_PRIMITIVE_MODE(kPrimitiveGridHorizontalLines, grid_horizontal_lines),
    // Linking applies the X spacing to both axes.
    VECTO_PRIMITIVE_FIELD(kPrimitiveGridSpacingLinked, AnimationValueType::boolean, 0.0, 0.0,
        primitive.grid_spacing_linked, link_grid_spacing(primitive, std::get<bool>(value)),
        primitive.grid_spacing_linked = std::get<bool>(value), false, SamplePass::modes),
    VECTO_PRIMITIVE_FIELD(kPrimitiveGridSpacingMode, AnimationValueType::text, 0.0, 0.0,
        std::string(grid_spacing_mode_name(primitive.grid_spacing_mode)),
        if (const auto mode = parse_grid_spacing_mode(std::get<std::string>(value))) primitive.grid_spacing_mode = *mode;
        else return false,
        if (const auto mode = parse_grid_spacing_mode(std::get<std::string>(value))) primitive.grid_spacing_mode = *mode;
        else return false,
        false, SamplePass::modes),
    // Discrete shape choices write without whole-intent validation, as before.
    {kPrimitiveFractalAlgorithm, AnimationValueType::integer, 0.0, double(kFractalCurveDefinitions.size() - 1),
        false, false,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept
            -> std::optional<AnimationValue> {
          const auto* primitive = document.find_primitive(owner);
          if (!primitive || primitive->kind != PrimitiveKind::fractal_curve) return std::nullopt;
          return static_cast<std::int64_t>(primitive->fractal_algorithm);
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* primitive = document.mutable_find<PrimitiveIntent>(owner);
          if (!primitive || primitive->kind != PrimitiveKind::fractal_curve) return false;
          primitive->fractal_algorithm = static_cast<FractalCurveAlgorithm>(std::get<std::int64_t>(value));
          return true;
        }},
    {kPrimitiveTetrominoShape, AnimationValueType::integer, 0.0, 6.0, false, false,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept
            -> std::optional<AnimationValue> {
          const auto* primitive = document.find_primitive(owner);
          if (!primitive || primitive->kind != PrimitiveKind::tetromino) return std::nullopt;
          return static_cast<std::int64_t>(primitive->tetromino_shape);
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* primitive = document.mutable_find<PrimitiveIntent>(owner);
          if (!primitive || primitive->kind != PrimitiveKind::tetromino) return false;
          primitive->tetromino_shape = static_cast<TetrominoShape>(std::get<std::int64_t>(value));
          return true;
        }},
};

// Grid spacing is derived from size and segment counts, so it is not serialized.
constexpr AuthoredProperty kPrimitiveGridSpacingProperties[]{
    VECTO_PRIMITIVE_FIELD(kPrimitiveGridSpacingX, AnimationValueType::number, 0.01, 1000000.0,
        primitive_grid_spacing(primitive).x,
        set_primitive_grid_spacing(primitive, true, std::get<double>(value)),
        set_primitive_grid_spacing(primitive, true, std::get<double>(value)), false, SamplePass::ordinary),
    VECTO_PRIMITIVE_FIELD(kPrimitiveGridSpacingY, AnimationValueType::number, 0.01, 1000000.0,
        primitive_grid_spacing(primitive).y,
        set_primitive_grid_spacing(primitive, false, std::get<double>(value)),
        set_primitive_grid_spacing(primitive, false, std::get<double>(value)), false, SamplePass::ordinary),
};
#undef VECTO_PRIMITIVE_MODE
#undef VECTO_PRIMITIVE_COUNT
#undef VECTO_PRIMITIVE_NUMBER
#undef VECTO_PRIMITIVE_FIELD

// QR Code and Pattern Grid channels come from their runtime spec tables; each
// descriptor's context is its spec entry.
std::optional<AnimationValue> read_qr_code(const PropertyBinding& binding, const Document& document,
                                           const Uuid& owner) noexcept {
  const auto* primitive = document.find_primitive(owner);
  if (!primitive || primitive->kind != PrimitiveKind::qr_code) return std::nullopt;
  const auto value = static_cast<const QrCodeProperty*>(binding.property->context)->read(primitive->qr_code);
  if (binding.property->type == AnimationValueType::integer) return static_cast<std::int64_t>(std::get<double>(value));
  return std::visit([](const auto& v) -> AnimationValue { return v; }, value);
}
bool write_qr_code(const PropertyBinding& binding, Document& document, const Uuid& owner,
                   const AnimationValue& value) {
  auto* primitive = document.mutable_find<PrimitiveIntent>(owner);
  if (!primitive || primitive->kind != PrimitiveKind::qr_code) return false;
  const auto& spec = *static_cast<const QrCodeProperty*>(binding.property->context);
  QrPropertyValue input;
  if (const auto* integer = std::get_if<std::int64_t>(&value)) input = static_cast<double>(*integer);
  else if (const auto* number = std::get_if<double>(&value)) input = *number;
  else if (const auto* flag = std::get_if<bool>(&value)) input = *flag;
  else input = std::get<std::string>(value);
  if (!valid_qr_code_value(spec, input)) return false;
  spec.write(primitive->qr_code, input);
  return true;
}
AuthoredProperty qr_code_property_of(const QrCodeProperty& spec) {
  const auto initial = spec.read(QrCodeIntent{});
  const auto type = std::holds_alternative<double>(initial)
      ? (spec.discrete ? AnimationValueType::integer : AnimationValueType::number)
      : std::holds_alternative<bool>(initial) ? AnimationValueType::boolean : AnimationValueType::text;
  return {spec.id, type, spec.minimum, spec.maximum, false, false, read_qr_code, write_qr_code,
          false, SamplePass::ordinary, &spec};
}

std::optional<AnimationValue> read_pattern_grid(const PropertyBinding& binding, const Document& document,
                                                const Uuid& owner) noexcept {
  const auto* primitive = document.find_primitive(owner);
  if (!primitive || primitive->kind != PrimitiveKind::pattern_grid) return std::nullopt;
  const double value = static_cast<const PatternGridProperty*>(binding.property->context)->read(primitive->pattern_grid);
  if (binding.property->type == AnimationValueType::boolean) return static_cast<bool>(value);
  if (binding.property->type == AnimationValueType::integer) return static_cast<std::int64_t>(value);
  return value;
}
bool write_pattern_grid(const PropertyBinding& binding, Document& document, const Uuid& owner,
                        const AnimationValue& value) {
  auto* primitive = document.mutable_find<PrimitiveIntent>(owner);
  if (!primitive || primitive->kind != PrimitiveKind::pattern_grid) return false;
  const auto& spec = *static_cast<const PatternGridProperty*>(binding.property->context);
  const double number = std::holds_alternative<bool>(value) ? double(std::get<bool>(value))
      : std::holds_alternative<std::int64_t>(value) ? static_cast<double>(std::get<std::int64_t>(value))
      : std::get<double>(value);
  if (!valid_pattern_grid_value(spec, number)) return false;
  spec.write(primitive->pattern_grid, number);
  return true;
}
AuthoredProperty pattern_grid_property_of(const PatternGridProperty& spec) {
  const auto type = spec.boolean ? AnimationValueType::boolean
      : spec.discrete ? AnimationValueType::integer : AnimationValueType::number;
  return {spec.id, type, spec.minimum, spec.maximum, false, false, read_pattern_grid, write_pattern_grid,
          false, SamplePass::ordinary, &spec};
}

// The QR Code and Pattern Grid descriptors, built once from their spec tables.
std::span<const AuthoredProperty> primitive_table_properties() {
  static const std::vector<AuthoredProperty> properties = [] {
    std::vector<AuthoredProperty> result;
    for (const auto& spec : qr_code_properties()) result.push_back(qr_code_property_of(spec));
    for (const auto& spec : barcode_authored_properties()) result.push_back(spec);
    for (const auto& spec : pattern_grid_properties()) result.push_back(pattern_grid_property_of(spec));
    return result;
  }();
  return properties;
}
