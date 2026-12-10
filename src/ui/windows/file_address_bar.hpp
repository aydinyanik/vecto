#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtWidgets/QFrame>

#include <functional>
#include <vector>

class QCompleter;
class QHBoxLayout;
class QLineEdit;
class QStringListModel;
class QToolButton;

namespace vecto::ui::windows {

// Explorer-style address bar shared by the file dialog and the Explorer panel.
// A crumb's name and the chevron after it both list that folder's subfolders
// (the siblings of the next crumb). Ancestor crumbs also offer to open the folder itself.
// Clicking empty space, or begin_edit(), switches to a text field with folder suggestions while typing
// and Tab / Shift+Tab completion that cycles through matches.
class FileAddressBar final : public QFrame {
 public:
  explicit FileAddressBar(QWidget* parent);

  // Receives an absolute, cleaned path (folder or file). Returning false keeps
  // the text field open so the entry can be corrected.
  std::function<bool(const QString& path)> path_submitted;

  void set_folder(const QString& folder);
  QString folder() const { return folder_; }
  void begin_edit();
  bool editing() const;
  QLineEdit* editor() const { return edit_; }

 protected:
  void mousePressEvent(QMouseEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct Crumb {
    QString path;
    QToolButton* name = nullptr;
    QToolButton* chevron = nullptr;
  };
  void rebuild_crumbs();
  void layout_crumbs();
  void end_edit();
  void submit(const QString& text);
  QString resolve(const QString& text) const;
  QStringList suggestions(const QString& text) const;
  void refresh_suggestions();
  void complete_tab(bool backwards);
  void show_children_menu(QToolButton* anchor, QToolButton* chevron, const QString& folder,
                          const QString& highlight);
  void show_roots_menu(QToolButton* anchor);
  void show_overflow_menu();
  QToolButton* crumb_button(const QString& text);
  QToolButton* chevron_button();

  QWidget* crumbs_ = nullptr;
  QHBoxLayout* crumbs_layout_ = nullptr;
  QToolButton* roots_ = nullptr;
  QToolButton* overflow_ = nullptr;
  QLineEdit* edit_ = nullptr;
  QCompleter* completer_ = nullptr;
  QStringListModel* suggestions_ = nullptr;
  std::vector<Crumb> crumbs_list_;
  QString folder_;
  QStringList tab_matches_;
  int tab_index_ = -1;
};

}  // namespace vecto::ui::windows
