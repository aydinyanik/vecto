#pragma once
// The application menu bar: File, Edit, Select, Create (with the creation actions,
// FX, Physics and Tags), Render, View and Help. The window supplies its document,
// history and clipboard commands; the menus hold the actions other code enables.
#include "desktop_shell.hpp"

#include <QtCore/QObject>
#include <QtCore/QStringList>

#include <cstdint>
#include <functional>
#include <optional>

class QAction;
class QMenu;
class QWidget;
namespace vecto::core { enum class CreationMode : std::uint8_t; }
namespace vecto::ui::windows {
class ProofPreviewController;
class SwatchesPanel;
class WorkspaceDocks;
}

namespace vecto_desktop {

class AttributesPanel;
class CreationActions;
class HeaderBar;
class ObjectManagerPanel;
class SnapControl;
class TimelineDock;
class ToolRail;

class ApplicationMenus final : public QObject {
 public:
  struct Panels final {
    HeaderBar& header;
    CreationActions& creation;
    SnapControl& snap;
    ToolRail& tool_rail;
    ObjectManagerPanel& object_manager;
    AttributesPanel& attributes;
    vecto::ui::windows::SwatchesPanel& swatches;
    vecto::ui::windows::WorkspaceDocks& docks;
    TimelineDock& timeline;
  };
  struct Commands final {
    std::function<void()> request_new, open, paste, delete_selection;
    std::function<void(bool save_as)> save;
    std::function<void(bool redo)> navigate_history;
    std::function<void(QMenu&)> populate_recent_documents;
    // True while a text field or an input method composition owns the keyboard.
    std::function<bool()> typing;
    // Objects › Rig › Add IK (two selected Bones, else canvas pick mode).
    std::function<void()> add_ik_chain;
    // Objects › Rig › Bake Transforms… (constraints included).
    std::function<void()> bake_constraints;
    // File › Place and drops: linked images/video, or SVG artwork as native objects.
    std::function<void(const QStringList& paths, vecto::core::CreationMode)> place;
  };

  ApplicationMenus(DesktopShell& shell, QWidget& window, Commands commands);

  // Fills the menu bar once the canvas and every panel exist.
  void create(Panels window_panels);

  [[nodiscard]] QAction* undo_action() const noexcept { return undo_action_; }
  [[nodiscard]] QAction* redo_action() const noexcept { return redo_action_; }
  [[nodiscard]] QAction* delete_action() const noexcept { return delete_action_; }
  [[nodiscard]] QAction* convert_action() const noexcept { return convert_action_; }
  [[nodiscard]] QAction* convert_glyphs_action() const noexcept { return convert_glyphs_action_; }
  [[nodiscard]] QAction* merge_curves_action() const noexcept { return merge_curves_action_; }
  [[nodiscard]] QAction* rasterize_action() const noexcept { return rasterize_action_; }
  [[nodiscard]] QAction* rasterize_copy_action() const noexcept { return rasterize_copy_action_; }
  [[nodiscard]] QAction* apply_scale_action() const noexcept { return apply_scale_action_; }
  [[nodiscard]] QAction* animation_mode_action() const noexcept { return animation_mode_action_; }
  [[nodiscard]] QAction* full_height_action() const noexcept { return full_height_action_; }
  // The Create menu's Physics submenu (null without physics); the context menus show it too.
  [[nodiscard]] QMenu* physics_menu() const noexcept { return physics_menu_; }
  [[nodiscard]] QMenu* constraints_menu() const noexcept { return constraints_menu_; }
  [[nodiscard]] vecto::ui::windows::ProofPreviewController* proof_preview() const noexcept { return proof_preview_; }

 private:
  QAction* add_placeholder_action(QMenu& menu, QString text, QString object_name);
  [[nodiscard]] vecto::ui::windows::ProductCanvas& canvas() const { return shell_.canvas(); }
  [[nodiscard]] vecto::application::WorkspaceState& workspace() const { return shell_.workspace(); }
  void sync_panels() { shell_.sync_panels({}); }
  void show_status(const QString& message) { shell_.show_status(message); }
  void apply_layout() { shell_.apply_layout(); }
  void persist_layout() { shell_.persist_layout(); }

  DesktopShell& shell_;
  QWidget& window_;
  vecto::core::EditorServices& editor_;
  std::optional<Panels> panels_;
  Commands commands_;
  QAction *undo_action_{}, *redo_action_{}, *delete_action_{}, *convert_action_{},
      *convert_glyphs_action_{}, *merge_curves_action_{},
      *rasterize_action_{}, *rasterize_copy_action_{}, *apply_scale_action_{}, *animation_mode_action_{}, *full_height_action_{};
  QMenu* physics_menu_{};
  QMenu* constraints_menu_{};
  vecto::ui::windows::ProofPreviewController* proof_preview_{};
};

}  // namespace vecto_desktop
