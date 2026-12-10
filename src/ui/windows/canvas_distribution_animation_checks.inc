// Exercise the shared Cloner/Point Generator handles through actual pointer,
// popup and drag events. The channel expectations describe each visible handle.
{
  struct DistributionCase {
    const char* mode;
    std::vector<std::vector<std::string_view>> handles;
    std::array<double, 2> defaults;
  };
  const std::array cases{
      DistributionCase{"grid", {{kClonerGridSpacingX, kClonerGridSpacingY},
          {kClonerGridSpacingX, kClonerGridSpacingY}, {kClonerGridSpacingX, kClonerGridSpacingY}}, {50, 50}},
      DistributionCase{"radial", {{kClonerRadialRadius, kClonerRadialRadiusY},
          {kClonerRadialStartAngle}, {kClonerRadialEndAngle}, {kClonerRadialRadius},
          {kClonerRadialRadiusY}}, {100, 100}},
      DistributionCase{"spiral", {{kClonerRadialRadius, kClonerRadialRadiusY},
          {kClonerRadialStartAngle}, {kClonerRadialRadius}, {kClonerRadialRadiusY}}, {100, 100}},
      DistributionCase{"area", {{kClonerAreaWidth, kClonerAreaHeight},
          {kClonerAreaWidth}, {kClonerAreaHeight}}, {200, 200}}};
  const auto apply = [&](std::vector<PropertyEdit> edits) {
    const auto result = editor_.properties.set_properties(edits);
    return check(result.ok, result.message.c_str());
  };
  for (const bool points_only : {false, true}) for (const auto& route : cases) {
    if (!check(editor_.session.new_document().ok && editor_.timeline.set_auto_key(false).ok && editor_.creation.create_rectangle().ok,
        "distribution source fixture")) return false;
    const auto source = *editor_.session.selection().primary;
    if (!check((points_only ? editor_.creation.create_point_generator() : editor_.creation.create_cloner()).ok &&
        editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok,
        "distribution owner fixture") ||
        !apply({{std::string(kClonerDistribution), std::string(std::string_view(route.mode) == "area" ? "grid" :
            std::string_view(route.mode) == "spiral" ? "radial" : route.mode)}})) return false;
    const std::string_view mode = route.mode;
    if (mode == "grid" && !apply({{std::string(kClonerAreaShape), std::string("8")}, {std::string(kClonerGridCountY), 4.0},
        {std::string(kClonerGridSpacingX), 75.0}, {std::string(kClonerGridSpacingY), 45.0}})) return false;
    if (mode == "spiral" && !apply({{std::string(kClonerRadialPattern), std::string("1")}})) return false;
    if ((mode == "radial" || mode == "spiral") && !apply({{std::string(kClonerRadialLinkedRadii), false},
        {std::string(kClonerRadialRadius), 140.0}, {std::string(kClonerRadialRadiusY), 110.0}})) return false;
    if (mode == "area" && (!apply({{std::string(kClonerAreaReference), source.text()}}) ||
        !apply({{std::string(kClonerAreaShape), std::string("0")},
            {std::string(kClonerAreaWidth), 300.0}, {std::string(kClonerAreaHeight), 230.0}}))) return false;
    prepare();
    const auto id = *editor_.session.selection().primary;
    const auto base = *point_distribution_intent(editor_.session.document(), id);
    const auto at = [&](std::size_t index) {
      const auto& document = editor_.session.displayed_document();
      const auto* intent = point_distribution_intent(document, id);
      const auto unit = canvas_->view_point_for_world({1, 0}) - canvas_->view_point_for_world({0, 0});
      const auto handles = point_distribution_world_handles(*intent, *document.world_matrix(id),
          std::hypot(unit.x(), unit.y()));
      return canvas_->view_point_for_world(handles[index]);
    };
    const auto unkeyed = editor_.session.document();
    for (std::size_t index = 0; index < route.handles.size(); ++index) {
      const auto history = editor_.session.undo_size();
      alt_key(at(index));
      if (!check(editor_.session.document().base_animation_tracks().size() == route.handles[index].size(),
          "distribution Alt-click keys only the hit handle's channels"))
        std::fprintf(stderr, "Distribution fixture: %s %s handle %zu\n",
            points_only ? "Point Generator" : "Cloner", route.mode, index);
      for (const auto property : route.handles[index])
        check(editor_.session.document().find_base_animation_track(id, property), "distribution handle channel exists");
      if (!check(editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == unkeyed,
          "distribution handle keying is one exact undo")) return false;
      sync_panels();
    }
    if (!menu_command(at(0), "parameterHandleSetKey", "not animated")) return false;
    const auto keyed = editor_.session.document();
    check(editor_.timeline.set_current_frame(10).ok, "distribution active-track frame"); sync_panels();
    const auto history = editor_.session.undo_size();
    drag(at(0), {24, -18});
    const auto animated = editor_.session.document();
    for (const auto property : route.handles.front()) {
      const auto* track = animated.find_base_animation_track(id, property);
      check(track && track->keys.size() == 2, "distribution drag edits enabled component tracks");
    }
    check(*point_distribution_intent(animated, id) == base &&
        *point_distribution_intent(editor_.session.displayed_document(), id) != base &&
        editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == keyed &&
        editor_.session.redo().ok && editor_.session.document() == animated,
        "distribution drag samples without baking and restores exact single-step history");
    sync_panels(); drag(at(0), {18, -14}, true);
    check(editor_.session.document() == animated, "distribution Escape cancels the compound preview");
    const auto reset_history = editor_.session.undo_size();
    if (!menu_command(at(0), "parameterHandleReset", "key on current frame")) return false;
    for (std::size_t component = 0; component < 2; ++component) {
      const auto value = animation_base_value(editor_.session.displayed_document(), id, route.handles[0][component]);
      check(value && std::get_if<double>(&*value) && std::get<double>(*value) == route.defaults[component],
          "distribution reset uses authored defaults rather than the current sample");
    }
    check(*point_distribution_intent(editor_.session.document(), id) == base &&
        editor_.session.undo_size() == reset_history + 1 && editor_.session.undo().ok && editor_.session.document() == animated &&
        editor_.session.redo().ok, "distribution reset preserves source and one-step history");
    sync_panels();
    if (!menu_command(at(0), "parameterHandleClearKey", "key on current frame") ||
        !menu_command(at(0), "parameterHandleClearTrack", "animated; no key on current frame")) return false;
    check(editor_.session.document().base_animation_tracks().empty(), "distribution clear removes its component tracks");
    check(editor_.timeline.set_auto_key(true).ok, "distribution Auto Key"); sync_panels();
    drag(at(0), {22, -16});
    check(editor_.session.document().base_animation_tracks().size() == 2 &&
        *point_distribution_intent(editor_.session.document(), id) == base,
        "distribution Auto Key creates component tracks without baking");
    for (const auto property : route.handles.front()) {
      const auto* track = editor_.session.document().find_base_animation_track(id, property);
      if (!check(track && editor_.timeline.set_animation_track_enabled(track->id, false).ok,
          "disable distribution component track")) return false;
    }
    sync_panels(); const auto disabled = editor_.session.document().base_animation_tracks();
    drag(at(0), {20, -15});
    check(editor_.session.document().base_animation_tracks() == disabled &&
        *point_distribution_intent(editor_.session.document(), id) != base,
        "disabled distribution drag edits base and preserves keys despite Auto Key");
    if (!menu_command(at(0), "parameterHandleReset", "animation track disabled")) return false;
    check(editor_.session.document().base_animation_tracks() == disabled, "disabled distribution reset preserves all keys");
    Document decoded;
    check(DocumentCodec::decode(DocumentCodec::encode(editor_.session.document()), decoded).ok &&
        decoded == editor_.session.document(), "distribution handle animation persists exactly");

    if (std::string_view(route.mode) != "radial" && std::string_view(route.mode) != "area") continue;
    check(editor_.timeline.set_auto_key(false).ok, "linked distribution fixture disables Auto Key");
    if (!menu_command(at(0), "parameterHandleClearTrack", "animation track disabled")) return false;
    const bool radial = std::string_view(route.mode) == "radial";
    if (radial) {
      check(editor_.timeline.set_current_frame(0).ok &&
          editor_.timeline.add_or_update_keys({std::string(kClonerRadialLinkedRadii)}).ok &&
          editor_.timeline.set_current_frame(20).ok &&
          editor_.properties.set_properties({{std::string(kClonerRadialLinkedRadii), true}}).ok,
          "radial linked mode is sampled from a Step track");
      check(!point_distribution_intent(editor_.session.document(), id)->cloner_radial_linked_radii &&
          point_distribution_intent(editor_.session.displayed_document(), id)->cloner_radial_linked_radii,
          "radial linked sample preserves independent authored mode");
    } else {
      check(editor_.properties.set_properties({{std::string(kClonerAreaShape), std::string("2")}}).ok,
          "circular Area exposes linked size handles");
    }
    sync_panels();
    const auto linked_base = *point_distribution_intent(editor_.session.document(), id);
    const auto linked = editor_.session.document();
    const auto property = radial ? kClonerRadialRadius : kClonerAreaWidth;
    for (const auto index : radial ? std::array<std::size_t, 3>{0, 3, 4} : std::array<std::size_t, 3>{0, 1, 2}) {
      alt_key(at(index));
      check(editor_.session.document().base_animation_tracks().size() == linked.base_animation_tracks().size() + 1 &&
          editor_.session.document().find_base_animation_track(id, property) &&
          !editor_.session.document().find_base_animation_track(id, radial ? kClonerRadialRadiusY : kClonerAreaHeight),
          "linked joint and axis handles key only the independent size channel");
      if (!check(editor_.session.undo().ok && editor_.session.document() == linked, "linked handle undo is exact")) return false;
      sync_panels();
    }
    if (!menu_command(at(0), "parameterHandleSetKey", "not animated")) return false;
    drag(at(0), {21, -17});
    if (!menu_command(at(0), "parameterHandleReset", "key on current frame")) return false;
    const auto* sampled = point_distribution_intent(editor_.session.displayed_document(), id);
    check((radial ? sampled->cloner_radial_radius == 100 && sampled->cloner_radial_radius_y == 100
                  : sampled->cloner_area_radius == Point{100, 100}) &&
        *point_distribution_intent(editor_.session.document(), id) == linked_base,
        "linked reset samples both dimensions through one channel without baking");
  }
}
