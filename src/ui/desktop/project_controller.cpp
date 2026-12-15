#include "project_controller.hpp"
#include "vecto/application/project_sessions.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/file_confirmation_dialog.hpp"
#include "../windows/product_dialog.hpp"
#include "../windows/ui_icons.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QSignalBlocker>
#include <QtGui/QAction>
#include <QtWidgets/QApplication>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QMenu>

namespace vecto_desktop {
using namespace vecto::ui::windows;

namespace {
QString project_name(const QString& path) {
  const QFileInfo info(path);
  return info.fileName() == QStringLiteral("Project.vecto") && info.dir().dirName().endsWith(QStringLiteral(".vectoproject"))
      ? QFileInfo(info.absolutePath()).completeBaseName() : info.fileName();
}
}

struct ProjectController::State {
  struct View {
    std::uint64_t id{};
    QDateTime started{QDateTime::currentDateTime()};
    QString path;
    bool dirty{};
    bool opened{};
    bool disposable{};
    QString profile;
    QString untitled;
    ProductCanvas::ProjectView canvas;
  };
  QWidget& window;
  vecto::core::EditorCore& editor;
  ProductCanvas& canvas;
  QTabBar& tabs;
  QString& path;
  std::function<bool()> save;
  std::function<void()> refreshed;
  vecto::application::ProjectSessions projects;
  std::vector<View> views{1};
  int next_untitled{2};
  std::uint64_t next_id{2};
  State(QWidget& w, vecto::core::EditorCore& e, ProductCanvas& c, QTabBar& t, QString& p,
        std::function<bool()> save_callback, std::function<void()> refresh_callback)
      : window(w), editor(e), canvas(c), tabs(t), path(p), save(std::move(save_callback)),
        refreshed(std::move(refresh_callback)), projects(e) {
    views.front().id = 1;
    views.front().untitled = QStringLiteral("Untitled");
  }
};

ProjectController::ProjectController(QWidget& window, vecto::core::EditorCore& editor,
    ProductCanvas& canvas, QTabBar& tabs, QString& path,
    std::function<bool()> save, std::function<void()> refreshed)
    : QObject(&window), state_(std::make_unique<State>(
        window, editor, canvas, tabs, path, std::move(save), std::move(refreshed))) {
  connect(&tabs, &QTabBar::currentChanged, this, [this](int index) { activate(index); });
  auto action = [&](const QString& name, const QString& label, const QKeySequence& key,
                    std::function<void()> callback) {
    auto* item = new QAction(label, this);
    item->setObjectName(name);
    item->setToolTip(attribute_tooltip(name));
    item->setShortcut(key);
    window.addAction(item);
    connect(item, &QAction::triggered, this, std::move(callback));
    return item;
  };
  auto* close_action = action(QStringLiteral("CloseProject"), QStringLiteral("Close Project"),
                              QKeySequence(Qt::CTRL | Qt::Key_W),
         [this] { close(active()); });
  action(QStringLiteral("NextProject"), QStringLiteral("Next Project"), QKeySequence(Qt::CTRL | Qt::Key_Tab),
         [this] { activate((active() + 1) % static_cast<int>(state_->views.size())); });
  action(QStringLiteral("PreviousProject"), QStringLiteral("Previous Project"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab),
         [this] { activate((active() + static_cast<int>(state_->views.size()) - 1) % static_cast<int>(state_->views.size())); });
  if (auto* file = window.findChild<QMenu*>(QStringLiteral("FileMenu"))) {
    file->addSeparator();
    file->addAction(close_action);
    auto* projects = file->addMenu(QStringLiteral("Open Projects"));
    projects->setObjectName(QStringLiteral("OpenProjectsMenu"));
    bind_attribute_help(projects, QStringLiteral("ProjectTabs"));
    projects->menuAction()->setToolTip(attribute_tooltip(QStringLiteral("ProjectTabs")));
    projects->setToolTipsVisible(true);
    connect(projects, &QMenu::aboutToShow, this, [this, projects] {
      sync();
      projects->clear();
      for (int i = 0; i < state_->tabs.count(); ++i) {
        auto* item = projects->addAction(state_->tabs.tabText(i));
        item->setCheckable(true);
        item->setChecked(i == active());
        item->setToolTip(state_->tabs.tabToolTip(i));
        connect(item, &QAction::triggered, this, [this, i] { activate(i); });
      }
    });
  }
  sync();
}
ProjectController::~ProjectController() = default;
int ProjectController::active() const { return static_cast<int>(state_->projects.active()); }

std::vector<ProjectController::Project> ProjectController::projects() const {
  const auto& s = *state_;
  std::vector<Project> result;
  for (int i = 0; i < static_cast<int>(s.views.size()); ++i) {
    const auto& view = s.views[i];
    const auto path = i == active() ? s.path : view.path;
    result.push_back({view.id, path, path.isEmpty() ? view.untitled : project_name(path),
                      view.started, &s.projects.session(static_cast<std::size_t>(i)),
                      i == active() ? s.editor.session.dirty() : view.dirty});
  }
  return result;
}

bool ProjectController::prepare() {
  auto& s = *state_;
  if (auto* focused = QApplication::focusWidget()) focused->clearFocus();
  const auto text = s.canvas.finish_text_edit_for_external_action();
  if (!text.ok || s.editor.session.transaction_active()) {
    show_message(&s.window, DialogTone::warning, QStringLiteral("Project switch"),
                 QStringLiteral("Finish the active edit before switching projects."));
    sync();
    return false;
  }
  s.canvas.activate_move_tool(false);
  sync();
  s.views[active()].canvas = s.canvas.project_view();
  return true;
}

bool ProjectController::create() {
  auto& s = *state_;
  if (!prepare()) return false;
  const auto result = s.projects.create();
  if (!result.ok) return false;
  s.views.emplace_back();
  s.views.back().id = s.next_id++;
  s.views.back().untitled = QStringLiteral("Untitled %1").arg(s.next_untitled++);
  s.path.clear();
  s.canvas.restore_project_view(s.views.back().canvas);
  sync();
  s.refreshed();
  return true;
}

bool ProjectController::activate(int index) {
  auto& s = *state_;
  if (index < 0 || index >= static_cast<int>(s.views.size())) return false;
  if (index == active()) return true;
  if (!prepare()) return false;
  const auto result = s.projects.activate(static_cast<std::size_t>(index));
  if (!result.ok) { sync(); return false; }
  s.path = s.views[index].path;
  s.canvas.restore_project_view(s.views[index].canvas);
  sync();
  s.refreshed();
  return true;
}

bool ProjectController::close(int index, bool confirm) {
  auto& s = *state_;
  if (index < 0 || index >= static_cast<int>(s.views.size()) || !prepare()) return false;
  // Like confirm_close_all(): ask with the tab's retained dirty state. Only saving
  // loads an inactive project; a discarded one is erased without evaluating it.
  if (confirm && s.views[index].dirty) {
    const auto& view = s.views[index];
    FileConfirmationDialog dialog(FileConfirmationDialog::Action::CloseProject, &s.window,
        view.path.isEmpty() ? view.untitled : project_name(view.path));
    const auto choice = dialog.exec();
    if (choice != FileConfirmationDialog::Discard &&
        (choice != FileConfirmationDialog::Confirm || !activate(index) || !s.save())) return false;
  }
  if (s.views.size() == 1 && !create()) return false;
  const auto previous = active();
  const auto result = s.projects.erase(static_cast<std::size_t>(index));
  if (!result.ok) return false;
  s.views.erase(s.views.begin() + index);
  // Closing another tab keeps the shown project; only closing the shown one switches.
  if (previous != index) { sync(); s.refreshed(); return true; }
  s.path = s.views[active()].path;
  s.canvas.restore_project_view(s.views[active()].canvas);
  sync();
  s.refreshed();
  return true;
}

bool ProjectController::confirm_close_all() {
  auto& s = *state_;
  if (!prepare()) return false;
  for (int i = 0; i < static_cast<int>(s.views.size()); ++i) {
    // prepare() synchronizes the current edit; inactive views already retain
    // their dirty state. Checking or discarding must not evaluate their scenes.
    const auto& view = s.views[i];
    if (!view.dirty) continue;
    FileConfirmationDialog dialog(FileConfirmationDialog::Action::CloseProject, &s.window,
        view.path.isEmpty() ? view.untitled : project_name(view.path));
    const auto choice = dialog.exec();
    if (choice == FileConfirmationDialog::Discard) continue;
    if (choice != FileConfirmationDialog::Confirm || !activate(i) || !s.save()) return false;
  }
  // The window is closing; restoring a previous tab would load another scene.
  return true;
}

bool ProjectController::activate_file(const QString& file) {
  sync();
  const auto canonical = QFileInfo(file).canonicalFilePath();
  if (canonical.isEmpty()) return false;
  for (int i = 0; i < static_cast<int>(state_->views.size()); ++i) {
    if (QFileInfo(state_->views[i].path).canonicalFilePath() == canonical) {
      activate(i);
      return true;
    }
  }
  return false;
}

void ProjectController::finish_open(int previous) {
  auto& s = *state_;
  s.views[active()].opened = true;
  if (previous != active() && previous >= 0 &&
      previous < static_cast<int>(s.views.size()) && s.views[previous].disposable &&
      s.projects.erase(static_cast<std::size_t>(previous)).ok) {
    s.views.erase(s.views.begin() + previous);
  }
  sync();
  s.refreshed();
}

void ProjectController::sync() {
  auto& s = *state_;
  s.views[active()].path = s.path;
  // Reloaded Data Source data that differs from the saved copy also offers to save on close
  // (data-sources.md 3.3), though a reload never marks the document modified.
  s.views[active()].dirty = s.editor.session.dirty() || s.editor.data_sources.unsaved_data();
  const auto& session = s.editor.session;
  const auto& document = session.document();
  s.views[active()].disposable = !s.views[active()].opened && s.path.isEmpty() &&
      !session.dirty() && session.undo_size() == 0 && session.redo_size() == 0 &&
      !session.transaction_active() && !session.text_edit() &&
      document.artboards().size() == 1 && document.artboard().children.empty();
  const auto profile = s.editor.session.document().color.color_profile();
  s.views[active()].profile = profile == vecto::core::ColorProfile::adobe_rgb ? QStringLiteral("Adobe RGB")
      : profile == vecto::core::ColorProfile::display_p3 ? QStringLiteral("Display P3") : QStringLiteral("sRGB");
  const QSignalBlocker blocker(&s.tabs);
  while (s.tabs.count() > static_cast<int>(s.views.size())) s.tabs.removeTab(s.tabs.count() - 1);
  while (s.tabs.count() < static_cast<int>(s.views.size())) {
    const int index = s.tabs.addTab(QString{});
    auto* button = new QToolButton(&s.tabs);
    button->setObjectName(QStringLiteral("workspaceTabClose"));
    button->setIcon(ui_icon(u"x", {12, 12}, QByteArrayLiteral("#444444")));
    button->setFixedSize(18, 18);
    button->setAccessibleName(QStringLiteral("Close project"));
    bind_attribute_help(button, QStringLiteral("CloseProject"));
    s.tabs.setTabButton(index, QTabBar::RightSide, button);
    connect(button, &QToolButton::clicked, this, [this, button] {
      for (int i = 0; i < state_->tabs.count(); ++i)
        if (state_->tabs.tabButton(i, QTabBar::RightSide) == button) { close(i); break; }
    });
  }
  for (int i = 0; i < s.tabs.count(); ++i) {
    const auto& view = s.views[i];
    const auto name = view.path.isEmpty() ? view.untitled : project_name(view.path);
    s.tabs.setTabText(i, name + QStringLiteral(" · ") + view.profile +
                        (view.dirty ? QStringLiteral(" ●") : QString{}));
    s.tabs.setTabToolTip(i, (view.path.isEmpty() ? name : view.path) + QStringLiteral("\n") +
                            attribute_tooltip(QStringLiteral("ProjectTabs")));
  }
  s.tabs.setCurrentIndex(active());
}
}  // namespace vecto_desktop
