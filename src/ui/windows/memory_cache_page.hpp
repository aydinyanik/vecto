#pragma once
#include "playback_cache_preferences.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QTimer;
namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
class MemoryCachePage final : public QWidget {
 public:
  explicit MemoryCachePage(QWidget* parent = nullptr, std::function<std::uint64_t()> current_document = {});
  std::function<void()> changed;
  [[nodiscard]] bool dirty() const;
  void apply(std::function<void(QString)> finished);
 protected:
  void showEvent(QShowEvent*) override;
 private:
  struct Apply;
  core::PlaybackCachePreferences draft() const;
  void load(core::PlaybackCachePreferences);
  void refresh();
  void selected_location();
  void rebuild_locations(int selected = 0);
  QComboBox* mode_{};
  QCheckBox *ram_auto_{}, *gpu_auto_{}, *disk_{};
  ui::ScrubbableDoubleSpinBox *ram_{}, *gpu_{}, *quota_{};
  QLabel *usage_{}, *location_usage_{}, *bake_usage_{}, *message_{};
  QListWidget* locations_{};
  QTimer* timer_{};
  core::PlaybackCachePreferences applied_;
  std::vector<core::PlaybackDiskLocation> roots_;
  std::shared_ptr<Apply> applying_;
  std::function<void(QString)> finished_;
  bool loading_{};
};
}
