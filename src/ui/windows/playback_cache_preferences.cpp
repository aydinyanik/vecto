#include "playback_cache_preferences.hpp"
#include "application_settings.hpp"
#include <QtCore/QDir>
#include <QtCore/QSettings>
#include <QtCore/QStandardPaths>
#include <algorithm>
#include <mutex>

namespace vecto::ui::windows {
core::PlaybackCachePreferences default_playback_cache_preferences() {
  core::PlaybackCachePreferences result;
  result.locations.push_back({QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation))
      .filePath(QStringLiteral("Vecto")).toStdString(), 16ULL << 30});
  return result;
}
void initialize_playback_cache_preferences() {
  static std::once_flag once;
  std::call_once(once, [] {
    auto preferences = default_playback_cache_preferences();
    auto settings = application_settings();
    settings.beginGroup(QStringLiteral("playbackCache"));
    preferences.mode = static_cast<core::PlaybackCacheMode>(std::clamp(settings.value("mode", 1).toInt(), 0, 2));
    preferences.ram_limit = settings.value("ramBytes", qulonglong(0)).toULongLong();
    preferences.gpu_limit = settings.value("gpuBytes", qulonglong(0)).toULongLong();
    preferences.disk_enabled = settings.value("diskEnabled", true).toBool();
    preferences.high_quality = settings.value("highQuality", true).toBool();
    preferences.resolution = static_cast<core::PlaybackCacheResolution>(std::clamp(settings.value("resolution", 0).toInt(), 0, 1));
    preferences.fill_during_playback = settings.value("fillDuringPlayback", true).toBool();
    if (settings.contains("locations/size")) {
      preferences.locations.clear();
      const auto count = settings.beginReadArray("locations");
      for (int i = 0; i < std::min(count, 32); ++i) {
        settings.setArrayIndex(i);
        preferences.locations.push_back({settings.value("path").toString().toStdString(),
            settings.value("quotaBytes", qulonglong(16ULL << 30)).toULongLong()});
      }
      settings.endArray();
    }
    auto& cache = core::PlaybackCache::instance();
    cache.set_mode(preferences.mode); cache.set_high_quality(preferences.high_quality); cache.set_resolution(preferences.resolution);
    cache.set_fill_during_playback(preferences.fill_during_playback);
    cache.enqueue([preferences] {
      auto& store = core::PlaybackCache::instance();
      (void)store.configure(preferences, false);
    }, true);
  });
}
QString save_playback_cache_preferences(const core::PlaybackCachePreferences& preferences) {
  auto settings = application_settings();
  settings.beginGroup(QStringLiteral("playbackCache"));
  settings.setValue("mode", unsigned(preferences.mode));
  settings.setValue("ramBytes", qulonglong(preferences.ram_limit));
  settings.setValue("gpuBytes", qulonglong(preferences.gpu_limit));
  settings.setValue("diskEnabled", preferences.disk_enabled);
  settings.setValue("highQuality", preferences.high_quality);
  settings.setValue("resolution", unsigned(preferences.resolution));
  settings.setValue("fillDuringPlayback", preferences.fill_during_playback);
  settings.beginWriteArray("locations", static_cast<int>(preferences.locations.size()));
  for (std::size_t i = 0; i < preferences.locations.size(); ++i) {
    settings.setArrayIndex(static_cast<int>(i));
    settings.setValue("path", QString::fromStdString(preferences.locations[i].path));
    settings.setValue("quotaBytes", qulonglong(preferences.locations[i].quota));
  }
  settings.endArray(); settings.endGroup(); settings.sync();
  return settings.status() == QSettings::NoError ? QString{} : QStringLiteral("Could not save Memory & Cache preferences.");
}
void set_playback_cache_mode(core::PlaybackCacheMode mode) {
  initialize_playback_cache_preferences();
  auto& cache = core::PlaybackCache::instance(); cache.set_mode(mode);
  // Mode changes are tiny native settings writes; no cache-directory I/O runs here.
  auto settings = application_settings();
  settings.setValue(QStringLiteral("playbackCache/mode"), unsigned(mode));
}
void set_playback_cache_high_quality(bool enabled) {
  initialize_playback_cache_preferences();
  core::PlaybackCache::instance().set_high_quality(enabled);
  auto settings = application_settings();
  settings.setValue(QStringLiteral("playbackCache/highQuality"), enabled);
}
void set_playback_cache_resolution(core::PlaybackCacheResolution resolution) {
  initialize_playback_cache_preferences();
  core::PlaybackCache::instance().set_resolution(resolution);
  auto settings = application_settings();
  settings.setValue(QStringLiteral("playbackCache/resolution"), unsigned(resolution));
}
void set_playback_cache_fill_during_playback(bool enabled) {
  initialize_playback_cache_preferences();
  core::PlaybackCache::instance().set_fill_during_playback(enabled);
  auto settings = application_settings();
  settings.setValue(QStringLiteral("playbackCache/fillDuringPlayback"), enabled);
}
QString playback_cache_status(const core::PlaybackFrameKey& context) {
  auto& cache = core::PlaybackCache::instance();
  if (cache.preferences().mode == core::PlaybackCacheMode::off) return QStringLiteral("Playback cache off");
  if (const auto session = context.session.lock()) {
    if (session->building) return QStringLiteral("Building playback cache: %1 / %2 evaluated frames")
        .arg(qulonglong(session->completed)).arg(qulonglong(session->requested));
    if (session->rendering) return QStringLiteral("Building playback cache: finishing effects / full-frame images (%1 rendered)")
        .arg(qulonglong(session->rendered));
    if (session->budget_limited) return QStringLiteral("Playback cache partial — memory budget reached");
    if (session->idle_suspended) return session->requested ?
        QStringLiteral("Caching cancelled; completed frames remain. Navigate or Cache Playback Range to resume.") :
        QStringLiteral("Playback cache cleared. Navigate or Cache Playback Range to resume.");
  }
  for (const auto& location : cache.locations())
    if (!location.error.empty()) return QStringLiteral("Playback cache: storage unavailable — memory fallback");
  return cache.preferences().fill_during_playback ?
      QStringLiteral("Playback cache idle; uncached frames fill ahead while paused or playing. Gaps render on demand.") :
      QStringLiteral("Playback cache idle; uncached frames fill ahead while paused. Gaps render on demand.");
}
}
