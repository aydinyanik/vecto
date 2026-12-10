#pragma once

namespace vecto::core {
class EditorCore;
struct Uuid;
struct ActionResult;
struct EffectSelection;
// One atomic authored command; the controller's graph reads evaluated poses.
class SpectralLightBinding final {
 public:
  explicit SpectralLightBinding(EditorCore& editor) noexcept : editor_(editor) {}
  [[nodiscard]] ActionResult bind(const EffectSelection&, const Uuid& light);
 private:
  EditorCore& editor_;
};
} // namespace vecto::core
