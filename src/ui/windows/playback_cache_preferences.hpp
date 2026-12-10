#pragma once
#include "vecto/core/playback_cache.hpp"
#include <QtCore/QString>

namespace vecto::ui::windows {
core::PlaybackCachePreferences default_playback_cache_preferences();
void initialize_playback_cache_preferences();
QString save_playback_cache_preferences(const core::PlaybackCachePreferences&);
void set_playback_cache_mode(core::PlaybackCacheMode);
void set_playback_cache_high_quality(bool);
void set_playback_cache_resolution(core::PlaybackCacheResolution);
void set_playback_cache_fill_during_playback(bool);
QString playback_cache_status(const core::PlaybackFrameKey&);
}
