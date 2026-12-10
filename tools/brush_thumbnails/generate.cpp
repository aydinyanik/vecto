// Renders the built-in brush thumbnails into the pack Vecto ships as a resource,
// so no launch renders them (see src/ui/windows/brush_thumbnail_store.hpp).
#include "ui/windows/brush_preview.hpp"
#include "ui/windows/brush_thumbnail_store.hpp"
#include "vecto/core/brush_library.hpp"
#include <QtCore/QBuffer>
#include <QtCore/QSaveFile>
#include <QtGui/QImageWriter>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

namespace windows = vecto::ui::windows;
namespace core = vecto::core;

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: vecto-brush-thumbnails <output.pack>\n");
    return 2;
  }
  core::AppearanceEntry plain;
  plain.kind = core::AppearanceEntryKind::stroke;
  std::vector<core::AppearanceEntry> strokes{plain};
  for (const auto& preset : core::builtin_brush_presets()) strokes.push_back(preset.stroke);
  struct Variant { windows::BrushThumbnailSize size; qreal dpr; std::size_t stroke; QString name; QByteArray png; };
  std::vector<Variant> variants;
  for (const auto size : {windows::BrushThumbnailSize::panel, windows::BrushThumbnailSize::selector})
    for (const qreal dpr : {1.0, 2.0})
      for (std::size_t stroke = 0; stroke < strokes.size(); ++stroke) variants.push_back({size, dpr, stroke, {}, {}});
  std::atomic<std::size_t> next{};
  std::atomic<bool> failed{};
  const auto render = [&] {
    for (std::size_t i = next++; i < variants.size(); i = next++) {
      auto& variant = variants[i];
      const auto key = windows::brush_thumbnail_key(strokes[variant.stroke]);
      const auto image = windows::brush_thumbnail_image(strokes[variant.stroke],
          windows::brush_thumbnail_logical_size(variant.size), variant.dpr);
      QBuffer buffer(&variant.png);
      const char* error = key.isEmpty() ? "content key" : image.isNull() ? "render" :
          !buffer.open(QIODevice::WriteOnly) || !QImageWriter(&buffer, "png").write(image) ? "PNG encoding" : nullptr;
      if (error) {
        std::fprintf(stderr, "vecto-brush-thumbnails: %s failed for built-in stroke %zu\n", error, variant.stroke);
        failed = true;
        continue;
      }
      variant.name = windows::brush_thumbnail_file_name(key, variant.size, variant.dpr);
    }
  };
  {
    std::vector<std::jthread> workers;
    for (unsigned t = 1; t < std::max(1U, std::thread::hardware_concurrency()); ++t) workers.emplace_back(render);
    render();
  }
  if (failed) {
    std::fprintf(stderr, "vecto-brush-thumbnails: a built-in thumbnail failed to render\n");
    return 1;
  }
  QByteArray pack("VBT1");
  const auto append_size = [&pack](quint32 value) {
    for (const int shift : {24, 16, 8, 0}) pack.append(char((value >> shift) & 0xff));
  };
  for (const auto& variant : variants) {
    const auto name = variant.name.toUtf8();
    append_size(quint32(name.size())); pack.append(name);
    append_size(quint32(variant.png.size())); pack.append(variant.png);
  }
  QSaveFile file(QString::fromLocal8Bit(argv[1]));
  if (!file.open(QIODevice::WriteOnly) || file.write(pack) != pack.size() || !file.commit()) {
    std::fprintf(stderr, "vecto-brush-thumbnails: unable to write %s\n", argv[1]);
    return 1;
  }
  return 0;
}
