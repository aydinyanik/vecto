// Included by authored_properties.cpp: references to other nodes. Each optional
// reference resolves to one std::optional<Uuid> member for its owner kinds; writes
// check the target with the address's validation rule. An Instance's source is a
// required reference. Node-graph field
// references stay with the node-graph parameters.
template <auto Target, auto Valid, SampleFinalize Finalize = SampleFinalize::none>
constexpr AuthoredProperty reference_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::optional_reference};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* target = Target(document, binding, owner);
    if (!target) return std::nullopt;
    return optional_reference_value(*target);
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = Target(document, binding, owner);
    if (!target || !Valid(document, owner, value)) return false;
    const auto& text = std::get<std::string>(value);
    *target = text.empty() ? std::nullopt : std::optional{Uuid{text}};
    return true;
  };
  property.finalize = Finalize;
  return property;
}

template <ProceduralReferenceRule Rule>
constexpr auto procedural_rule = [](const Document& document, const Uuid& owner,
                                    const AnimationValue& value) noexcept {
  return valid_procedural_reference(document, owner, Rule, value);
};
template <EffectSourceRule Rule>
constexpr auto effect_rule = [](const Document& document, const Uuid&, const AnimationValue& value) noexcept {
  return valid_effect_source_reference(document, Rule, value);
};
constexpr auto sdf_rule = [](const Document& document, const Uuid&, const AnimationValue& value) noexcept {
  return valid_sdf_reference(document, value);
};

constexpr auto slice_cutters = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* bend = deformer_of<DeformerKind::slice_extend>(document, owner);
  return bend ? &bend->slice_extend.cutters : nullptr;
};
constexpr auto fit_boundary = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* bend = deformer_of<DeformerKind::fit_curve>(document, owner);
  return bend ? &bend->fit_curve.boundary : nullptr;
};
template <auto Member>
constexpr auto spline_reference = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* bend = deformer_of<DeformerKind::spline>(document, owner);
  return bend ? &(bend->*Member) : nullptr;
};
template <EffectorKind Kind, auto Member>
constexpr auto effector_reference = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* effector = find_in<EffectorIntent>(document, owner);
  return effector && effector->kind == Kind ? &(effector->*Member) : nullptr;
};
template <auto Member>
constexpr auto field_reference = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* field = find_in<FieldIntent>(document, owner);
  return field ? &(field->*Member) : nullptr;
};
constexpr auto fluid_source = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* fluid = find_in<FluidIntent>(document, owner);
  return fluid ? &fluid->source : nullptr;
};
constexpr auto maze_cutters = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* maze = generator_of<GenerateModifierKind::maze>(document, owner);
  return maze ? &maze->maze.cutters : nullptr;
};
constexpr auto maze_solution_source = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* solution = generator_of<GenerateModifierKind::maze_solution>(document, owner);
  return solution ? &solution->maze.solution_source : nullptr;
};
template <bool CustomShape>
constexpr auto halftone_reference = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* halftone = generator_of<GenerateModifierKind::halftone>(document, owner);
  if constexpr (CustomShape) return halftone ? &halftone->halftone.custom_shape : nullptr;
  else return halftone ? &halftone->halftone.source : nullptr;
};
template <auto Member>
constexpr auto puzzle_reference = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* puzzle = generator_of<GenerateModifierKind::puzzle>(document, owner);
  return puzzle ? &(puzzle->puzzle.*Member) : nullptr;
};
constexpr auto packing_target = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  auto* packing = generator_of<GenerateModifierKind::circle_packing>(document, owner);
  return packing ? &packing->circle_packing.target : nullptr;
};
// Point Generators and Cloner modifiers share the point-generation references.
template <auto Member>
constexpr auto cloner_reference = [](auto& document, const PropertyBinding&, const Uuid& owner) noexcept {
  using Points = match_const_t<std::remove_reference_t<decltype(document)>, PointGenerationIntent>;
  Points* points = find_in<PointGeneratorIntent>(document, owner);
  if (!points) { auto* g = find_in<GenerateModifierIntent>(document, owner); if (g && clones_child_sources(g->kind)) points = g; }
  return points ? &(points->*Member) : nullptr;
};

// effect.<effect id>.<field> on a style definition (or the object whose graph holds the
// effect as an FX node, graph_effects.hpp) whose effect has the given type.
template <EffectType Type, auto Member>
constexpr auto effect_reference = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* effects = effect_list_in(document, owner, binding.ids[0]);
  using Pointer = decltype(&(effects->front().*Member));
  if (!effects) return Pointer{};
  for (auto& effect : *effects)
    if (effect.type == Type && effect.id == binding.ids[0]) return &(effect.*Member);
  return Pointer{};
};
// effect.<effect id>.lens_flare.occluder.<slot id>: one Lens Flare occluder slot's object.
constexpr auto lens_flare_occluder_reference = [](auto& document, const PropertyBinding& binding,
                                                  const Uuid& owner) noexcept {
  auto* effects = effect_list_in(document, owner, binding.ids[0]);
  using Pointer = decltype(&effects->front().lens_flare_occluders.front().object);
  if (!effects) return Pointer{};
  for (auto& effect : *effects)
    if (effect.type == EffectType::lens_flare && effect.id == binding.ids[0])
      for (auto& occluder : effect.lens_flare_occluders)
        if (occluder.id == binding.ids[1]) return &occluder.object;
  return Pointer{};
};
// appearance.entry.<fill entry id>.material.sdf_source; a material-type track can
// make the source dormant, but it stays addressable unless the type is unknown.
constexpr auto sdf_source = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entries = appearance_entries_in(document, appearance_target_holding(document, owner, binding.ids[0].text()));
  using Pointer = decltype(&entries->front().material.sdf_source);
  if (!entries) return Pointer{};
  for (auto& entry : *entries)
    if (entry.kind == AppearanceEntryKind::fill && entry.id == binding.ids[0])
      return entry.material.type != FillMaterialType::unknown ? &entry.material.sdf_source : Pointer{};
  return Pointer{};
};

// appearance.entry.<fill entry id>.material.curvature.source, addressable like sdf_source.
constexpr auto curvature_source = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entries = appearance_entries_in(document, appearance_target_holding(document, owner, binding.ids[0].text()));
  using Pointer = decltype(&entries->front().material.curvature_source);
  if (!entries) return Pointer{};
  for (auto& entry : *entries)
    if (entry.kind == AppearanceEntryKind::fill && entry.id == binding.ids[0])
      return entry.material.type != FillMaterialType::unknown ? &entry.material.curvature_source : Pointer{};
  return Pointer{};
};

// appearance.entry.<fill entry id>.material.thickness.source, addressable like sdf_source.
constexpr auto thickness_source = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entries = appearance_entries_in(document, appearance_target_holding(document, owner, binding.ids[0].text()));
  using Pointer = decltype(&entries->front().material.thickness_source);
  if (!entries) return Pointer{};
  for (auto& entry : *entries)
    if (entry.kind == AppearanceEntryKind::fill && entry.id == binding.ids[0])
      return entry.material.type != FillMaterialType::unknown ? &entry.material.thickness_source : Pointer{};
  return Pointer{};
};

// The node an Instance draws: a required reference to a node of the document.
constexpr AuthoredProperty instance_source_property() {
  AuthoredProperty property{kInstanceSource, AnimationValueType::reference};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* instance = document.find_instance(owner);
    if (!instance) return std::nullopt;
    return instance->source.text();
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const Uuid source{std::get<std::string>(value)};
    document.mutable_find<InstanceIntent>(owner)->source = source;
    return true;
  };
  return property;
}

using ProceduralRule = ProceduralReferenceRule;
constexpr AuthoredProperty kReferenceProperties[]{
    instance_source_property(),
    reference_property<fit_boundary, procedural_rule<ProceduralRule::fit_boundary>>(kFitCurveBoundary),
    reference_property<slice_cutters, procedural_rule<ProceduralRule::slice_cutters>>(kSliceExtendCutters),
    reference_property<spline_reference<&BendIntent::spline>, procedural_rule<ProceduralRule::path>>(kSplineReference),
    reference_property<spline_reference<&BendIntent::rail>, procedural_rule<ProceduralRule::path>>(kSplineRailReference),
    reference_property<effector_reference<EffectorKind::target, &EffectorIntent::target_node_id>,
        procedural_rule<ProceduralRule::effector_target>>(kEffectorTarget),
    reference_property<effector_reference<EffectorKind::spline, &EffectorIntent::spline_path_id>,
        procedural_rule<ProceduralRule::path>>(kEffectorSpline),
    reference_property<field_reference<&FieldIntent::path_reference>, procedural_rule<ProceduralRule::path_field>>(kFieldPathReference),
    reference_property<field_reference<&FieldIntent::point_reference>, procedural_rule<ProceduralRule::point_field>>(kFieldPointReference),
    reference_property<field_reference<&FieldIntent::image_reference>, procedural_rule<ProceduralRule::image_field>>(kFieldImageReference),
    reference_property<fluid_source, procedural_rule<ProceduralRule::fluid_source>>("fluid.source"),
    reference_property<maze_cutters, procedural_rule<ProceduralRule::object_no_image>>("maze.cutters"),
    reference_property<maze_solution_source, procedural_rule<ProceduralRule::maze_solution>>("maze.solution_source"),
    reference_property<halftone_reference<false>, procedural_rule<ProceduralRule::object>>("halftone.source"),
    reference_property<halftone_reference<true>, procedural_rule<ProceduralRule::object_no_image>>("halftone.custom_shape"),
    reference_property<packing_target, procedural_rule<ProceduralRule::object_no_image>>("circle_packing.target"),
    reference_property<puzzle_reference<&PuzzleIntent::outline_shape>,
        procedural_rule<ProceduralRule::object_no_image>>("puzzle.outline_shape"),
    reference_property<puzzle_reference<&PuzzleIntent::cut_lines>,
        procedural_rule<ProceduralRule::object_no_image>>("puzzle.cut_lines"),
    reference_property<puzzle_reference<&PuzzleIntent::tab_profile>,
        procedural_rule<ProceduralRule::object_no_image>>("puzzle.tab_profile"),
    reference_property<cloner_reference<&PointGenerationIntent::cloner_area_reference>,
        procedural_rule<ProceduralRule::object>>(kClonerAreaReference),
    reference_property<cloner_reference<&PointGenerationIntent::cloner_path_reference>,
        procedural_rule<ProceduralRule::object>>(kClonerPathReference),
    reference_property<cloner_reference<&PointGenerationIntent::cloner_point_cloud_reference>,
        procedural_rule<ProceduralRule::point_cloud>>(kClonerPointCloudReference),
    reference_property<effect_reference<EffectType::lens_blur, &EffectEntry::lens_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.lens.source"),
    reference_property<effect_reference<EffectType::delta_keyer, &EffectEntry::keyer_clean_plate>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.delta_keyer.clean_plate"),
    reference_property<effect_reference<EffectType::delta_keyer, &EffectEntry::keyer_solid_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.delta_keyer.solid_source"),
    reference_property<effect_reference<EffectType::delta_keyer, &EffectEntry::keyer_garbage_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.delta_keyer.garbage_source"),
    reference_property<effect_reference<EffectType::fx_reference, &EffectEntry::fx_reference_source>,
        effect_rule<EffectSourceRule::branch>, SampleFinalize::effects>("effect.*.fx_reference.source"),
    reference_property<effect_reference<EffectType::object_image, &EffectEntry::object_image_source>,
        effect_rule<EffectSourceRule::drawn>, SampleFinalize::effects>("effect.*.object_image.source"),
    reference_property<effect_reference<EffectType::slope_blur, &EffectEntry::texture_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.slope_blur.source"),
    reference_property<effect_reference<EffectType::texture_blend, &EffectEntry::texture_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.texture_blend.source"),
    reference_property<effect_reference<EffectType::stroke, &EffectEntry::texture_source>,
        effect_rule<EffectSourceRule::pattern>, SampleFinalize::effects>("effect.*.stroke.pattern"),
    reference_property<effect_reference<EffectType::st_map, &EffectEntry::st_map_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.st_map.source_object"),
    reference_property<effect_reference<EffectType::focus_blur, &EffectEntry::lens_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.focus_blur.aperture_source"),
    reference_property<effect_reference<EffectType::focus_blur, &EffectEntry::focus_blur_source>,
        effect_rule<EffectSourceRule::data>, SampleFinalize::effects>("effect.*.focus_blur.depth_source"),
    reference_property<effect_reference<EffectType::surface_map, &EffectEntry::surface_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.surface_map.source_object"),
    reference_property<effect_reference<EffectType::surface_map, &EffectEntry::surface_reflection_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.surface_map.reflection_object"),
    reference_property<effect_reference<EffectType::light_wrap, &EffectEntry::light_wrap_source>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.light_wrap.source_object"),
    reference_property<effect_reference<EffectType::light_wrap, &EffectEntry::light_wrap_point>,
        effect_rule<EffectSourceRule::position>, SampleFinalize::effects>("effect.*.light_wrap.point_object"),
    reference_property<effect_reference<EffectType::tone, &EffectEntry::tone_matte_source>,
        effect_rule<EffectSourceRule::mask>, SampleFinalize::effects>("effect.*.tone.matte_source"),
    reference_property<effect_reference<EffectType::tone, &EffectEntry::tone_light_point>,
        effect_rule<EffectSourceRule::position>, SampleFinalize::effects>("effect.*.tone.light_point"),
    reference_property<effect_reference<EffectType::refine_matte, &EffectEntry::refine_matte_keep>,
        effect_rule<EffectSourceRule::mask>, SampleFinalize::effects>("effect.*.refine_matte.keep_source"),
    reference_property<effect_reference<EffectType::refine_matte, &EffectEntry::refine_matte_remove>,
        effect_rule<EffectSourceRule::mask>, SampleFinalize::effects>("effect.*.refine_matte.remove_source"),
    reference_property<effect_reference<EffectType::vignette, &EffectEntry::vignette_source>,
        effect_rule<EffectSourceRule::shape>, SampleFinalize::effects>("effect.*.vignette.source_object"),
    reference_property<effect_reference<EffectType::speed_lines, &EffectEntry::speed_lines_center>,
        effect_rule<EffectSourceRule::position>, SampleFinalize::effects>("effect.*.speed_lines.center_object"),
    reference_property<effect_reference<EffectType::speed_lines, &EffectEntry::speed_lines_path>,
        effect_rule<EffectSourceRule::shape>, SampleFinalize::effects>("effect.*.speed_lines.path_object"),
    reference_property<effect_reference<EffectType::lens_flare, &EffectEntry::lens_flare_light>,
        effect_rule<EffectSourceRule::position>, SampleFinalize::effects>("effect.*.lens_flare.light_object"),
    reference_property<effect_reference<EffectType::lens_flare, &EffectEntry::lens_flare_dirt_image>,
        effect_rule<EffectSourceRule::object>, SampleFinalize::effects>("effect.*.lens_flare.dirt_image"),
    reference_property<lens_flare_occluder_reference, effect_rule<EffectSourceRule::mask>,
        SampleFinalize::effects>("effect.*.lens_flare.occluder.*"),
    reference_property<effect_reference<EffectType::slice, &EffectEntry::slice_source>,
        effect_rule<EffectSourceRule::shape>, SampleFinalize::effects>("effect.*.slice.source"),
    reference_property<effect_reference<EffectType::coordinate_space, &EffectEntry::coordinate_space_source>,
        effect_rule<EffectSourceRule::shape>, SampleFinalize::effects>("effect.*.coordinate_space.source"),
    reference_property<effect_reference<EffectType::mask, &EffectEntry::mask_source>,
        effect_rule<EffectSourceRule::mask>, SampleFinalize::effects>("effect.*.mask.source"),
    reference_property<effect_reference<EffectType::transition, &EffectEntry::transition_shape_source>,
        effect_rule<EffectSourceRule::shape>, SampleFinalize::effects>("effect.*.transition.shape_source"),
    reference_property<effect_reference<EffectType::transition, &EffectEntry::transition_luma_source>,
        effect_rule<EffectSourceRule::image>, SampleFinalize::effects>("effect.*.transition.luma_source"),
    reference_property<effect_reference<EffectType::path_blur, &EffectEntry::path_blur_source>,
        effect_rule<EffectSourceRule::shape>, SampleFinalize::effects>("effect.*.path_blur_source"),
    reference_property<sdf_source, sdf_rule, SampleFinalize::appearance>("appearance.entry.*.material.sdf_source"),
    reference_property<curvature_source, sdf_rule, SampleFinalize::appearance>("appearance.entry.*.material.curvature.source"),
    reference_property<thickness_source, sdf_rule, SampleFinalize::appearance>("appearance.entry.*.material.thickness.source"),
};
