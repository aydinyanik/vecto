// Included by authored_properties.cpp: field-layer channels of every layer owner
// (field.layer.*.<member>) and of an effect's layers, which the effect's style
// definition owns (effect.*.field.layer.*.<member>), and of a graph Primitive node's layers,
// which the object holding its graph owns (graph_node.*.field.layer.*.<member>). Remap points add the point id
// (field.layer.*.point.*.<member>). Sampled layers bound their remap afterwards.
template <class T>
constexpr AnimationValueType field_layer_value_type() noexcept {
  if constexpr (std::is_same_v<T, bool>) return AnimationValueType::boolean;
  else if constexpr (std::is_same_v<T, Color>) return AnimationValueType::color;
  else if constexpr (std::is_enum_v<T> || std::is_same_v<T, std::int64_t>) return AnimationValueType::integer;
  else return AnimationValueType::number;
}
// The layer, or for a point channel the remap point named after the layer id.
template <bool Effect, bool Point, class D>
auto* field_layer_target(D& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* layer = bound_field_layer_in(document, owner, binding, Effect);
  if constexpr (!Point) {
    return layer;
  } else {
    using Target = match_const_t<D, SplineProfilePoint>;
    if (!layer) return static_cast<Target*>(nullptr);
    const auto found = std::ranges::find(layer->remap, binding.ids[Effect ? 2 : 1], &SplineProfilePoint::id);
    return found == layer->remap.end() ? static_cast<Target*>(nullptr) : &*found;
  }
}

// Member returns the channel's storage in the layer or remap point.
template <bool Effect, bool Point, auto Member>
constexpr AuthoredProperty field_layer_property(std::string_view id, double minimum, double maximum) {
  using Target = std::conditional_t<Point, SplineProfilePoint, FieldAssignment>;
  using T = std::remove_cvref_t<decltype(Member(std::declval<Target&>()))>;
  return {id, field_layer_value_type<T>(), minimum, maximum, false, false,
      [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* target = field_layer_target<Effect, Point>(document, owner, binding);
        if (!target) return std::nullopt;
        if constexpr (std::is_enum_v<T>) return static_cast<std::int64_t>(Member(*target));
        else return Member(*target);
      },
      [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
        if (!field_layer_target<Effect, Point>(std::as_const(document), owner, binding)) return false;
        auto& member = Member(*field_layer_target<Effect, Point>(document, owner, binding));
        if constexpr (std::is_enum_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
        else member = std::get<T>(value);
        return true;
      },
      false, SamplePass::ordinary, nullptr,
      Effect ? SampleFinalize::effect_field_layer : SampleFinalize::field_layer};
}

#define FIELD_LAYER_CHANNEL(ID, POINT, LOW, HIGH, MEMBER)                                         \
  field_layer_property<false, POINT, [](auto& target) -> auto& { return target.MEMBER; }>(      \
      "field.layer.*." ID, LOW, HIGH),                                                          \
  field_layer_property<true, POINT, [](auto& target) -> auto& { return target.MEMBER; }>(       \
      "effect.*.field.layer.*." ID, LOW, HIGH), \
  field_layer_property<true, POINT, [](auto& target) -> auto& { return target.MEMBER; }>( \
      "surface_material_tag.*.field.layer.*." ID, LOW, HIGH), \
  field_layer_property<true, POINT, [](auto& target) -> auto& { return target.MEMBER; }>( \
      "graph_node.*.field.layer.*." ID, LOW, HIGH)

constexpr double kFieldLayerLimit = 1e9;
constexpr auto enum_maximum = [](auto last) { return static_cast<double>(last); };

constexpr AuthoredProperty kFieldLayerProperties[]{
    FIELD_LAYER_CHANNEL("enabled", false, 0.0, 0.0, enabled),
    FIELD_LAYER_CHANNEL("mode", false, 0.0, enum_maximum(FieldLayerMode::value), mode),
    FIELD_LAYER_CHANNEL("value_type", false, 0.0, enum_maximum(FieldValueType::color), value_type),
    FIELD_LAYER_CHANNEL("clone_space", false, 0.0, enum_maximum(FieldCloneSpace::final_clone), clone_space),
    FIELD_LAYER_CHANNEL("point_sampling", false, 0.0, enum_maximum(FieldPointSampling::per_object), point_sampling),
    FIELD_LAYER_CHANNEL("probe_position", false, 0.0, 31.0, probe_position),
    FIELD_LAYER_CHANNEL("point_detail", false, 0.0, enum_maximum(FieldPointDetail::fast), point_detail),
    FIELD_LAYER_CHANNEL("growth_output", false, 0.0, enum_maximum(FieldGrowthOutput::direction), growth_output),
    FIELD_LAYER_CHANNEL("vector_low.x", false, -kFieldLayerLimit, kFieldLayerLimit, vector_low.x),
    FIELD_LAYER_CHANNEL("vector_low.y", false, -kFieldLayerLimit, kFieldLayerLimit, vector_low.y),
    FIELD_LAYER_CHANNEL("vector_high.x", false, -kFieldLayerLimit, kFieldLayerLimit, vector_high.x),
    FIELD_LAYER_CHANNEL("vector_high.y", false, -kFieldLayerLimit, kFieldLayerLimit, vector_high.y),
    FIELD_LAYER_CHANNEL("color_low", false, 0.0, 0.0, color_low),
    FIELD_LAYER_CHANNEL("color_high", false, 0.0, 0.0, color_high),
    FIELD_LAYER_CHANNEL("blend", false, 0.0, enum_maximum(FieldBlendMode::power), blend_mode),
    FIELD_LAYER_CHANNEL("strength", false, 0.0, 1.0, strength),
    FIELD_LAYER_CHANNEL("low", false, -kFieldLayerLimit, kFieldLayerLimit, low),
    FIELD_LAYER_CHANNEL("high", false, -kFieldLayerLimit, kFieldLayerLimit, high),
    FIELD_LAYER_CHANNEL("input_low", false, -kFieldLayerLimit, kFieldLayerLimit, input_low),
    FIELD_LAYER_CHANNEL("input_high", false, -kFieldLayerLimit, kFieldLayerLimit, input_high),
    FIELD_LAYER_CHANNEL("echo_response", false, 0.0, enum_maximum(FieldEchoResponse::trail_spring), echo_response),
    FIELD_LAYER_CHANNEL("echo_frames", false, 1.0, static_cast<double>(kMaxFieldEchoFrames), echo_frames),
    FIELD_LAYER_CHANNEL("echo_fade", false, 0.0, 1.0, echo_fade),
    FIELD_LAYER_CHANNEL("echo_spring", false, 1.0, 120.0, echo_spring),
    FIELD_LAYER_CHANNEL("echo_damping", false, 0.0, 1.0, echo_damping),
};

// Remap point channels share the profile table's bounds (values 0..1, unit handles).
constexpr auto field_layer_point_properties() {
  constexpr double minimum = 0.0, maximum = 1.0, handle_extent = 1.0;
  return std::array{
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) FIELD_LAYER_CHANNEL("point.*." ID, true, LOW, HIGH, MEMBER),
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  };
}
constexpr auto kFieldLayerPointProperties = field_layer_point_properties();

#undef FIELD_LAYER_CHANNEL
