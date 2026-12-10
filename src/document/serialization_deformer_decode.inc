// Included by serialization_text_deformer_decode.inc: the deformer structure.
// Its settings are fields of the deformer record; every kind stores its frame
// size (the modifier mapping bounds).
std::string kind;
double columns{}, rows{};
if (!read_string(*properties, kDeformerKind, kind, error) ||
    !read_number(*properties, kBendWidth, value.width, error) ||
    !read_number(*properties, kBendHeight, value.height, error) ||
    !read_number(*properties, kWarpColumns, columns, error) ||
    !read_number(*properties, kWarpRows, rows, error)) return invalid(error);
const auto parsed_kind = parse_deformer_kind(kind);
if (!parsed_kind) return invalid("deformer kind is invalid");
value.kind = *parsed_kind;
if (columns < 2.0 || columns > 16.0 || std::floor(columns) != columns ||
    rows < 2.0 || rows > 16.0 || std::floor(rows) != rows)
  return invalid("advanced deformer integer property is invalid");
value.grid_columns = static_cast<std::uint32_t>(columns);
value.grid_rows = static_cast<std::uint32_t>(rows);
if (!read_owned_noise(node.member("noise"), value.noise, AuthoredRecord::node_noise, value.id, "noise.remap.point.*."))
  return invalid(error);
if (value.kind == DeformerKind::spirograph &&
    !read_record_profile(node.member("spirograph_radius_profile"), value.spirograph.radius_profile, value.id,
                         "profile.spirograph-radius.point.*."))
  return invalid(error);
if (value.kind == DeformerKind::rig_binding) {
  const auto* route = node.member("rig_route");
  if (!expect_kind(route, Json::Kind::array, "rig_route", error)) return invalid(error);
  for (const auto& json : route->array) {
    RigBindingBone bone;
    if (json.kind != Json::Kind::object || !read_string(json, "bone", bone.bone, error) ||
        !is_uuid_v7(bone.bone.text()) || !read_number(json, "x", bone.origin.x, error) ||
        !read_number(json, "y", bone.origin.y, error) || !read_number(json, "angle", bone.angle, error) ||
        !read_number(json, "length", bone.length, error) ||
        (json.member("across_x") && !read_number(json, "across_x", bone.across.x, error)) ||
        (json.member("across_y") && !read_number(json, "across_y", bone.across.y, error)))
      return invalid(error.empty() ? "rig binding route is invalid" : error);
    records.push_back({AuthoredRecord::rig_bone, value.id, {bone.bone}, &json});
    value.rig_binding.route.push_back(std::move(bone));
  }
  if (const auto* method = node.member("rig_method")) {
    const auto parsed = method->kind == Json::Kind::string ? parse_rig_binding_method(method->string) : std::nullopt;
    if (!parsed) return invalid("rig binding method is invalid");
    value.rig_binding.method = *parsed;
  }
  if (const auto* weights = node.member("rig_weights")) {
    if (weights->kind != Json::Kind::array) return invalid("rig binding weights are invalid");
    std::vector<RigPartWeights> parts;
    for (const auto& json : weights->array) {
      RigPartWeights part;
      const auto* bones = json.member("bones");
      if (json.kind != Json::Kind::object || !read_string(json, "part", part.part, error) ||
          !is_uuid_v7(part.part.text()) || !bones || bones->kind != Json::Kind::array ||
          bones->array.size() != value.rig_binding.route.size())
        return invalid(error.empty() ? "rig binding weights are invalid" : error);
      for (const auto& tiles : bones->array)
        if (const auto problem = read_paint_field_tiles(tiles, part.bones.emplace_back())) return invalid(*problem);
      for (const auto& [key, grid] : {std::pair{"mush", &part.mush}, std::pair{"coverage", &part.coverage}})
        if (const auto* tiles = json.member(key))
          if (const auto problem = read_paint_field_tiles(*tiles, *grid)) return invalid(*problem);
      parts.push_back(std::move(part));
    }
    value.rig_binding.weights = make_rig_binding_weights(std::move(parts));
  }
  if (const auto* cage = node.member("rig_cage")) {
    if (cage->kind != Json::Kind::array) return invalid("rig binding cage is invalid");
    std::vector<RigCagePart> parts;
    for (const auto& json : cage->array) {
      RigCagePart part;
      const auto* tiles = json.member("coverage");
      if (json.kind != Json::Kind::object || !read_string(json, "part", part.part, error) ||
          !is_uuid_v7(part.part.text()) || !tiles)
        return invalid(error.empty() ? "rig binding cage is invalid" : error);
      if (const auto problem = read_paint_field_tiles(*tiles, part.coverage)) return invalid(*problem);
      parts.push_back(std::move(part));
    }
    value.rig_binding.cage = make_rig_binding_cage(std::move(parts));
  }
}
// A knot's fields are read with it; a Grid Warp also stores them through its Grid
// Warp knot record.
const auto* knots = node.member("grid_knots");
if (!expect_kind(knots, Json::Kind::array, "grid_knots", error)) return invalid(error);
for (const auto& json : knots->array) {
  GridWarpKnot knot;
  const auto coordinate = [&](std::string_view key, double& output) {
    return read_number(json, key, output, error) && is_finite(output);
  };
  if (json.kind != Json::Kind::object || !read_string(json, "id", knot.id, error) ||
      !is_uuid_v7(knot.id.text()) || !identities.insert(knot.id.text()).second ||
      !coordinate("position.x", knot.position.x) || !coordinate("position.y", knot.position.y) ||
      !coordinate("handle_u.x", knot.handle_u.x) || !coordinate("handle_u.y", knot.handle_u.y) ||
      !coordinate("handle_v.x", knot.handle_v.x) || !coordinate("handle_v.y", knot.handle_v.y) ||
      !read_bool(json, "linked", knot.linked, error)) return invalid(error.empty() ? "grid knot is invalid" : error);
  records.push_back({AuthoredRecord::grid_knot, value.id, {knot.id}, &json});
  value.grid_knots.push_back(std::move(knot));
}
// Absent spline profiles keep their defaults.
for (const auto& [key, pattern, target] : {
         std::tuple{"spline_scale_profile", "profile.spline-scale.point.*.", &value.spline_scale_profile},
         std::tuple{"spline_rotation_profile", "profile.spline-rotation.point.*.", &value.spline_rotation_profile}})
  if (const auto* profile = node.member(key)) {
    target->clear();
    if (!read_record_profile(profile, *target, value.id, pattern)) return invalid(error);
  }
value.radial_scale_profile.clear();
value.radial_rotation_profile.clear();
if (!read_record_profile(node.member("radial_scale_profile"), value.radial_scale_profile, value.id,
                         "profile.pinch-scale.point.*.") ||
    !read_record_profile(node.member("radial_rotation_profile"), value.radial_rotation_profile, value.id,
                         "profile.pinch-rotation.point.*.") ||
    !read_field_assignments(node.member("field_assignments"), value.field_assignments, value.id)) return invalid(error);
