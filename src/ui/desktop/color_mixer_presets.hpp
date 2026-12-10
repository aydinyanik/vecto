#pragma once
// The Color Mixer's Presets and Cel Shading menus (docs/features/color-mixer.md):
// each preset shows a thumbnail of what choosing it loads beside its name, so
// presets compare at a glance. Thumbnails render once on a worker thread.
#include <QtGui/QImage>

#include <atomic>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <vector>

class QMenu;

namespace vecto_desktop {

class ColorMixerPresetThumbnails final {
 public:
  ColorMixerPresetThumbnails() = default;
  ColorMixerPresetThumbnails(const ColorMixerPresetThumbnails&) = delete;
  ColorMixerPresetThumbnails& operator=(const ColorMixerPresetThumbnails&) = delete;
  ~ColorMixerPresetThumbnails();

  // Starts rendering every built-in preset; later calls do nothing.
  void start();
  // The thumbnail of the preset at `index` in menu order, null while it renders:
  // its generated paint, or with `cel_rows` its Cel Shading rows at that grid height.
  [[nodiscard]] QImage image(std::size_t index, int cel_rows = 0) const;

 private:
  mutable std::mutex mutex_;
  std::vector<QImage> paint_, cel3_, cel4_;
  std::atomic_bool cancel_{};
  std::future<void> work_;
};

// Adds one row per built-in preset to `menu`; the `current` preset's name is bold.
// With `cel_rows` the rows show Cel Shading thumbnails at that grid height.
void add_color_mixer_presets(QMenu& menu, const ColorMixerPresetThumbnails& thumbnails, const std::string& current,
                             std::function<void(const std::string&)> choose, int cel_rows = 0);

}  // namespace vecto_desktop
