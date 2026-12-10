// Private copy-time proof, not a sampled-frame approximation of moving parents.
// Any finite invertible static affine chain has an exact input-space conversion.
namespace {
std::optional<AffineTransform> static_copy_parent_space(
    const Document& document, const Uuid& artboard, std::optional<Uuid> parent) {
  const auto* board = document.find_artboard(artboard);
  if (!board) return std::nullopt;
  const auto supported = [](AffineTransform matrix) {
    return std::isfinite(matrix.a) && std::isfinite(matrix.b) &&
           std::isfinite(matrix.c) && std::isfinite(matrix.d) &&
           std::isfinite(matrix.tx) && std::isfinite(matrix.ty) && inverse(matrix).has_value();
  };
  const auto dynamic = [&](const Uuid& owner) {
    return document.physics.rigid_body(owner) || document.physics.rope(owner) ||
           document.physics.physics_bake(owner) || document.attachments.attachment_tag(owner) ||
           std::ranges::any_of(document.composed_read_animation_tracks(), [&](const auto& track) {
             return track.owner == owner && track.property.starts_with("transform.");
           });
  };
  const auto board_matrix = affine_from(board->transform);
  if (dynamic(board->id) || !supported(board_matrix)) return std::nullopt;
  AffineTransform result;
  std::unordered_set<std::string> visited;
  for (; parent; parent = document.parent_of(*parent)) {
    if (!visited.insert(parent->text()).second || dynamic(*parent)) return std::nullopt;
    const auto* transform = document.transform_of(*parent);
    if (!transform) return std::nullopt;
    // As Document::world_matrix: a Layout-managed ancestor sits in its slot's input space.
    const auto matrix = compose(layout_input_matrix(document, *parent), affine_from(*transform));
    if (!supported(matrix)) return std::nullopt;
    result = compose(matrix, result);
    if (!supported(result)) return std::nullopt;
  }
  result = compose(board_matrix, result);
  return supported(result) ? std::optional{result} : std::nullopt;
}
}  // namespace
