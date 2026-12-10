#pragma once
// Canvas overlay labels (first used by the rigging Stage 11d joint guide): text the UI
// renders once with Qt in the interface theme, as images the overlay pass draws each
// frame on the presented image.
#include <QtCore/QHash>
#include <QtCore/QString>

#include <memory>

namespace vecto::renderer {
class OverlayLabelImage;
}

namespace vecto::ui::windows {

class CanvasLabelCache final {
 public:
  // The label for `text` at `device_scale` in the current theme; a theme or scale
  // change renders the labels again.
  [[nodiscard]] std::shared_ptr<const renderer::OverlayLabelImage> image(const QString& text, double device_scale);

 private:
  QHash<QString, std::shared_ptr<const renderer::OverlayLabelImage>> images_;
  int theme_{-1};
  double scale_{};
};

}  // namespace vecto::ui::windows
