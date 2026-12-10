#pragma once
// The window services a desktop panel controller uses. VectoWindow implements
// DesktopShell; controllers include this header instead of desktop_window.hpp.
#include <QtCore/QString>

class QJsonObject;
namespace vecto::core { class Editor; struct EditorServices; }
namespace vecto::application { struct WorkspaceState; }
namespace vecto::ui::windows { class ProductCanvas; }

namespace vecto_desktop {

// A panel sync's modes. Previews keep the shell structure and update sampled
// values in place; the panels' change cursors decide what else is rebuilt.
struct PanelSync final {
  QJsonObject* section_timings{};  // Wall-time attribution for the desktop stress fixture.
  bool position_tangent_preview{};
  bool value_preview{};
  bool viewport_selection{};  // Follow Selection owns reveal/framing for canvas-origin changes.
};

class DesktopShell {
 public:
  [[nodiscard]] virtual vecto::core::EditorServices& editor() noexcept = 0;
  [[nodiscard]] virtual vecto::ui::windows::ProductCanvas& canvas() noexcept = 0;
  // Shows a message in the status bar.
  virtual void show_status(const QString& message) = 0;
  // Shows a refused or failed action in the status bar's warning tone.
  virtual void show_warning(const QString& message) = 0;
  // Shows a renderer failure (the canvas stopped presenting), highlighted until a canvas message
  // replaces it. Refused or failed edits use show_warning, never this.
  virtual void renderer_error(const QString& error) = 0;
  // Brings the panels up to date with the editor changes since they last synced.
  virtual void sync_panels(PanelSync sync) = 0;
  // The panel layout; apply_layout places every panel from it.
  [[nodiscard]] virtual vecto::application::WorkspaceState& workspace() noexcept = 0;
  virtual void apply_layout() = 0;
  virtual void persist_layout() = 0;
  // True while the window syncs its panels; field changes then come from the sync, not the user.
  [[nodiscard]] virtual bool syncing() const noexcept = 0;
  // Automated sessions never prompt on close or persist the layout.
  [[nodiscard]] virtual bool automated_session() const noexcept = 0;

 protected:
  ~DesktopShell() = default;
};

}  // namespace vecto_desktop
