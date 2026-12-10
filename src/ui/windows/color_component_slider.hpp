#pragma once

#include "latest_pointer_frame_coalescer.hpp"
#include "vecto/application/color_picker.hpp"

#include <QtWidgets/QSlider>

#include <optional>

class QHideEvent;
class QMouseEvent;
class QPaintEvent;

namespace vecto::ui::windows {

class ColorComponentSlider final : public QSlider {
 public:
  explicit ColorComponentSlider(QWidget* parent = nullptr);
  void configure(application::ColorModel model, application::ColorChannels channels,
                 int component, double minimum, double maximum, core::ColorProfile gamut,
                 double offset = 0.0, double factor = 1.0,
                 std::optional<core::Color> source = std::nullopt);

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  void setFromPosition(double x);
  [[nodiscard]] core::Color preview_color(application::ColorChannels channels) const;
  LatestPointerFrameCoalescer pointer_updates_;
  application::ColorModel model_{application::ColorModel::hwb};
  application::ColorChannels channels_{};
  core::ColorProfile gamut_{core::ColorProfile::srgb};
  int component_{};
  double minimum_{};
  double maximum_{1.0};
  double offset_{};
  double factor_{1.0};
  std::optional<core::Color> source_;
};

}  // namespace vecto::ui::windows
