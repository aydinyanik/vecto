#pragma once
// GAME-041: the Game Preview tab of the Export Game Character window (approved mock-up
// GAME-041-game-preview.html). The character is drawn by the runtime core from the data Export would
// write (in memory; nothing is saved), with a drift heat where it differs from Vecto's evaluation, or
// Vecto's own picture of the same frame (Show). The preview exports once per unchanged document
// without fitting corrections; Fit Corrections runs the fit as the window's one export job, whose
// result the window keeps. Action, frame, Mode, Drift and Show are view state: never saved or keyed.
#include "vecto/application/game_character_export.hpp"
#include "vecto/application/game_character_preview.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTimer;
class QToolButton;
namespace vecto::core {
struct EditorServices;
}
namespace vecto::renderer {
class GameCharacterAtlasImages;
}

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}

namespace vecto::ui::windows {

class GameCharacterPreviewCanvas;
class MixedStateCheckBox;

class GameCharacterPreviewPage final : public QWidget {
 public:
  GameCharacterPreviewPage(core::EditorServices& editor, QWidget* parent);
  ~GameCharacterPreviewPage() override;

  // The window's checked character (its plan, root and the rows left out); empty root: none.
  void set_target(const application::GameCharacterPlan& plan, const core::Uuid& root, std::set<std::string> excluded);
  // The window's export job (a fit, or an export) finished for this document: its preview, with the
  // corrections fitted. Replaces the preview's own one while the document stays unchanged.
  void set_fitted(std::uint64_t revision, const core::Uuid& root, const std::set<std::string>& excluded,
                  std::shared_ptr<application::GameCharacterPreview> preview);
  // While the window's fit job runs: its state line ("Fitting corrections: Upper Arm, joint 4 of 11 …").
  void set_running(bool running, const QString& state = {});
  // The Fit Corrections button: the window starts its fit job.
  std::function<void()> fit_requested;

 protected:
  void showEvent(QShowEvent* event) override;
  void changeEvent(QEvent* event) override;

 private:
  struct Key final {
    std::uint64_t revision{};
    core::Uuid root;
    std::set<std::string> excluded;
    std::optional<core::Uuid> skin;  // PREVIEW-POLISH: the Skin picked in the preview; none: Active Skin
    friend bool operator==(const Key&, const Key&) = default;
  };
  [[nodiscard]] Key current_key() const;
  void ensure_preview();
  void receive(Key key, std::shared_ptr<application::GameCharacterPreview> preview, QString failure, bool fitted);
  void fill_actions();
  void update_controls();
  void show_frame();
  void set_empty(const QString& text, bool fit_button);
  void toggle_play();
  void stop_play();
  void advance_play();
  [[nodiscard]] application::GameCharacterPreviewMode chosen_mode() const;
  [[nodiscard]] std::optional<std::size_t> chosen_action() const;
  // GAME-042: Blend To and Mix (approved mock-up GAME-042-blend-preview.html).
  [[nodiscard]] std::optional<application::GameCharacterPreviewBlend> chosen_blend() const;
  [[nodiscard]] QString transition_text(const application::GameCharacterPreviewBlend&) const;
  void fill_blend_to();
  void request_crossfade();
  void start_crossfade();
  // PREVIEW-POLISH: the view fits every frame shown (the Action, or the whole blend); the Skin list.
  [[nodiscard]] core::Rect shown_bounds();
  void fit_view(bool always);
  void fill_skins();
  void watch_active_skin();
  void apply_skin(application::GameCharacterSnapshot& snapshot) const;

  core::EditorServices& editor_;
  application::GameCharacterPlan plan_;
  core::Uuid root_;
  std::set<std::string> excluded_;
  std::optional<Key> key_;  // what preview_ shows
  std::optional<Key> pending_;  // what the preview's own export is preparing
  std::shared_ptr<application::GameCharacterPreview> preview_;
  std::shared_ptr<const renderer::GameCharacterAtlasImages> atlas_;
  bool fitted_{};
  bool running_{};
  QString failure_;

  QComboBox* action_{};
  QStackedWidget* stack_{};
  GameCharacterPreviewCanvas* canvas_{};
  QLabel* empty_text_{};
  QPushButton* fit_{};
  QWidget* bar_{};
  QToolButton* play_{};
  ScrubbableDoubleSpinBox* frame_{};
  QComboBox* mode_{};
  MixedStateCheckBox* drift_{};
  QComboBox* show_{};
  QWidget* state_row_{};
  QLabel* drift_line_{};
  QWidget* legend_{};
  QLabel* legend_limit_{};
  QTimer* play_timer_{};
  std::jthread worker_;
  // GAME-042: Vecto's crossfade of the chosen blend, prepared on its own worker.
  QComboBox* blend_to_{};
  QWidget* mix_field_{};
  ScrubbableDoubleSpinBox* mix_{};
  QTimer* crossfade_timer_{};
  std::optional<application::GameCharacterPreviewBlend> crossfade_pending_;
  std::jthread crossfade_worker_;
  // PREVIEW-POLISH: the Skin shown (preview only), and the document's Active Skin and Skins last seen.
  QWidget* skin_field_{};
  QComboBox* skin_{};
  std::optional<core::Uuid> skin_override_;
  core::Uuid seen_active_skin_;
  std::vector<std::pair<core::Uuid, std::string>> seen_skins_;
  QTimer* skin_watch_{};
};

}  // namespace vecto::ui::windows
