#include "effector_property_eligibility.hpp"
#include "vecto/core/text_effector.hpp"

namespace vecto::core {

bool effector_property_eligible(const EffectorIntent& value, std::string_view property) noexcept {
  if (property.starts_with("effector.text."))
    return value.kind == EffectorKind::text && text_effector_property(property);
  if (property.starts_with("scalar_noise.")) return value.kind == EffectorKind::shader;
  if (property == "effector.use_value") return true;
  if (property == "effector.value") return value.kind != EffectorKind::delete_members;
  if (property == kEffectorKind) return false;
  if (property == kEffectorOpacity) return value.kind != EffectorKind::delete_members;
  if (property == kEffectorTransformSpace || property == kEffectorWrapAlong || property == kEffectorWrapAcross)
    return value.kind != EffectorKind::target && value.kind != EffectorKind::delete_members;
  const bool channel =
      property == kEffectorPositionEnabled ||
      property == kEffectorPositionX || property == kEffectorPositionY || property == kEffectorPositionZ ||
      property == kEffectorRotationEnabled || property == kEffectorRotation ||
      property == kEffectorRotationX || property == kEffectorRotationY ||
      property == kEffectorScaleEnabled || property == kEffectorUniformScale || property == kEffectorScaleX ||
      property == kEffectorScaleY || property == kEffectorScaleZ || property == kEffectorSourceOffset || property == kEffectorTimeOffset ||
      property == kEffectorDrawOrder ||
      property == kEffectorHue ||
      property == kEffectorSaturation || property == kEffectorLightness;
  if (channel) return value.kind != EffectorKind::target && value.kind != EffectorKind::delete_members;
  if (property == kEffectorSpeed) return value.kind == EffectorKind::random;
  if (property == kEffectorPhase || property == kEffectorLoopPhase)
    return value.kind == EffectorKind::random || value.kind == EffectorKind::shader;
  if (property == kEffectorSeed) return value.kind == EffectorKind::random || value.kind == EffectorKind::spline;
  if (property.starts_with("effector.sampler.")) return value.kind == EffectorKind::sampler;
  if (property.starts_with("effector.sound.")) return value.kind == EffectorKind::sound;
  if (property == kEffectorStepStart || property == kEffectorStepEnd) return value.kind == EffectorKind::step;
  if (property == kEffectorShaderSizeX || property == kEffectorShaderSizeY) return value.kind == EffectorKind::shader;
  if (property == kEffectorTarget || property == kEffectorTargetX ||
      property == kEffectorTargetY || property == kEffectorTargetAxis)
    return value.kind == EffectorKind::target;
  if (property == kEffectorSpline || property.starts_with("effector.spline.")) return value.kind == EffectorKind::spline;
  return false;
}

}  // namespace vecto::core
