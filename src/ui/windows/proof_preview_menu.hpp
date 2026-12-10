#pragma once
// ICC-004 printer soft proof in View > Color Preview. The saved proof setup
// (printer profile resource, intent, paper/ink simulation) is document view
// configuration edited through the Editor (undoable, persisted). Proof Colors,
// Gamut Warning and the warning color are per-window view state. The proof LUT is
// compiled off the UI thread and presented before the monitor display transform;
// source colors, evaluation and exports never change.
#include "vecto/color/proof_transform.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/proof_setup.hpp"
#include "vecto/core/action_result.hpp"

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtGui/QColor>

#include <cstdint>
#include <functional>

class QMenu;
class QWidget;

namespace vecto::ui::windows {

class ProofPreviewController final : public QObject {
 public:
  struct State final {
    color::ProofPresentation presentation;  // What the canvas presents (null LUT: off).
    std::shared_ptr<const color::ProofLut> lut;  // Compiled proof, independent of the toggles.
    bool resolved{};  // A proof profile is chosen and compiled.
    QString summary;  // Menu line, e.g. "Proof: <profile>".
    QString detail;   // Tooltip: identity, intent, simulation, error or unresolved reason.
  };
  // apply presents the proof on the canvas; false means the presenter refused it.
  using Apply = std::function<bool(const color::ProofPresentation&)>;

  ProofPreviewController(core::EditorServices& editor, Apply apply, QObject* parent = nullptr);
  // Re-reads the document's proof setup (edit, undo/redo, open); cheap when unchanged.
  void sync();
  // Undoable proof-setup edit through the Editor, then sync.
  core::ActionResult edit(core::ProofSetup setup);
  void set_proof_colors(bool enabled);
  void set_gamut_warning(bool enabled);
  void set_warning_color(QColor srgb);
  [[nodiscard]] bool proof_colors() const noexcept { return proof_colors_; }
  [[nodiscard]] bool gamut_warning() const noexcept { return gamut_warning_; }
  [[nodiscard]] QColor warning_color() const noexcept { return warning_color_; }
  [[nodiscard]] const State& state() const noexcept { return state_; }
  // Invoked after each published state change (menus, tests).
  std::function<void()> changed;

 private:
  void publish(State state);
  void present();

  core::EditorServices& editor_;
  Apply apply_;
  bool synced_{};
  core::ProofSetup setup_;
  std::uint64_t generation_{};
  bool proof_colors_{}, gamut_warning_{};
  QColor warning_color_{128, 128, 128};
  State state_;
};

// Reads a chosen ICC file into a document resource for the proof setup; throws with
// the reason when it is not a supported printer/paper proof profile.
[[nodiscard]] core::IccProfileRef proof_icc_resource(const QString& path);

// View > Color Preview entries: Proof Colors and Gamut Warning toggles, a Proof
// Setup submenu (printer profile, intent, paper/ink simulation, warning color) and
// a disabled line naming the active proof. edited runs after a proof-setup edit.
ProofPreviewController* install_proof_preview_menu(QMenu& menu, QWidget& view, core::EditorServices& editor,
                                                   ProofPreviewController::Apply apply,
                                                   std::function<void()> edited);

}  // namespace vecto::ui::windows
