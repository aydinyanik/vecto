#include "material_object_thumbnails.hpp"

#include "drawing_thumbnails.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <QtCore/QObject>
#include <QtCore/QThreadPool>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

// Linear working-space premultiplied pixels as an sRGB image.
QImage to_image(std::vector<std::array<float, 4>> pixels, int width, int height) {
  if (pixels.size() != std::size_t(width) * std::size_t(height)) return {};
  color::Processor(color::Direction::working_to_srgb).apply(pixels, true);
  QImage image(width, height, QImage::Format_RGBA8888_Premultiplied);
  for (int y = 0; y < height; ++y) {
    auto* row = image.scanLine(y);
    for (int x = 0; x < width; ++x) {
      const auto& pixel = pixels[std::size_t(y) * std::size_t(width) + std::size_t(x)];
      const float alpha = std::clamp(pixel[3], 0.F, 1.F);
      for (int c = 0; c < 4; ++c)
        row[x * 4 + c] = uchar(std::lround((c == 3 ? alpha : std::clamp(pixel[c], 0.F, alpha)) * 255.F));
    }
  }
  return image;
}

bool same_items(const std::vector<core::DrawItem>& a, const std::vector<core::DrawItem>& b) {
  return a.size() == b.size() &&
         std::ranges::equal(a, b, [](const auto& x, const auto& y) { return core::same_draw_item(x, y); });
}

}  // namespace

MaterialObjectThumbnails::MaterialObjectThumbnails(QObject* owner) : owner_(owner) {}

void MaterialObjectThumbnails::retain(const std::vector<core::Uuid>& materials) {
  std::erase_if(*entries_, [&](const auto& entry) { return std::ranges::find(materials, entry.first) == materials.end(); });
}

QImage MaterialObjectThumbnails::lookup(const core::EvaluatedScene& scene, const core::Uuid& material, int height) {
  // The Base Color capture when a mesh reads it: the canvas may show another channel.
  const auto* source = &scene;
  const auto key = core::material_channel_key(material, core::kMaterialBaseColorChannel);
  for (const auto& [name, captured] : scene.material_channels)
    if (name == key && captured) source = captured.get();
  std::vector<core::DrawItem> items;
  for (const auto& item : source->items.view())
    if (item.owner == material) items.push_back(item);
  auto& entry = (*entries_)[material];
  if (items.empty()) return entry.image;
  const auto rasterize = DrawingThumbnails::installed_rasterizer();
  const auto board = std::ranges::find(source->artboards, items.front().artboard_owner, &core::EvaluatedArtboard::id);
  if (!rasterize || board == source->artboards.end() || !owner_ || entry.request || same_items(entry.items, items))
    return entry.image;
  core::Rect frame;
  for (const auto& item : items) frame = core::united(frame, item.transformed_bounds);
  if (frame.empty()) return entry.image;
  const int width = std::clamp(int(std::lround(height * frame.width / frame.height)), 8, 4 * height);
  entry.items = items;
  entry.request = ++requests_;
  const auto request = entry.request;
  const std::weak_ptr<Entries> entries = entries_;
  QPointer<QObject> owner = owner_;
  auto paper = *board;
  QThreadPool::globalInstance()->start([rasterize, paper, frame, width, height, owner, entries, material, request,
                                        items = std::move(items), updated = updated]() mutable {
    auto image = to_image(rasterize(paper, frame, std::move(items), width, height), width, height);
    QObject* target = owner.data();
    if (!target) return;
    QMetaObject::invokeMethod(target, [entries, material, request, image = std::move(image), updated] {
      const auto alive = entries.lock();
      if (!alive) return;
      const auto found = alive->find(material);
      if (found == alive->end() || found->second.request != request) return;
      found->second.image = image;
      found->second.request = 0;
      if (updated) updated();
    }, Qt::QueuedConnection);
  });
  return entry.image;
}

}  // namespace vecto::ui::windows
