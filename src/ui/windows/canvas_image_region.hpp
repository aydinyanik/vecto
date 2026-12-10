#pragma once
#include "vecto/core/document_value_types.hpp"

#include <QtCore/QPoint>
#include <QtCore/QString>
#include <functional>
#include <memory>
#include <optional>

class QWidget;

namespace vecto::core { struct ImagePixels; }
namespace vecto::ui::windows {

// The linked image under a canvas point and a square of `size` x `size` of its own
// pixels centred there (kept inside the image), with the view-pixel extent that
// square spans at the current zoom (sampling tools such as Pixel Size). Pixels
// may still be GPU-only (`external`); readers resolve them when sampling.
struct CanvasImageRegion final {
  std::shared_ptr<const core::ImagePixels> pixels;
  std::optional<core::Uuid> owner;  // The image object drawn there.
  int x{}, y{}, width{}, height{};
  double view_size{};
};
using CanvasImageSample = std::function<std::optional<CanvasImageRegion>(QPoint global, int size)>;
// Window-owned like the object reference picker, so nested inspector/FX panels reach the canvas.
void set_canvas_image_sampler(QWidget* scope, CanvasImageSample sample);
std::optional<CanvasImageRegion> canvas_image_at(QWidget* field, QPoint global, int size);

// Point probes of inspector pick modes (the Depth of Field focus pipette): the document point
// under a global position, and one transient canvas label anchored at a document point (an
// empty anchor removes it). Window-owned like the samplers above.
struct CanvasPointProbe final {
  std::function<std::optional<core::Point>(QPoint global)> point;
  std::function<void(std::optional<core::Point> at, const QString& text)> label;
};
void set_canvas_point_probe(QWidget* scope, CanvasPointProbe probe);
std::optional<core::Point> canvas_point_at(QWidget* field, QPoint global);
void show_canvas_probe_label(QWidget* field, std::optional<core::Point> at, const QString& text = {});

}  // namespace vecto::ui::windows
