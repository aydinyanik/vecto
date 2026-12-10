// Included by authored_properties.cpp: the generic component channels. Gradient
// swatch stops (swatch.stop.*.offset|color|interpolation|midpoint), Edge Highlight numbers, rope
// stretchiness, object outputs (generate.output.<slot>), Field switches, Point
// Loom, Knife, Morph and Cross Cut settings, area text frames, text on a path and
// the native node profiles (profile.<name>.point.*.<coordinate>). Sampled numbers
// clamp to their ranges; sampled stops re-sort and sampled profiles are bounded
// afterwards.

// Locate(document, owner, binding) returns the channel's target for const and
// mutable documents, or null when the owner lacks it; Member returns the value in it.
template <auto Locate, auto Member>
constexpr AuthoredProperty located_property(std::string_view id, double minimum, double maximum,
                                            SampleFinalize finalize = SampleFinalize::none,
                                            const void* context = nullptr) {
  using Target = std::remove_pointer_t<decltype(Locate(std::declval<Document&>(), Uuid{}, PropertyBinding{}))>;
  using T = std::remove_cvref_t<decltype(Member(std::declval<Target&>()))>;
  constexpr bool number = std::is_same_v<T, double>;
  // A stop's interpolation is a Step text choice by name.
  constexpr bool choice = std::is_same_v<T, GradientStopInterpolation>;
  static_assert(number || choice || std::is_same_v<T, bool> || std::is_same_v<T, Color>);
  constexpr auto type = number ? AnimationValueType::number
      : choice ? AnimationValueType::text
      : std::is_same_v<T, bool> ? AnimationValueType::boolean : AnimationValueType::color;
  return {id, type, minimum, maximum, number, false,
      [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept
          -> std::optional<AnimationValue> {
        const auto* target = Locate(document, owner, binding);
        if (!target) return std::nullopt;
        if constexpr (choice) return std::string(gradient_stop_interpolation_name(Member(*target)));
        else return Member(*target);
      },
      [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
        if (!Locate(std::as_const(document), owner, binding)) return false;
        if constexpr (choice) {
          const auto parsed = parse_gradient_stop_interpolation(std::get<std::string>(value));
          if (!parsed) return false;
          Member(*Locate(document, owner, binding)) = *parsed;
        } else {
          Member(*Locate(document, owner, binding)) = std::get<T>(value);
        }
        return true;
      },
      false, SamplePass::ordinary, context, finalize};
}

// The owner itself when it is an Intent, optionally only of one Generate kind.
template <class Intent>
constexpr auto kOnComponentOwner = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  return find_in<Intent>(document, owner);
};
template <GenerateModifierKind Kind>
constexpr auto kOnGenerateKind = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  auto* generate = find_in<GenerateModifierIntent>(document, owner);
  return generate && generate->kind == Kind ? generate : nullptr;
};
constexpr auto kOnSwatchStop = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* swatch = find_in<SwatchIntent>(document, owner);
  decltype(swatch->stops.data()) stop{};
  if (swatch && swatch->kind == SwatchKind::gradient)
    if (const auto found = std::ranges::find(swatch->stops, binding.ids[0], &GradientStop::id); found != swatch->stops.end())
      stop = &*found;
  return stop;
};
constexpr auto kOnAreaText = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  auto* text = find_in<TextIntent>(document, owner);
  return text && text->layout_mode == TextLayoutMode::area ? text : nullptr;
};
constexpr auto kOnTextPath = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  auto* text = find_in<TextIntent>(document, owner);
  return text && text->path_binding ? &*text->path_binding : nullptr;
};

// Output slot keys in GeneratedSelectionOutputs order; the result comes first.
inline constexpr std::string_view kOutputSlotKeys[]{
#define VECTO_SELECTION_OUTPUT(ID, LABEL) "generated/" #ID,
#include "vecto/core/generated_selection_properties.inc"
#undef VECTO_SELECTION_OUTPUT
};
constexpr std::size_t output_slot(std::string_view key) {
  return static_cast<std::size_t>(std::ranges::find(kOutputSlotKeys, key) - std::begin(kOutputSlotKeys));
}
// Kinds of Generate modifier that offer an output slot (generated_selection_outputs).
std::array<bool, 256> generate_output_kinds(std::string_view key) {
  std::array<bool, 256> kinds{};
  for (std::size_t kind = 0; kind < kinds.size(); ++kind)
    for (const auto& output : generated_selection_outputs(static_cast<GenerateModifierKind>(kind)))
      kinds[kind] = kinds[kind] || output.key == key;
  return kinds;
}
// A Generate modifier offers the slots of its kind; other geometry owners the result
// and Outer/Inner Boundary, primitives their parts and deformers Unaffected.
template <std::size_t Slot>
constexpr auto kOnOutputOwner = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  static const auto kinds = generate_output_kinds(kOutputSlotKeys[Slot]);
  auto* object = object_in(document, owner);
  const auto* generate = document.find_generate_modifier(owner);
  const auto* primitive = generate ? nullptr : document.find_primitive(owner);
  const auto key = kOutputSlotKeys[Slot];
  const bool offered = generate ? kinds[static_cast<std::size_t>(generate->kind)]
      : supports_geometry_output(document, owner) &&
        (Slot == 0 || key == "generated/outer_boundary" || key == "generated/inner_boundary" ||
         (key == "generated/unaffected" && document.find_bend(owner)) ||
         (primitive && std::ranges::any_of(primitive_part_outputs(primitive->kind),
                                           [&](const auto& output) { return output.key == key; })));
  return object && offered ? object : nullptr;
};

#define COMPONENT_CHANNEL(ID, LOCATE, MEMBER, LOW, HIGH) \
  located_property<LOCATE, [](auto& target) -> auto& { return target.MEMBER; }>(ID, LOW, HIGH)
#define COMPONENT_SWITCH(ID, LOCATE, MEMBER) COMPONENT_CHANNEL(ID, LOCATE, MEMBER, 0.0, 0.0)
#define COMPONENT_STOP(FIELD, MEMBER, LOW, HIGH)                                                         \
  located_property<kOnSwatchStop, [](auto& target) -> auto& { return target.MEMBER; }>(               \
      "swatch.stop.*." FIELD, LOW, HIGH, SampleFinalize::appearance)
constexpr AuthoredProperty kComponentProperties[]{
    COMPONENT_STOP("offset", offset, 0.0, 1.0),
    COMPONENT_STOP("color", color, 0.0, 0.0),
    COMPONENT_STOP("interpolation", interpolation, 0.0, 0.0),
    COMPONENT_STOP("midpoint", midpoint, kGradientMidpointMinimum, kGradientMidpointMaximum),
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) \
    COMPONENT_CHANNEL("highlight." #M, kOnGenerateKind<GenerateModifierKind::edge_highlight>, highlight.M, LOW, HIGH),
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
    COMPONENT_SWITCH(kFieldInvert, kOnComponentOwner<FieldIntent>, invert),
    COMPONENT_SWITCH(kFieldIndexSingleFull, kOnComponentOwner<FieldIntent>, index_single_full),
    COMPONENT_SWITCH(kLoomClosed, kOnGenerateKind<GenerateModifierKind::point_loom>, loom_closed),
    COMPONENT_SWITCH(kKnifeOutlineCutEdges, kOnGenerateKind<GenerateModifierKind::knife>, knife_outline_cut_edges),
    COMPONENT_CHANNEL(kMorphProgress, kOnGenerateKind<GenerateModifierKind::morph>, morph_progress, 0.0, 1.0),
    COMPONENT_CHANNEL(kCrossCutGapSize, kOnGenerateKind<GenerateModifierKind::cross_cut>, cross_cut.gap_size, 0.0, 1e6),
    COMPONENT_SWITCH(kCrossCutTrimByGap, kOnGenerateKind<GenerateModifierKind::cross_cut>, cross_cut.trim_by_gap),
    COMPONENT_SWITCH(kCrossCutReverseObjects, kOnGenerateKind<GenerateModifierKind::cross_cut>, cross_cut.reverse_objects),
    COMPONENT_SWITCH(kCrossCutReversePath, kOnGenerateKind<GenerateModifierKind::cross_cut>, cross_cut.reverse_path),
    COMPONENT_CHANNEL(kTextFrameWidth, kOnAreaText, frame_width, std::numeric_limits<double>::min(),
                      std::numeric_limits<double>::max()),
    COMPONENT_CHANNEL(kTextFrameHeight, kOnAreaText, frame_height, std::numeric_limits<double>::min(),
                      std::numeric_limits<double>::max()),
    COMPONENT_CHANNEL(kTextPathStart, kOnTextPath, start, 0.0, 1.0),
    COMPONENT_CHANNEL(kTextPathEnd, kOnTextPath, end, 0.0, 1.0),
    COMPONENT_CHANNEL(kTextPathNormalOffset, kOnTextPath, normal_offset, -std::numeric_limits<double>::max(),
                      std::numeric_limits<double>::max()),
    COMPONENT_SWITCH(kTextPathFlipDirection, kOnTextPath, flip_direction),
    COMPONENT_SWITCH(kTextPathDeform, kOnTextPath, deform),
};
// A rope's stretchiness, held by the rope record.
constexpr AuthoredProperty kRopeProperties[]{
    COMPONENT_CHANNEL(kRopeStretchiness, kOnComponentOwner<RopeIntent>, stretchiness, 0.0, 100.0),
};
// Object outputs (generate.output.<slot>), carried by every object that offers the slot.
constexpr AuthoredProperty kSelectionOutputProperties[]{
#define VECTO_SELECTION_OUTPUT(ID, LABEL)                                                                   \
    COMPONENT_SWITCH("generate.output." #ID, kOnOutputOwner<output_slot("generated/" #ID)>, selection_outputs.ID),
#include "vecto/core/generated_selection_properties.inc"
#undef VECTO_SELECTION_OUTPUT
};
#undef COMPONENT_STOP
#undef COMPONENT_SWITCH
#undef COMPONENT_CHANNEL

// Native node profiles (kNodeProfileNames without the graph-only curve-map), with
// the bounds bound_node_profiles applies. Points finds the profile in a const or
// mutable document.
struct NodeProfile final {
  std::string_view name;
  double minimum, maximum, handle_extent;
  const std::vector<SplineProfilePoint>* (*points)(const Document&, const Uuid&) noexcept;
  std::vector<SplineProfilePoint>* (*mutable_points)(Document&, const Uuid&) noexcept;
};
template <auto Points>
constexpr NodeProfile node_profile(std::string_view name, double minimum, double maximum, double handle_extent) {
  return {name, minimum, maximum, handle_extent,
          [](const Document& document, const Uuid& owner) noexcept { return Points(document, owner); },
          [](Document& document, const Uuid& owner) noexcept { return Points(document, owner); }};
}
#define NODE_PROFILE(NAME, INTENT, CONDITION, MEMBER, MINIMUM, MAXIMUM, HANDLE_EXTENT)            \
  node_profile<[](auto& document, const Uuid& owner) noexcept {                                \
    auto* node = find_in<INTENT>(document, owner);                                             \
    return node && (CONDITION) ? &node->MEMBER : nullptr;                                      \
  }>(NAME, MINIMUM, MAXIMUM, HANDLE_EXTENT)
// Sound envelopes belong to Fields and to Sound Effectors.
#define NODE_SOUND_PROFILE(NAME, MEMBER)                                                       \
  node_profile<[](auto& document, const Uuid& owner) noexcept {                                \
    if (auto* field = find_in<FieldIntent>(document, owner)) return &field->MEMBER;            \
    auto* effector = find_in<EffectorIntent>(document, owner);                                 \
    return effector && effector->kind == EffectorKind::sound ? &effector->MEMBER : nullptr;    \
  }>(NAME, 0.0, 1.0, 2.0)
constexpr NodeProfile kNodeProfiles[]{
    NODE_PROFILE("particle-size-life", GroupIntent, node->particles_3d && particle_3d_has_appearance(node->particles_3d->role), particles_3d->look_size_life, 0.0, 1.0, 1.0),
    NODE_PROFILE("particle-opacity-life", GroupIntent, node->particles_3d && particle_3d_has_appearance(node->particles_3d->role), particles_3d->look_opacity_life, 0.0, 1.0, 1.0),
    NODE_PROFILE("particle-trail-width", GroupIntent, node->particles_3d && node->particles_3d->role == Particle3DRole::trail, particles_3d->trail_width_profile, 0.0, 1.0, 1.0),
    NODE_PROFILE("particle-trail-opacity", GroupIntent, node->particles_3d && node->particles_3d->role == Particle3DRole::trail, particles_3d->trail_opacity_profile, 0.0, 1.0, 1.0),
    NODE_PROFILE("remap", FieldIntent, true, remap, 0.0, 1.0, 2.0),
    NODE_PROFILE("along-remap", FieldIntent, true, path_along_remap, 0.0, 1.0, 2.0),
    NODE_PROFILE("noise-remap", FieldIntent, true, noise.remap, -1.0, 1.0, 2.0),
    NODE_PROFILE("step-remap", EffectorIntent, true, step_progress_remap, 0.0, 1.0, 2.0),
    NODE_PROFILE("shader-remap", EffectorIntent, true, shader_noise.remap, -1.0, 1.0, 2.0),
    NODE_PROFILE("sampler-remap", EffectorIntent, true, sampler_remap, 0.0, 1.0, 2.0),
    NODE_PROFILE("pinch-scale", BendIntent, node->kind == DeformerKind::bulge_pinch, radial_scale_profile, 0.0, 1.0, 2.0),
    NODE_PROFILE("pinch-rotation", BendIntent, node->kind == DeformerKind::bulge_pinch, radial_rotation_profile, 0.0, 1.0, 2.0),
    NODE_PROFILE("spline-scale", BendIntent, node->kind == DeformerKind::spline, spline_scale_profile, 0.0, 1.0, 2.0),
    NODE_PROFILE("spline-rotation", BendIntent, node->kind == DeformerKind::spline, spline_rotation_profile, 0.0, 1.0, 2.0),
    NODE_PROFILE("trim-count", GenerateModifierIntent, node->kind == GenerateModifierKind::trim, trim.count_profile,
                 0.0, kMaximumTrimsPerIteration, kMaximumTrimsPerIteration),
    NODE_PROFILE("trim-length", GenerateModifierIntent, node->kind == GenerateModifierKind::trim, trim.length_profile, 0.0, 1.0, 1.0),
    NODE_PROFILE("trim-speed", GenerateModifierIntent, node->kind == GenerateModifierKind::trim, trim.speed_profile, 0.0, 1.0, 1.0),
    NODE_PROFILE("spirograph-radius", BendIntent, node->kind == DeformerKind::spirograph, spirograph.radius_profile, 0.0, 1.0, 2.0),
    NODE_SOUND_PROFILE("sound-envelope", sound_envelope),
    NODE_SOUND_PROFILE("sound-response", sound_response),
    NODE_PROFILE("blend-fill", BlendIntent, true, fill_profile, 0.0, 1.0, 1.0),
    NODE_PROFILE("blend-stroke", BlendIntent, true, stroke_profile, 0.0, 1.0, 1.0),
    NODE_PROFILE("blend-shape", BlendIntent, true, shape_profile, 0.0, 1.0, 1.0),
    NODE_PROFILE("halftone-remap", GenerateModifierIntent, node->kind == GenerateModifierKind::halftone, halftone.remap, 0.0, 1.0, 2.0),
    NODE_PROFILE("trail-thickness", GenerateModifierIntent, node->kind == GenerateModifierKind::trail, trail.thickness_remap, 0.0, 4.0, 4.0),
    NODE_PROFILE("trail-speed", GenerateModifierIntent, node->kind == GenerateModifierKind::trail, trail.speed_remap, 0.0, 1.0, 1.0),
    NODE_PROFILE("flow-noise-remap", GenerateModifierIntent, node->kind == GenerateModifierKind::flow_trails,
                 trail_noise.remap, -1.0, 1.0, 2.0),
    NODE_PROFILE("force-noise-remap", PhysicsForceIntent, true, noise.remap, -1.0, 1.0, 2.0),
};
#undef NODE_SOUND_PROFILE
#undef NODE_PROFILE

constexpr auto kOnNodeProfilePoint = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  const auto& profile = *static_cast<const NodeProfile*>(binding.property->context);
  auto* points = [&] {
    if constexpr (std::is_const_v<std::remove_reference_t<decltype(document)>>) return profile.points(document, owner);
    else return profile.mutable_points(document, owner);
  }();
  decltype(points->data()) point{};
  if (points)
    if (const auto found = std::ranges::find(*points, binding.ids[0], &SplineProfilePoint::id); found != points->end())
      point = &*found;
  return point;
};

// Every coordinate of every native node profile; ids live as long as the index.
void append_node_profile_properties(std::vector<AuthoredProperty>& result) {
  static std::deque<std::string> ids;
  for (const auto& profile : kNodeProfiles) {
    const double minimum = profile.minimum, maximum = profile.maximum, handle_extent = profile.handle_extent;
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH)                                                                      \
    result.push_back(located_property<kOnNodeProfilePoint, [](auto& point) -> auto& { return point.MEMBER; }>(   \
        ids.emplace_back("profile." + std::string(profile.name) + ".point.*." ID), LOW, HIGH,                  \
        SampleFinalize::node_profile, &profile));
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  }
}
