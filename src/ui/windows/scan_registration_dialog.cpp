#include "scan_registration_dialog.hpp"

#include "product_dialog.hpp"
#include "ui_theme_colors.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/scan_registration.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr int kPreviewEdge = 640;

// The scan for display: premultiplied linear pixels over white, sRGB-encoded.
QImage display_image(const core::ImagePixels& pixels) {
  const double factor = std::max(1.0, double(std::max(pixels.width, pixels.height)) / kPreviewEdge);
  const int width = std::max(1, int(pixels.width / factor)), height = std::max(1, int(pixels.height / factor));
  QImage image(width, height, QImage::Format_RGB32);
  const auto encode = [](float value) {
    value = std::clamp(value, 0.0F, 1.0F);
    return int(std::lround(255 * (value <= 0.0031308F ? value * 12.92F : 1.055F * std::pow(value, 1 / 2.4F) - 0.055F)));
  };
  for (int y = 0; y < height; ++y) {
    auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < width; ++x) {
      const auto& p = pixels.half_rgba[std::size_t(std::min<double>(pixels.height - 1, (y + 0.5) * factor)) * pixels.width +
                                       std::size_t(std::min<double>(pixels.width - 1, (x + 0.5) * factor))];
      const float paper = 1 - std::clamp(core::half_to_float(p[3]), 0.0F, 1.0F);
      row[x] = qRgb(encode(core::half_to_float(p[0]) + paper), encode(core::half_to_float(p[1]) + paper),
                    encode(core::half_to_float(p[2]) + paper));
    }
  }
  return image;
}

// The reference scan with its two register marks; clicks place A, then B, then move
// the nearer mark. Positions are in the scan's pixels.
class MarkPicker final : public QWidget {
 public:
  MarkPicker(QImage image, double scale, QWidget* parent) : QWidget(parent), image_(std::move(image)), scale_(scale) {
    setObjectName(QStringLiteral("ScanMarkPicker"));
    setAccessibleName(QStringLiteral("Register marks"));
    setFixedSize(image_.size());
    setCursor(Qt::CrossCursor);
  }
  std::array<std::optional<core::Point>, 2> marks;
  std::function<void()> changed;

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.drawImage(0, 0, image_);
    const auto accent = theme_color(QColor("#E8A468"));
    for (std::size_t i = 0; i < marks.size(); ++i) {
      if (!marks[i]) continue;
      const QPointF at(marks[i]->x / scale_, marks[i]->y / scale_);
      painter.setPen(QPen(accent, 2));
      painter.setBrush(Qt::NoBrush);
      painter.drawEllipse(at, 9, 9);
      painter.drawLine(at - QPointF(14, 0), at + QPointF(14, 0));
      painter.drawLine(at - QPointF(0, 14), at + QPointF(0, 14));
      painter.drawText(at + QPointF(12, -12), i ? QStringLiteral("B") : QStringLiteral("A"));
    }
  }
  void mousePressEvent(QMouseEvent* event) override {
    const core::Point point{event->position().x() * scale_, event->position().y() * scale_};
    std::size_t index = !marks[0] ? 0 : !marks[1] ? 1 : 0;
    if (marks[0] && marks[1])
      index = std::hypot(marks[0]->x - point.x, marks[0]->y - point.y) <= std::hypot(marks[1]->x - point.x, marks[1]->y - point.y)
          ? 0 : 1;
    marks[index] = point;
    update();
    if (changed) changed();
  }

 private:
  QImage image_;
  double scale_;
};

struct ScanTarget final {
  core::Uuid id;
  std::string name;
  core::ImageIntent image;
};

}  // namespace

bool register_scans(core::EditorServices& editor, const core::Uuid& layer, QWidget* parent) {
  const auto fail = [&](const QString& message) {
    show_message(parent, DialogTone::warning, QStringLiteral("Register Scans"), message);
    return false;
  };
  if (editor.session.transaction_active()) return fail(QStringLiteral("Finish the active edit first."));
  const auto& document = editor.session.document();
  const auto images = editor.drawing_layers.scan_images(layer);
  if (images.size() < 2) return fail(QStringLiteral("Register Scans needs a Drawing Layer with two or more scans."));
  // The reference: the exposed drawing's scan, else the first.
  const auto* group = document.find_group(layer);
  const auto exposed = core::exposed_drawing(*group->drawing_sheet, editor.timeline.current_frame());
  auto reference = images.front();
  for (const auto& id : images)
    for (auto cursor = document.parent_of(id); cursor; cursor = document.parent_of(*cursor))
      if (*cursor == exposed) reference = id;
  const auto reference_image = *document.raster.find_image(reference);
  if (!reference_image.video_source) return fail(QStringLiteral("The scans are still loading; try again in a moment."));
  const auto reference_pixels = reference_image.video_source->frame(0, true);
  if (!reference_pixels || reference_pixels->half_rgba.empty())
    return fail(QStringLiteral("The reference scan could not be read: ") + QString::fromStdString(reference_image.video_source->error()));

  auto preview = display_image(*reference_pixels);
  const double scale = double(reference_pixels->width) / preview.width();
  ProductDialog dialog(parent, QStringLiteral("Register Scans"),
      QStringLiteral("Click two register marks on this scan, such as peg holes or registration crosses, far apart. "
                     "Every other scan moves and turns so its marks line up with these."),
      DialogTone::question, u"crosshair");
  dialog.setObjectName(QStringLiteral("RegisterScansDialog"));
  auto* picker = new MarkPicker(std::move(preview), scale, &dialog);
  const auto pixel_of = [&](core::Point local) {
    return core::scan_local_to_pixel(local, reference_image.width, reference_image.height, reference_pixels->width,
                                     reference_pixels->height);
  };
  const auto& stored = group->drawing_sheet->scan_registration;
  if (stored && stored->reference == reference) { picker->marks[0] = pixel_of(stored->a); picker->marks[1] = pixel_of(stored->b); }
  dialog.add_body(picker);
  auto* body = new QWidget(&dialog);
  auto* form = new QFormLayout(body);
  form->setContentsMargins(0, 0, 0, 0);
  auto* radius = new ScrubbableDoubleSpinBox(body);
  radius->setObjectName(QStringLiteral("RegisterScansRadius"));
  radius->setAccessibleName(QStringLiteral("Search radius"));
  radius->setDecimals(2);
  radius->setRange(8, core::kScanSearchRadiusMaximum);
  radius->setSingleStep(1);
  radius->setSuffix(QStringLiteral(" px"));
  radius->setValue(stored ? stored->radius : core::ScanRegistration{}.radius);
  radius->setToolTip(QStringLiteral("How far, in scan pixels, a mark may sit from its place on this scan"));
  form->addRow(QStringLiteral("Search Radius"), radius);
  dialog.add_body(body);
  auto* confirm = dialog.add_button(QStringLiteral("Register"), QDialog::Accepted, ProductDialog::ButtonRole::primary);
  confirm->setObjectName(QStringLiteral("RegisterScansConfirm"));
  dialog.add_cancel_button();
  dialog.set_default_button(confirm);
  picker->changed = [&] { confirm->setEnabled(picker->marks[0] && picker->marks[1]); };
  picker->changed();
  if (dialog.exec() != QDialog::Accepted || !picker->marks[0] || !picker->marks[1]) return false;
  const std::array<core::Point, 2> marks{*picker->marks[0], *picker->marks[1]};
  const auto local_of = [&](core::Point pixel) {
    return core::scan_pixel_to_local(pixel, reference_image.width, reference_image.height, reference_pixels->width,
                                     reference_pixels->height);
  };
  const core::ScanRegistration registration{reference, local_of(marks[0]), local_of(marks[1]), radius->value()};

  std::vector<ScanTarget> targets;
  for (const auto& id : images)
    if (id != reference) {
      const auto* image = document.raster.find_image(id);
      auto drawing = document.parent_of(id);
      targets.push_back({id, drawing ? std::string(document.name_of(*drawing)) : image->name, *image});
    }
  const auto reference_gray = core::scan_gray(*reference_pixels);
  std::vector<std::optional<core::TransformIntent>> placements(targets.size());
  std::atomic<std::size_t> next{0}, finished{0};
  std::stop_source stop;
  ProgressDialog progress(parent, QStringLiteral("Register Scans"), QStringLiteral("Finding the register marks…"));
  progress.set_range(0, int(targets.size()));
  {
    const auto count = std::clamp<unsigned>(std::thread::hardware_concurrency() / 4, 1, 8);
    std::vector<std::jthread> workers;
    for (unsigned i = 0; i < std::min<std::size_t>(count, targets.size()); ++i)
      workers.emplace_back([&, token = stop.get_token()] {
        for (std::size_t index; !token.stop_requested() && (index = next++) < targets.size(); ++finished) {
          const auto& target = targets[index];
          const auto pixels = target.image.video_source ? target.image.video_source->frame(0, true) : nullptr;
          if (!pixels || pixels->half_rgba.empty()) continue;
          const auto gray = core::scan_gray(*pixels);
          const auto a = core::match_scan_mark(reference_gray, marks[0], gray, registration.radius);
          const auto b = core::match_scan_mark(reference_gray, marks[1], gray, registration.radius);
          if (!a || !b || a->score < core::kScanMatchMinimumScore || b->score < core::kScanMatchMinimumScore) continue;
          const auto local = [&](core::Point pixel) {
            return core::scan_pixel_to_local(pixel, target.image.width, target.image.height, pixels->width, pixels->height);
          };
          placements[index] = core::registered_scan_transform(reference_image.transform,
              {registration.a, registration.b}, target.image.transform, {local(a->position), local(b->position)});
        }
      });
    QEventLoop loop;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
      progress.set_value(int(finished.load()));
      if (finished.load() >= targets.size()) loop.quit();
    });
    progress.set_cancel_handler([&] { stop.request_stop(); loop.quit(); });
    progress.show();
    timer.start(30);
    loop.exec();
    stop.request_stop();
  }
  const bool cancelled = progress.was_canceled();
  progress.finish();
  if (cancelled) return false;
  std::vector<std::pair<core::Uuid, core::TransformIntent>> moved;
  QStringList weak;
  for (std::size_t i = 0; i < targets.size(); ++i) {
    if (placements[i]) moved.emplace_back(targets[i].id, *placements[i]);
    else weak.push_back(QString::fromStdString(targets[i].name));
  }
  const auto result = editor.drawing_layers.apply_scan_registration(layer, registration, moved);
  if (!result.ok) return fail(QString::fromStdString(result.message));
  if (!weak.isEmpty())
    show_message(parent, DialogTone::warning, QStringLiteral("Register Scans"),
                 QStringLiteral("%1 of %2 scans were registered. These were left as they are because their marks "
                                "were not found clearly: %3. Move them by hand, or try a larger Search Radius.")
                     .arg(moved.size()).arg(targets.size()).arg(weak.join(QStringLiteral(", "))));
  return true;
}

}  // namespace vecto::ui::windows
