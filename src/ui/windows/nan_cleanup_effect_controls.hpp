#pragma once
#include "component_animation_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/nan_cleanup_effect.hpp"
#include <atomic>
#include <cstddef>
#include <optional>
#include <thread>

class QLabel;
class QPushButton;
class QTimer;

namespace vecto::ui::windows {
class MixedStateCheckBox;

// NaN Cleanup: how defects are repaired, the view-only Highlight, and what the decoder
// found in the owner's frames, with Scan Frames to check a whole image sequence.
class NanCleanupEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  NanCleanupEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~NanCleanupEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  struct Target {
    core::EffectSelection selection;
    core::NanCleanupSettings settings;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  // The image object the first selected NaN Cleanup is on.
  std::optional<core::Uuid> owner() const;
  void apply(const core::NanCleanupPatch&);
  bool begin();
  void preview_color(core::Color, bool rgb_only = false);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh_status();
  void refresh();
  void start_scan();
  void stop_scan();

  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  CompactAppearanceColorControl* color_{};
  MixedStateCheckBox* highlight_{};
  QLabel* status_{};
  QPushButton* scan_{};
  QTimer* scan_timer_{};
  application::ColorExposureSession picker_sample_;
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  // Scan Frames runs on its own thread; the timer shows its progress.
  std::jthread scan_thread_;
  std::atomic<std::size_t> scan_done_{}, scan_total_{};
  std::atomic<bool> scan_running_{}, scan_failed_{};
};
} // namespace vecto::ui::windows
