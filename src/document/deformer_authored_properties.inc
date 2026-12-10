// Included by authored_properties.cpp: deformer component channels (radial,
// Möbius, Julia, Grid Snap, Inflate, Angle Snap, Curl, Stroke Width,
// Spirograph and Wave profile), Grid Warp knots (grid_warp.point.*.<field>), Rig Binding Bones
// (rig_binding.bone.*.influence) and Noise deformer remap points
// (noise.remap.point.*.<field>). A channel belongs only to the
// deformer kinds it names, and sampled numbers clamp to the range the editors'
// visit_*_parameter functions give it. Sampled remap points are bounded afterwards.

// The owner when it is a deformer of one of Kinds (also used by the reference family).
template <DeformerKind... Kinds, class D>
match_const_t<D, BendIntent>* deformer_of(D& document, const Uuid& owner) noexcept {
  auto* bend = find_in<BendIntent>(document, owner);
  return bend && ((bend->kind == Kinds) || ...) ? bend : nullptr;
}
// The element of a deformer's point list whose id the address embeds.
template <class Points>
auto* deformer_point(Points& points, const Uuid& id) {
  const auto found = std::ranges::find(points, id, [](const auto& point) -> const Uuid& { return point.id; });
  return found == points.end() ? nullptr : &*found;
}

// Locators for located_property: the deformer, a Grid Warp knot or a Noise remap point.
template <DeformerKind... Kinds>
constexpr auto kOnDeformer = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  return deformer_of<Kinds...>(document, owner);
};
constexpr auto kOnGridKnot = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* bend = deformer_of<DeformerKind::grid_warp>(document, owner);
  return bend ? deformer_point(bend->grid_knots, binding.ids[0]) : nullptr;
};
// Every Rig Binding method keeps its Bones' influence; only Weighted applies it.
constexpr auto kOnRigBone = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* bend = deformer_of<DeformerKind::rig_binding>(document, owner);
  decltype(bend->rig_binding.route.data()) bone{};
  if (bend)
    if (const auto found = std::ranges::find(bend->rig_binding.route, binding.ids[0], &RigBindingBone::bone);
        found != bend->rig_binding.route.end())
      bone = &*found;
  return bone;
};
constexpr auto kOnNoisePoint = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* bend = deformer_of<DeformerKind::noise>(document, owner);
  return bend ? deformer_point(bend->noise.remap, binding.ids[0]) : nullptr;
};

#define DEFORMER_CHANNEL(ID, LOCATE, MEMBER, LOW, HIGH) \
  located_property<LOCATE, [](auto& target) -> auto& { return target.MEMBER; }>(ID, LOW, HIGH)
#define DEFORMER_SWITCH(ID, LOCATE, MEMBER) DEFORMER_CHANNEL(ID, LOCATE, MEMBER, 0.0, 0.0)
#define DEFORMER_RADIAL kOnDeformer<DeformerKind::bulge_pinch, DeformerKind::circle_inversion>
#define DEFORMER_PINCH kOnDeformer<DeformerKind::bulge_pinch>
#define DEFORMER_INVERSION kOnDeformer<DeformerKind::circle_inversion>
#define DEFORMER_MOBIUS kOnDeformer<DeformerKind::mobius>
#define DEFORMER_JULIA kOnDeformer<DeformerKind::julia>
#define DEFORMER_GRID_SNAP kOnDeformer<DeformerKind::grid_snap>
#define DEFORMER_INFLATE kOnDeformer<DeformerKind::inflate>
#define DEFORMER_ANGLE_SNAP kOnDeformer<DeformerKind::angle_snap>
#define DEFORMER_CURL kOnDeformer<DeformerKind::curl>
#define DEFORMER_SPIROGRAPH kOnDeformer<DeformerKind::spirograph>
#define DEFORMER_WAVE kOnDeformer<DeformerKind::wave>
#define DEFORMER_MOBIUS_COEFFICIENT(INDEX)                                                                    \
  DEFORMER_CHANNEL(kMobiusProperties[2 * (INDEX)], DEFORMER_MOBIUS, mobius.coefficients[INDEX].x, -1000.0, 1000.0), \
  DEFORMER_CHANNEL(kMobiusProperties[2 * (INDEX) + 1], DEFORMER_MOBIUS, mobius.coefficients[INDEX].y, -1000.0, 1000.0)
#define DEFORMER_KNOT(FIELD, MEMBER) \
  DEFORMER_CHANNEL("grid_warp.point.*." FIELD, kOnGridKnot, MEMBER, std::numeric_limits<double>::lowest(), \
                   std::numeric_limits<double>::max())
// Noise curves keep absolute handle X anywhere in the graph, including crossed handles.
#define DEFORMER_NOISE_POINT(FIELD, MEMBER, LOW, HIGH)                                                  \
  located_property<kOnNoisePoint, [](auto& target) -> auto& { return target.MEMBER; }>(               \
      "noise.remap.point.*." FIELD, LOW, HIGH, SampleFinalize::deformer_profile)

constexpr AuthoredProperty kDeformerProperties[]{
    DEFORMER_CHANNEL(kRadialCenterX, DEFORMER_RADIAL, radial_center.x, -10.0, 10.0),
    DEFORMER_CHANNEL(kRadialCenterY, DEFORMER_RADIAL, radial_center.y, -10.0, 10.0),
    DEFORMER_CHANNEL(kRadialRadius, DEFORMER_RADIAL, radial_radius, 0.000001, 100.0),
    DEFORMER_CHANNEL(kInversionStrength, DEFORMER_INVERSION, inversion_strength, 0.0, 1.0),
    DEFORMER_CHANNEL(kInversionCenterLimit, DEFORMER_INVERSION, inversion_center_limit, 0.001, 1.0),
    DEFORMER_CHANNEL(kRadialScale, DEFORMER_PINCH, radial_scale, 0.0, 100.0),
    DEFORMER_CHANNEL(kRadialRotation, DEFORMER_PINCH, radial_rotation, -360000.0, 360000.0),
    DEFORMER_MOBIUS_COEFFICIENT(0),
    DEFORMER_MOBIUS_COEFFICIENT(1),
    DEFORMER_MOBIUS_COEFFICIENT(2),
    DEFORMER_MOBIUS_COEFFICIENT(3),
    DEFORMER_CHANNEL(kMobiusStrength, DEFORMER_MOBIUS, mobius.strength, 0.0, 1.0),
    DEFORMER_CHANNEL(kMobiusPoleLimit, DEFORMER_MOBIUS, mobius.pole_limit, 0.001, 1.0),
    DEFORMER_CHANNEL(kJuliaReal, DEFORMER_JULIA, julia.constant.x, -2.0, 2.0),
    DEFORMER_CHANNEL(kJuliaImaginary, DEFORMER_JULIA, julia.constant.y, -2.0, 2.0),
    DEFORMER_CHANNEL(kJuliaStrength, DEFORMER_JULIA, julia.strength, -1.0, 1.0),
    DEFORMER_CHANNEL(kJuliaFalloff, DEFORMER_JULIA, julia.falloff, 0.05, 4.0),
    DEFORMER_CHANNEL(kJuliaScale, DEFORMER_JULIA, julia.scale, 0.25, 4.0),
    DEFORMER_CHANNEL(kJuliaDetail, DEFORMER_JULIA, julia.detail, 1.0, 8.0),
    DEFORMER_CHANNEL(kGridSnapSpacingX, DEFORMER_GRID_SNAP, grid_snap_spacing.x, 0.001, 1e6),
    DEFORMER_CHANNEL(kGridSnapSpacingY, DEFORMER_GRID_SNAP, grid_snap_spacing.y, 0.001, 1e6),
    DEFORMER_CHANNEL(kGridSnapOffsetX, DEFORMER_GRID_SNAP, grid_snap_offset.x, -1e6, 1e6),
    DEFORMER_CHANNEL(kGridSnapOffsetY, DEFORMER_GRID_SNAP, grid_snap_offset.y, -1e6, 1e6),
    DEFORMER_SWITCH(kGridSnapFuse, DEFORMER_GRID_SNAP, grid_snap_fuse),
    DEFORMER_CHANNEL(kInflateStrength, DEFORMER_INFLATE, inflate.strength, 0.0, 100.0),
    DEFORMER_CHANNEL(kInflateAmount, DEFORMER_INFLATE, inflate.amount, -10000.0, 10000.0),
    DEFORMER_CHANNEL(kInflateArea, DEFORMER_INFLATE, inflate.area, 0.1, 10.0),
    DEFORMER_CHANNEL(kInflateTension, DEFORMER_INFLATE, inflate.tension, 0.0, 1.0),
    DEFORMER_CHANNEL(kAngleSnapStep, DEFORMER_ANGLE_SNAP, angle_snap_step, 0.1, 90.0),
    DEFORMER_CHANNEL(kAngleSnapStrength, DEFORMER_ANGLE_SNAP, angle_snap_strength, 0.0, 100.0),
    DEFORMER_CHANNEL(kCurlAmount, DEFORMER_CURL, curl_amount, -1.0, 1.0),
    DEFORMER_SWITCH(kCurlConnectedNetwork, DEFORMER_CURL, curl_connected_network),
    DEFORMER_CHANNEL(kStrokeWidthScale, kOnDeformer<DeformerKind::stroke_width>, stroke_width_scale, 0.0, 1000.0),
    DEFORMER_CHANNEL(kSpirographTravelLength, DEFORMER_SPIROGRAPH, spirograph.travel_length, 0.0, 1000000.0),
    DEFORMER_CHANNEL(kSpirographCycleLength, DEFORMER_SPIROGRAPH, spirograph.cycle_length, 0.01, 1000000.0),
    DEFORMER_CHANNEL(kSpirographAmplitude, DEFORMER_SPIROGRAPH, spirograph.amplitude, 0.0, 100000.0),
    DEFORMER_CHANNEL(kSpirographPathOffset, DEFORMER_SPIROGRAPH, spirograph.path_offset, -100000.0, 100000.0),
    DEFORMER_SWITCH(kSpirographRotatingPen, DEFORMER_SPIROGRAPH, spirograph.rotating_pen),
    DEFORMER_CHANNEL(kWaveSkew, DEFORMER_WAVE, wave.skew, -100.0, 100.0),
    DEFORMER_CHANNEL(kWaveRoundness, DEFORMER_WAVE, wave.roundness, 0.0, 100.0),
    DEFORMER_CHANNEL(kWaveFullness, DEFORMER_WAVE, wave.fullness, 0.0, 100.0),
    DEFORMER_SWITCH(kWaveWholeCycles, DEFORMER_WAVE, wave.whole_cycles),
    DEFORMER_KNOT("position.x", position.x),
    DEFORMER_KNOT("position.y", position.y),
    DEFORMER_KNOT("handle_u.x", handle_u.x),
    DEFORMER_KNOT("handle_u.y", handle_u.y),
    DEFORMER_KNOT("handle_v.x", handle_v.x),
    DEFORMER_KNOT("handle_v.y", handle_v.y),
    DEFORMER_SWITCH("grid_warp.point.*.linked", kOnGridKnot, linked),
    DEFORMER_CHANNEL("rig_binding.bone.*.influence", kOnRigBone, influence, 0.0, 1.0),
    // The profile table's bounds for values in -1..1 (handle Y spans 2).
    DEFORMER_NOISE_POINT("position", position, 0.0, 1.0),
    DEFORMER_NOISE_POINT("value", value, -1.0, 1.0),
    DEFORMER_NOISE_POINT("in.x", in_handle.x, -1.0, 1.0),
    DEFORMER_NOISE_POINT("in.y", in_handle.y, -2.0, 2.0),
    DEFORMER_NOISE_POINT("out.x", out_handle.x, -1.0, 1.0),
    DEFORMER_NOISE_POINT("out.y", out_handle.y, -2.0, 2.0),
};
#undef DEFORMER_NOISE_POINT
#undef DEFORMER_KNOT
#undef DEFORMER_MOBIUS_COEFFICIENT
#undef DEFORMER_SPIROGRAPH
#undef DEFORMER_WAVE
#undef DEFORMER_CURL
#undef DEFORMER_ANGLE_SNAP
#undef DEFORMER_INFLATE
#undef DEFORMER_GRID_SNAP
#undef DEFORMER_JULIA
#undef DEFORMER_MOBIUS
#undef DEFORMER_INVERSION
#undef DEFORMER_PINCH
#undef DEFORMER_RADIAL
#undef DEFORMER_SWITCH
#undef DEFORMER_CHANNEL
