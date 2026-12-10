#pragma once
#include "vecto/core/evaluated_effect.hpp"
#include <functional>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// The desktop supplies its native GPU canvas; widget-only hosts need no renderer.
struct LensPreviewBinding final {
  QWidget* widget{};
  std::function<void(const core::EvaluatedEffect*)> update;
};
using LensPreviewFactory = std::function<LensPreviewBinding(QWidget*)>;
inline LensPreviewFactory& lens_preview_factory() {
  static LensPreviewFactory factory;
  return factory;
}
void install_lens_preview();
} // namespace vecto::ui::windows
