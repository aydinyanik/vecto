#pragma once
#include "vecto/core/lens_flare_presets.hpp"

#include <QtGui/QImage>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QCache>
#include <QtCore/QSet>
#include <QtCore/QSize>
#include <QtCore/QThreadPool>

class QWidget;

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
// The Lens Flare preset library (LF-3): the built-in presets (read-only) and the
// user's presets ("My Presets"), with per-user favourites. The user library and the
// favourites persist in the application settings, like the brush and Neighborhood
// preset libraries; every edit persists at once and notifies the open galleries.
// Edits return an empty string or the reason they were refused.
class LensFlarePresetStore final {
 public:
  static LensFlarePresetStore& shared();
  // Built-in presets first, then the user's, in gallery order.
  [[nodiscard]] std::vector<const core::LensFlarePreset*> presets() const;
  [[nodiscard]] const std::vector<core::LensFlarePreset>& user() const noexcept { return user_; }
  [[nodiscard]] const core::LensFlarePreset* find(std::string_view id) const;
  // The first preset the settings still show (by values), or none.
  [[nodiscard]] const core::LensFlarePreset* matching(const core::LensFlareSettings&) const;
  [[nodiscard]] bool favorite(std::string_view id) const;
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

  QString set_favorite(std::string_view id, bool favorite);
  // A new user preset from `preset` (its ID is assigned); `created` receives it.
  QString save(core::LensFlarePreset preset, bool favorite, std::string* created = nullptr);
  QString rename(std::string_view id, std::string name);
  QString remove(std::string_view id);
  // A user copy of any preset ("<name> Copy"), so built-in presets can be edited.
  QString duplicate(std::string_view id, std::string* created = nullptr);
  // Adds every preset of a preset file to the user library (new IDs when they exist).
  QString import_file(const QString& path, std::vector<std::string>* created = nullptr);
  // Writes the named presets (built-in or user) as one preset file.
  QString export_file(const std::vector<std::string>& ids, const QString& path) const;

  // `changed` runs after every edit while `receiver` lives.
  void subscribe(QObject* receiver, std::function<void()> changed);

 private:
  LensFlarePresetStore();
  QString persist();
  void notify();
  [[nodiscard]] core::LensFlarePreset* find_user(std::string_view id);
  std::vector<core::LensFlarePreset> user_;
  QStringList favorites_;
  std::uint64_t revision_{1};
  std::vector<std::pair<QPointer<QObject>, std::function<void()>>> listeners_;
};

// Bounded preset thumbnails: the production flare shader on the shared GPU preview
// device, rendered one at a time off the UI thread and kept in a byte-bounded cache
// keyed by the preset's content. Presets are artwork: the plate never follows the
// interface theme.
class LensFlarePresetThumbnails final : public QObject {
 public:
  static LensFlarePresetThumbnails& shared();
  ~LensFlarePresetThumbnails() override;
  using Ready = std::function<void(const QImage&)>;
  // The cached thumbnail, or a null image while `ready` waits for the render (on the
  // UI thread, while `receiver` lives).
  QImage request(const core::LensFlarePreset& preset, QSize pixels, QObject* receiver, Ready ready);
  static constexpr int kByteLimit = 16 * 1024 * 1024;

 private:
  explicit LensFlarePresetThumbnails(QObject* parent);
  QThreadPool pool_;
  QCache<QString, QImage> images_{kByteLimit};
  QSet<QString> pending_;
};

// Save as Preset… (inspector and Lens Designer): name, category, tags and favourite
// for the look of `settings`; the new preset joins "My Presets". Returns its ID, or an
// empty string when cancelled or refused (`failed` reports a refusal).
std::string save_lens_flare_preset(QWidget* parent, const core::LensFlareSettings& settings,
                                   const std::function<void(QString)>& failed);
} // namespace vecto::ui::windows
