// Graph-local Fields use the same production viewport gestures and key menu.
{
  stage("Graph Field handles");
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.properties.set_properties({{std::string(kTransformPositionX), 600.0}, {std::string(kTransformPositionY), 400.0}}).ok &&
      editor_.node_graphs.add_node_graphs().ok && editor_.timeline.set_default_interpolation(AnimationInterpolation::linear).ok,
      "graph Field viewport fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  auto graph = editor_.session.document().object_of(owner)->node_graphs.front();
  const NodeGraphRef ref{owner, graph.id};
  PropertyGraphNode field; field.id = make_uuid_v7();
  if (!check(configure_graph_field(field, "field.ellipse"), "graph Ellipse Field constructor")) return false;
  field.native_values[graph_native_property_index(field, kFieldSizeX)] = 240.;
  field.native_values[graph_native_property_index(field, kFieldSizeY)] = 160.;
  graph.nodes = {field};
  if (!check(editor_.node_graphs.replace_node_graph(ref, graph).ok, "install graph Field")) return false;
  prepare(); editor_.node_graphs.set_graph_viewport_node(GraphNodeRef{ref, field.id, {}}); sync_panels(); wait(80);
  const auto position = [&](std::size_t index) {
    const auto bounds = canvas_->field_parameter_handle_geometry(index);
    check(bounds.has_value(), "graph Field renders native viewport handles");
    return bounds ? QPointF(bounds->center()) : QPointF{};
  };
  const auto x = graph_parameter_property(ref.tag, field.id, kFieldSizeX);
  const auto y = graph_parameter_property(ref.tag, field.id, kFieldSizeY);
  const auto base = editor_.session.document(); const auto history = editor_.session.undo_size();
  alt_key(position(4));
  if (!check(editor_.session.document().find_base_animation_track(owner, x) && editor_.session.document().find_base_animation_track(owner, y) &&
      editor_.session.undo_size() == history + 1 && editor_.session.document().fields().empty(),
      "graph compound handle Alt-click keys node dimensions, without creating scene Fields")) return false;
  if (!menu_command(position(4), "parameterHandleClearTrack", "key on current frame") ||
      !menu_command(position(4), "parameterHandleSetKey", "not animated")) return false;
  check(editor_.timeline.set_current_frame(10).ok, "graph handle active-track frame"); sync_panels();
  const auto before_drag = editor_.session.document(); const auto drag_history = editor_.session.undo_size();
  drag(position(4), {24, -18});
  const auto resized = editor_.session.document();
  const auto preview = editor_.node_graphs.graph_viewport_field();
  if (!check(preview && preview->document->find_field(preview->target)->size != Point{240, 160} &&
      *graph_node(*node_graph(resized, ref), field.id) == *graph_node(*node_graph(base, ref), field.id) &&
      resized.find_base_animation_track(owner, x)->keys.size() == 2 && resized.find_base_animation_track(owner, y)->keys.size() == 2 &&
      editor_.session.undo_size() == drag_history + 1 && editor_.session.undo().ok && editor_.session.document() == before_drag &&
      editor_.session.redo().ok && editor_.session.document() == resized,
      "graph handle drag keys sampled settings and restores one exact undo/redo")) return false;
  sync_panels(); drag(position(4), {18, -12}, true);
  check(editor_.session.document() == resized, "graph handle Escape restores the complete compound preview");
  if (!menu_command(position(4), "parameterHandleReset", "key on current frame")) return false;
  const auto reset = editor_.node_graphs.graph_viewport_field();
  check(reset && reset->document->find_field(reset->target)->size == Point{200, 200} &&
      *graph_node(*node_graph(editor_.session.document(), ref), field.id) == *graph_node(*node_graph(base, ref), field.id),
      "graph handle Reset uses native defaults through active tracks without changing base intent");
  check(editor_.timeline.set_auto_key(true).ok && editor_.timeline.set_animation_track_enabled(editor_.session.document().find_base_animation_track(owner, x)->id, false).ok,
      "graph handle disabled-track fixture"); sync_panels();
  const auto disabled_keys = editor_.session.document().find_base_animation_track(owner, x)->keys;
  drag(position(2), {24, 0});
  check(editor_.session.document().find_base_animation_track(owner, x)->keys == disabled_keys &&
      std::get<double>(*animation_base_value(editor_.session.document(), owner, x)) != 240,
      "graph handle respects disabled-track base editing under Auto Key");
  check(editor_.timeline.set_auto_key(false).ok, "restore Auto Key");
  editor_.node_graphs.set_graph_viewport_node({}); sync_panels();
}
// Generic graph node handles (procedural-materials.md 6.3) edit through the node inspector's
// path: a Create Grid node's size, with a second selected Create Grid edited with it.
{
  stage("Graph node handles");
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.properties.set_properties({{std::string(kTransformPositionX), 600.0}, {std::string(kTransformPositionY), 400.0}}).ok &&
      editor_.node_graphs.add_node_graphs().ok, "graph node handle fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  auto graph = editor_.session.document().object_of(owner)->node_graphs.front();
  const NodeGraphRef ref{owner, graph.id};
  PropertyGraphNode grid; grid.id = make_uuid_v7();
  if (!check(configure_graph_native(grid, "grid"), "graph Create Grid constructor")) return false;
  auto other = grid; other.id = make_uuid_v7(); other.position = {0, 160};
  graph.nodes = {grid, other};
  if (!check(editor_.node_graphs.replace_node_graph(ref, graph).ok, "install graph Create Grid nodes")) return false;
  prepare(); editor_.node_graphs.set_graph_viewport_node(GraphNodeRef{ref, grid.id, {}}, {grid.id, other.id}); sync_panels(); wait(80);
  const auto corner = [&] {
    const auto at = canvas_->graph_node_handle_view(0);
    check(at.has_value(), "a viewed Create Grid node shows its size handle");
    return at.value_or(QPointF{});
  };
  const auto width = [&](const Uuid& node) { return graph_parameter_property(ref.tag, node, kPrimitiveWidth); };
  const auto value = [&](const Uuid& node) { return std::get<double>(*animation_base_value(editor_.session.document(), owner, width(node))); };
  const double start = value(grid.id);
  const auto before = editor_.session.document(); const auto history = editor_.session.undo_size();
  drag(corner(), {30, 0});
  const auto resized = editor_.session.document();
  if (!check(value(grid.id) > start && value(other.id) == value(grid.id) && !resized.find_base_animation_track(owner, width(grid.id)) &&
      editor_.session.undo_size() == history + 1 && editor_.session.undo().ok && editor_.session.document() == before &&
      editor_.session.redo().ok && editor_.session.document() == resized,
      "node handle drag edits both selected nodes' base settings as one undo/redo")) return false;
  check(editor_.timeline.set_auto_key(true).ok && editor_.timeline.set_current_frame(10).ok, "node handle Auto Key fixture"); sync_panels();
  drag(corner(), {20, 0});
  check(editor_.session.document().find_base_animation_track(owner, width(grid.id)) &&
      editor_.session.document().find_base_animation_track(owner, width(other.id)),
      "node handle drag under Auto Key keys every selected node");
  check(editor_.timeline.set_auto_key(false).ok && editor_.timeline.set_current_frame(20).ok, "node handle key fixture"); sync_panels();
  alt_key(corner());
  check(editor_.session.document().find_base_animation_track(owner, width(grid.id))->keys.size() == 2,
      "node handle Alt-click keys its settings");
  const double base_width = value(grid.id);
  if (!menu_command(corner(), "parameterHandleReset", "key on current frame")) return false;
  const auto initial = graph_node_handle_default(grid, kPrimitiveWidth);
  check(initial && value(grid.id) == base_width &&
      std::get<double>(*animation_base_value(editor_.session.displayed_document(), owner, width(grid.id))) == *initial,
      "node handle Reset restores the node kind's defaults through active tracks, not base intent");
  editor_.node_graphs.set_graph_viewport_node({}); sync_panels();
}
// An FX node of an object graph keeps its stack FX handles: Radial Blur's centre drags and keys.
{
  stage("Graph FX node handles");
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.node_graphs.add_node_graphs().ok, "graph FX node fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const NodeGraphRef ref{owner, editor_.session.document().object_of(owner)->node_graphs.front().id};
  auto staged = editor_.session.document();
  const auto blur = staged.effects.add_graph_fx_node(owner, ref.tag, EffectType::radial_blur, {0, 0});
  if (!check(!blur.empty() && editor_.node_graphs.replace_node_graph(ref, *node_graph(staged, ref)).ok,
      "install a graph Radial Blur node")) return false;
  prepare();
  if (!check(editor_.session.select_effect(EffectSelection{owner, blur}).ok, "select the FX node's member")) return false;
  editor_.node_graphs.set_graph_viewport_node(GraphNodeRef{ref, blur, {}}, {blur}); sync_panels(); wait(80);
  const auto center = [&] {
    const auto at = canvas_->effect_parameter_handle_geometry(0);
    check(at.has_value(), "a viewed FX node shows its FX centre handle");
    return at ? QPointF(at->center()) : QPointF{};
  };
  const auto settings = [&] {
    const auto& entries = *editor_.session.document().effects.effect_entries(owner, blur);
    const auto& value = *std::ranges::find(entries, blur, &EffectEntry::id);
    return Point{value.radial_blur_center_x, value.radial_blur_center_y};
  };
  const auto start = settings(); const auto before = editor_.session.document(); const auto history = editor_.session.undo_size();
  drag(center(), {30, 0});
  const auto moved = editor_.session.document();
  check(settings() != start && editor_.session.undo_size() == history + 1 && editor_.session.undo().ok &&
      editor_.session.document() == before && editor_.session.redo().ok && editor_.session.document() == moved,
      "an FX node's centre drags like the stack FX, as one undo/redo");
  sync_panels(); alt_key(center());
  check(editor_.session.document().find_base_animation_track(owner, effect_animation_property(blur, "radial_blur_center_x")) != nullptr,
      "an FX node's centre keys on its object from the canvas");
  editor_.node_graphs.set_graph_viewport_node({}); sync_panels();
}
// A Rasterize node's fills keep the gradient handles, placed on the geometry it draws.
{
  stage("Graph Rasterize gradient handles");
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.node_graphs.add_node_graphs().ok, "graph Rasterize fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  const NodeGraphRef ref{owner, editor_.session.document().object_of(owner)->node_graphs.front().id};
  auto staged = editor_.session.document();
  const auto rasterize = staged.effects.add_graph_fx_node(owner, ref.tag, EffectType::rasterize, {300, 0});
  auto edited = *node_graph(staged, ref);
  PropertyGraphNode shape; shape.id = make_uuid_v7();
  PropertyGraphNode output; output.id = make_uuid_v7();
  output.kind = PropertyGraphNodeKind::fx_output; output.inputs[0] = rasterize;
  if (!check(!rasterize.empty() && configure_graph_native(shape, "circle"), "graph Rasterize nodes")) return false;
  std::ranges::find(edited.nodes, rasterize, &PropertyGraphNode::id)->inputs[0] = shape.id;
  edited.nodes.push_back(shape); edited.nodes.push_back(output);
  if (!check(editor_.node_graphs.replace_node_graph(ref, edited).ok, "wire Circle -> Rasterize -> Image Output")) return false;
  const auto fill_of = [&] { return graph_appearance_member(editor_.session.document(), owner, rasterize)->rasterize_appearance.front(); };
  const AppearanceEntrySelection fill{AppearanceTarget{AppearanceOwnerKind::graph_node, owner, rasterize}, fill_of().id};
  if (!check(editor_.appearance.set_fill_material_type({fill}, FillMaterialType::linear_gradient).ok,
      "a gradient on the Rasterize fill")) return false;
  prepare();
  if (!check(editor_.session.select_effect(EffectSelection{owner, rasterize}).ok, "select the Rasterize member")) return false;
  editor_.node_graphs.set_graph_viewport_node(GraphNodeRef{ref, rasterize, {}}, {rasterize}); sync_panels(); wait(120);
  const auto handle = canvas_->material_gradient_handle_view();
  if (!check(handle.has_value(), "a viewed Rasterize node shows its fill's gradient handles")) return false;
  const auto start = fill_of(); const auto before = editor_.session.document(); const auto history = editor_.session.undo_size();
  drag(*handle, {40, 0});
  const auto moved = editor_.session.document();
  check(!(fill_of() == start) && editor_.session.undo_size() == history + 1 && editor_.session.undo().ok &&
      editor_.session.document() == before && editor_.session.redo().ok && editor_.session.document() == moved,
      "a Rasterize fill's gradient drags on the canvas as one undo/redo");
  editor_.node_graphs.set_graph_viewport_node({}); sync_panels();
}
// A Transform node shows the same Move tool box as the Transform FX: dragging inside moves its
// Position through the node inspector's path.
{
  stage("Graph Transform node box");
  if (!check(editor_.timeline.set_auto_key(false).ok && editor_.session.new_document().ok && editor_.creation.create_rectangle().ok &&
      editor_.node_graphs.add_node_graphs().ok, "graph Transform node fixture")) return false;
  const auto owner = *editor_.session.selection().primary;
  auto graph = editor_.session.document().object_of(owner)->node_graphs.front();
  const NodeGraphRef ref{owner, graph.id};
  PropertyGraphNode shape; shape.id = make_uuid_v7();
  PropertyGraphNode move; move.id = make_uuid_v7(); move.position = {300, 0};
  if (!check(configure_graph_native(shape, "circle") && configure_graph_native(move, kGraphTransform),
      "graph Circle and Transform nodes")) return false;
  move.inputs[0] = shape.id;
  graph.nodes = {shape, move};
  if (!check(editor_.node_graphs.replace_node_graph(ref, graph).ok, "wire Circle -> Transform")) return false;
  prepare(); editor_.node_graphs.set_graph_viewport_node(GraphNodeRef{ref, move.id, {}}, {move.id}); sync_panels(); wait(80);
  const auto nw = canvas_->transform_box_handle_view(0), se = canvas_->transform_box_handle_view(4);
  if (!check(nw && se && canvas_->transform_box_handle_view(9) && !canvas_->graph_node_handle_view(0),
      "a viewed Transform node shows the Move tool's box")) return false;
  const auto position = [&] {
    return std::get<double>(*animation_base_value(editor_.session.document(), owner,
                                                  graph_parameter_property(ref.tag, move.id, kGraphTransformPositionX)));
  };
  const auto before = editor_.session.document(); const auto history = editor_.session.undo_size();
  drag((*nw * 3. + *se) * .25, {30, 0});
  const auto moved = editor_.session.document();
  check(position() > 1. && editor_.session.undo_size() == history + 1 && editor_.session.undo().ok &&
      editor_.session.document() == before && editor_.session.redo().ok && editor_.session.document() == moved,
      "dragging inside the Transform node box moves its Position as one undo/redo");
  editor_.node_graphs.set_graph_viewport_node({}); sync_panels();
}
