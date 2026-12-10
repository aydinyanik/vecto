namespace vecto::ui::windows {
namespace {

// The grid lives in the Field's local space; a uniform local scale converts
// document-unit brush sizes into it.
inline double paint_field_local_scale(const core::AffineTransform& inverse_world) noexcept {
  return std::sqrt(std::max(1.0e-12, std::abs(inverse_world.a * inverse_world.d - inverse_world.b * inverse_world.c)));
}

}  // namespace

















// Brush cursor: a document-unit circle, colored by mode like the Point Cloud brush.


}  // namespace vecto::ui::windows
