namespace vecto::ui::windows {

namespace {

inline bool is_canvas_gradient_type(core::FillMaterialType type) noexcept {
  return type == core::FillMaterialType::linear_gradient ||
      type == core::FillMaterialType::radial_gradient ||
      type == core::FillMaterialType::conic_gradient ||
      type == core::FillMaterialType::diamond_gradient ||
      type == core::FillMaterialType::freeform_gradient ||
      type == core::FillMaterialType::noise ||
      type == core::FillMaterialType::perlin_fbm ||
      type == core::FillMaterialType::worley ||
      type == core::FillMaterialType::sdf_gradient;
}

}  // namespace











































}  // namespace vecto::ui::windows
