#pragma once
// The window header: wordmark, application menu bar, document title, command
// search field and the window controls (WindowHeader), plus the hidden file and
// history buttons that keep their shortcuts and accessible actions.
#include <QtCore/QObject>
#include <QtCore/QRect>

#include <functional>

class QLabel;
class QMenuBar;
class QPushButton;
class QTabBar;
namespace vecto::core { class Editor; struct EditorServices; }
namespace vecto::ui::windows {
class CommandSearchField;
class VectoWordmark;
class WindowHeader;
}

namespace vecto_desktop {

class HeaderBar final : public QObject {
 public:
  // The header is a rounded shell surface: the same 4 px gutter as its sides
  // separates it from the window's top edge.
  static constexpr int top_gutter = 4;
  static constexpr int height = 36;

  struct Commands final {
    std::function<void()> request_new, open, save, undo, redo;
  };
  HeaderBar(QWidget& window, Commands commands);

  // The document name, editing profile and dirty marker.
  void sync_title(const QString& document_name, const vecto::core::EditorServices& editor);
  void set_history_available(bool can_undo, bool can_redo);
  // Places the header across the window; the title hides when the menu bar or search would overlap it.
  void apply_layout(int window_width, const QRect& title, const QRect& search);

  [[nodiscard]] vecto::ui::windows::WindowHeader* frame() const noexcept { return header_; }
  [[nodiscard]] vecto::ui::windows::VectoWordmark* wordmark() const noexcept { return wordmark_; }
  [[nodiscard]] QMenuBar* menu_bar() const noexcept { return menu_bar_; }
  [[nodiscard]] QLabel* title() const noexcept { return title_; }
  [[nodiscard]] QTabBar* project_tabs() const noexcept { return project_tabs_; }
  [[nodiscard]] vecto::ui::windows::CommandSearchField* search() const noexcept { return search_; }
  [[nodiscard]] QPushButton* new_button() const noexcept { return new_; }
  [[nodiscard]] QPushButton* open_button() const noexcept { return open_; }
  [[nodiscard]] QPushButton* save_button() const noexcept { return save_; }
  [[nodiscard]] QPushButton* undo_button() const noexcept { return undo_; }
  [[nodiscard]] QPushButton* redo_button() const noexcept { return redo_; }

 private:
  vecto::ui::windows::WindowHeader* header_{};
  vecto::ui::windows::VectoWordmark* wordmark_{};
  QMenuBar* menu_bar_{};
  QLabel* title_{};
  QTabBar* project_tabs_{};
  vecto::ui::windows::CommandSearchField* search_{};
  QPushButton *new_{}, *open_{}, *save_{}, *undo_{}, *redo_{};
};

}  // namespace vecto_desktop
