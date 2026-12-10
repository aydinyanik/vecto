// Included by authored_properties.cpp: path point channels by anchor id
// (path.point.<anchor id>.<field>). Coordinates are path-local; handles are
// anchor-relative vectors, a sharp point's collapsed handle reads as zero and a
// zero vector clears the handle. Corner radius exists on sharp and corner points
// that close a contour or have both neighbors.
// An anchor and where it sits in its contour.
template <class Contour>
struct PathAnchorAt final {
  Contour* contour{};
  std::size_t index{};
  explicit operator bool() const noexcept { return contour != nullptr; }
  auto& anchor() const noexcept { return contour->anchors[index]; }
};

// The bound anchor. A serialized path point record binds the anchor's index in
// contour order, checked first, so a path decodes and encodes in linear time.
template <class D>
auto path_anchor(D& path, const PropertyBinding& binding) noexcept {
  using At = PathAnchorAt<std::remove_reference_t<decltype(path.contours.front())>>;
  std::size_t skipped = 0;
  for (auto& contour : path.contours) {
    if (binding.index - skipped < contour.anchors.size()) {
      if (contour.anchors[binding.index - skipped].id == binding.ids[0]) return At{&contour, binding.index - skipped};
      break;
    }
    skipped += contour.anchors.size();
  }
  for (auto& contour : path.contours)
    for (std::size_t index = 0; index < contour.anchors.size(); ++index)
      if (contour.anchors[index].id == binding.ids[0]) return At{&contour, index};
  return At{};
}

// Read(contour, index) gives the channel or nullopt; Write(anchor, value) assigns it.
template <auto Read, auto Write>
constexpr AuthoredProperty path_point_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::number};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* path = find_curve(document, owner);
    const auto at = path ? path_anchor(*path, binding) : PathAnchorAt<const PathContourIntent>{};
    if (!at) return std::nullopt;
    if (const auto value = Read(*at.contour, at.index)) return *value;
    return std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* path = mutable_curve(document, owner);
    const auto at = path ? path_anchor(*path, binding) : PathAnchorAt<PathContourIntent>{};
    if (!at || !Read(*at.contour, at.index)) return false;
    Write(at.anchor(), std::get<double>(value));
    return true;
  };
  return property;
}

// A 3D Spline point's local Z channel (spline_3d.hpp): the anchor's Z, or a
// handle's Z relative to the anchor. A Path has no such channel.
template <double Spline3DAnchorDepth::*Channel>
constexpr AuthoredProperty spline_3d_point_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::number};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* spline = document.splines_3d.find(owner);
    const auto at = spline ? path_anchor(*spline, binding) : PathAnchorAt<const PathContourIntent>{};
    if (!at) return std::nullopt;
    return spline_3d_depth(*spline, at.anchor().id).*Channel;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* spline = document.mutable_find<Spline3DIntent>(owner);
    const auto at = spline ? path_anchor(*spline, binding) : PathAnchorAt<PathContourIntent>{};
    if (!at) return false;
    auto depth = spline_3d_depth(*spline, at.anchor().id);
    depth.*Channel = std::get<double>(value);
    set_spline_3d_depth(*spline, depth);
    return true;
  };
  return property;
}

template <double Point::*Axis>
constexpr auto path_position_read = [](const PathContourIntent& contour, std::size_t index) noexcept {
  return std::optional{contour.anchors[index].position.*Axis};
};
template <double Point::*Axis>
constexpr auto path_position_write = [](PathAnchorIntent& anchor, double value) noexcept {
  anchor.position.*Axis = value;
};
template <std::optional<Point> PathAnchorIntent::*Handle, double Point::*Axis>
constexpr auto path_handle_read = [](const PathContourIntent& contour, std::size_t index) noexcept {
  return std::optional{(contour.anchors[index].*Handle).value_or(Point{}).*Axis};
};
template <std::optional<Point> PathAnchorIntent::*Handle, double Point::*Axis>
constexpr auto path_handle_write = [](PathAnchorIntent& anchor, double value) noexcept {
  auto vector = (anchor.*Handle).value_or(Point{});
  vector.*Axis = value;
  anchor.*Handle = vector == Point{} ? std::nullopt : std::optional{vector};
};
constexpr auto path_corner_read = [](const PathContourIntent& contour, std::size_t index) noexcept {
  return path_point_corner_channel(contour, index) ? std::optional{contour.anchors[index].corner_radius.value_or(0.0)}
                                                   : std::nullopt;
};
// Spline overshoot is bounded at evaluation, like other nonnegative lengths.
constexpr auto path_corner_write = [](PathAnchorIntent& anchor, double value) noexcept {
  anchor.corner_radius = value > 0.0 ? std::optional{value} : std::nullopt;
};

constexpr AuthoredProperty kPathPointProperties[]{
    path_point_property<path_position_read<&Point::x>, path_position_write<&Point::x>>("path.point.*.position.x"),
    path_point_property<path_position_read<&Point::y>, path_position_write<&Point::y>>("path.point.*.position.y"),
    path_point_property<path_handle_read<&PathAnchorIntent::incoming, &Point::x>,
                        path_handle_write<&PathAnchorIntent::incoming, &Point::x>>("path.point.*.incoming.x"),
    path_point_property<path_handle_read<&PathAnchorIntent::incoming, &Point::y>,
                        path_handle_write<&PathAnchorIntent::incoming, &Point::y>>("path.point.*.incoming.y"),
    path_point_property<path_handle_read<&PathAnchorIntent::outgoing, &Point::x>,
                        path_handle_write<&PathAnchorIntent::outgoing, &Point::x>>("path.point.*.outgoing.x"),
    path_point_property<path_handle_read<&PathAnchorIntent::outgoing, &Point::y>,
                        path_handle_write<&PathAnchorIntent::outgoing, &Point::y>>("path.point.*.outgoing.y"),
    path_point_property<path_corner_read, path_corner_write>("path.point.*.corner_radius"),
    spline_3d_point_property<&Spline3DAnchorDepth::position>("path.point.*.position.z"),
    spline_3d_point_property<&Spline3DAnchorDepth::incoming>("path.point.*.incoming.z"),
    spline_3d_point_property<&Spline3DAnchorDepth::outgoing>("path.point.*.outgoing.z"),
};
static_assert(std::size(kPathPointProperties) ==
              kPathPointAnimationFields.size() + kSpline3DPointAnimationFields.size());
