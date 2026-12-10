#pragma once

#include <QtCore/QDateTime>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

class QTabBar;
class QWidget;
namespace vecto::core { class EditorCore; struct DocumentSession; }
namespace vecto::ui::windows { class ProductCanvas; }
namespace vecto_desktop {

// Window-owned project navigation. Save and refresh stay with the desktop shell.
class ProjectController final : public QObject {
 public:
  ProjectController(QWidget& window, vecto::core::EditorCore& editor,
      vecto::ui::windows::ProductCanvas& canvas, QTabBar& tabs, QString& path,
      std::function<bool()> save, std::function<void()> refreshed);
  ~ProjectController() override;
  bool create();
  bool activate(int index);
  bool close(int index, bool confirm = true);
  bool confirm_close_all();
  bool activate_file(const QString& file);
  // After a successful open, discard the previous untouched new document.
  void finish_open(int previous);
  void sync();
  [[nodiscard]] int active() const;
  struct Project {
    std::uint64_t id{};  // stable while the project stays open
    QString path;        // empty while unsaved
    QString name;        // file name, or the Untitled name
    QDateTime started;
    const vecto::core::DocumentSession* session{};
    bool dirty{};
  };
  // Every open project in tab order; valid until a project opens, closes or switches.
  [[nodiscard]] std::vector<Project> projects() const;
 private:
  bool prepare();
  struct State;
  std::unique_ptr<State> state_;
};
}  // namespace vecto_desktop
