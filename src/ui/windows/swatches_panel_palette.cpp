// CPANEL-006 image palettes: New Group from Image creates a swatch group of the
// dominant colors of an image file or the selected image object.
#include "swatches_panel.hpp"
#include "file_browser_dialog.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "vecto/application/color_recolor.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>

namespace vecto::ui::windows {
namespace {

// Bounded work: a preview-sized copy feeds the clustering thread.
constexpr int kPaletteSampleSize = 96;
constexpr std::size_t kPaletteColors = 6;

}  // namespace

bool SwatchesPanel::selectionHasImage() const {
  return std::ranges::any_of(editor_.session.selection().ordered,
                             [this](const core::Uuid& id) { return editor_.session.document().raster.find_image(id) != nullptr; });
}

void SwatchesPanel::newGroupFromImage(bool selected_image) {
  if (!selected_image) {
    const auto file = run_file_browser(this, {.mode = FileBrowserMode::open, .title = QStringLiteral("New Group from Image"),
        .filters = QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp *.gif)")});
    if (file.isEmpty()) return;
    QImage image(file);
    if (image.isNull()) {
      report({false, "Could not read " + QFileInfo(file).fileName().toStdString()});
      return;
    }
    extractPalette(image, QFileInfo(file).completeBaseName());
    return;
  }
  for (const auto& id : editor_.session.selection().ordered) {
    const auto* image = editor_.session.document().raster.find_image(id);
    if (!image) continue;
    QImage decoded;
    if (image->original && !image->original->bytes.empty())
      decoded.loadFromData(image->original->bytes.data(), static_cast<qsizetype>(image->original->bytes.size()));
    if (decoded.isNull() && !image->locator.empty()) decoded.load(QString::fromStdString(image->locator));
    if (decoded.isNull()) {
      report({false, "The selected image's pixels are unavailable"});
      return;
    }
    extractPalette(decoded, QString::fromStdString(std::string(editor_.session.document().name_of(id))));
    return;
  }
}

void SwatchesPanel::extractPalette(const QImage& image, QString source) {
  const auto sample = image.scaled(kPaletteSampleSize, kPaletteSampleSize, Qt::KeepAspectRatio,
                                   Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
  std::vector<core::Color> pixels;
  pixels.reserve(static_cast<std::size_t>(sample.width() * sample.height()));
  for (int y = 0; y < sample.height(); ++y)
    for (int x = 0; x < sample.width(); ++x) {
      const QRgb pixel = sample.pixel(x, y);
      pixels.push_back(core::Color{qRed(pixel), qGreen(pixel), qBlue(pixel), qAlpha(pixel)});
    }
  const auto generation = ++palette_generation_;
  QPointer<SwatchesPanel> self(this);
  palette_worker_ = std::jthread([self, generation, source, pixels = std::move(pixels)] {
    auto palette = application::extract_palette(pixels, kPaletteColors, generation);
    QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, source, palette = std::move(palette)] {
      if (!self || self->palette_generation_ != generation || palette.empty()) return;
      auto& editor = self->editor_;
      if (editor.session.transaction_active()) { self->report({false, "Finish the active edit first"}); return; }
      auto result = editor.session.begin_transaction("New Group from Image");
      core::Uuid group;
      if (result.ok) result = editor.swatches.create_swatch_group(source.toStdString(), &group);
      for (std::size_t i = 0; result.ok && i < palette.size(); ++i)
        result = editor.swatches.create_swatch(core::color_hex(palette[i]), palette[i], core::SwatchType::global, group);
      if (!result.ok) {
        if (editor.session.transaction_active()) (void)editor.session.cancel_transaction();
        self->report(result);
        return;
      }
      self->report(editor.session.commit_transaction());
    }, Qt::QueuedConnection);
  });
}

}  // namespace vecto::ui::windows
