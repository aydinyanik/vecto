#pragma once
#include "edit_gesture.hpp"
#include "vecto/core/fx_baker.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace vecto::ui::windows {
class MixedStateCheckBox;
// FX Baker settings (docs/features/fx-baker.md): storage Format, frame Range and
// Auto Re-bake (persisted, not animated), the Bake / Re-bake Stale / Clear Bake /
// Cancel commands, and the read-only state, progress and disk size.
class FxBakerEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  FxBakerEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~FxBakerEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target { core::EffectSelection selection; core::FxBakerSettings settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  void apply(const core::FxBakerPatch&);
  void finish(const core::ActionResult&);
  void refresh();
  void refresh_status();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  QComboBox* format_{};
  QComboBox* range_{};
  MixedStateCheckBox* auto_rebake_{};
  QPushButton *bake_{}, *rebake_{}, *clear_{}, *cancel_{}, *show_folder_{};
  QProgressBar* progress_{};
  QLabel* status_{};
  QTimer* poll_{};
  std::uint64_t shown_generation_{}, shown_revision_{};
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
};
} // namespace vecto::ui::windows
