#include "file_address_bar.hpp"
#include "../system_cursor.hpp"

#include "file_browser_support.hpp"
#include "ui_icons.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QStringListModel>
#include <QtGui/QFocusEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QApplication>
#include <QtWidgets/QCompleter>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

using namespace file_browser;

constexpr int kSuggestionLimit = 100;
constexpr int kMenuLimit = 400;
constexpr int kEditTarget = 28;  // Empty space kept clickable to enter text mode.

QString crumb_label(const QString& path) {
  const QString name = QFileInfo(path).fileName();
  if (!name.isEmpty()) return name;
  QString root = QDir::toNativeSeparators(path);
  if (root.size() > 1 && (root.endsWith(QLatin1Char('/')) || root.endsWith(QLatin1Char('\\')))) root.chop(1);
  return root;
}

// Folder chain from the filesystem root (or UNC share) down to the folder.
QStringList ancestors(const QString& folder) {
  QStringList chain;
  QString path = clean_path(folder);
  for (int guard = 0; guard < 256 && !path.isEmpty(); ++guard) {
    chain.prepend(path);
    QDir dir(path);
    if (dir.isRoot() || !dir.cdUp()) break;
    const QString up = QDir::cleanPath(dir.absolutePath());
    if (same_path(up, path)) break;
    path = up;
  }
  return chain;
}

QFileInfoList subfolders(const QString& folder, bool hidden) {
  QDir::Filters filters = QDir::Dirs | QDir::NoDotAndDotDot;
  if (hidden) filters |= QDir::Hidden;
  return QDir(folder).entryInfoList(filters, QDir::Name | QDir::IgnoreCase);
}

}  // namespace

FileAddressBar::FileAddressBar(QWidget* parent) : QFrame(parent) {
  setObjectName(QStringLiteral("FileAddressBar"));
  setAccessibleName(QStringLiteral("Address"));
  setStyleSheet(QStringLiteral(
      "QFrame#FileAddressBar{background:#191A18;border:1px solid #3A3A3A;border-radius:6px;}"
      "QWidget#FileAddressCrumbs{background:transparent;}"
      "QFrame#FileAddressBar QToolButton{background:transparent;border:0;border-radius:4px;"
      "color:#C8CAC4;padding:1px 4px;min-height:20px;}"
      "QFrame#FileAddressBar QToolButton:hover{background:#2B2C29;}"
      "QFrame#FileAddressBar QToolButton:pressed{background:#3B3126;}"
      "QFrame#FileAddressBar QToolButton[crumbChevron='true']{padding:1px 0;}"
      "QFrame#FileAddressBar QToolButton::menu-indicator{image:none;width:0;height:0;}"
      "QLineEdit#FileBrowserPath{background:transparent;border:0;padding:2px 6px;}"));
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(1, 1, 1, 1);
  layout->setSpacing(0);
  crumbs_ = new QWidget(this);
  crumbs_->setObjectName(QStringLiteral("FileAddressCrumbs"));
  crumbs_->setCursor(system_cursor(Qt::IBeamCursor));
  crumbs_->installEventFilter(this);
  crumbs_layout_ = new QHBoxLayout(crumbs_);
  crumbs_layout_->setContentsMargins(2, 1, 2, 1);
  crumbs_layout_->setSpacing(0);
  edit_ = new QLineEdit(this);
  edit_->setObjectName(QStringLiteral("FileBrowserPath"));
  edit_->setAccessibleName(QStringLiteral("Folder path"));
  edit_->hide();
  edit_->installEventFilter(this);
  layout->addWidget(crumbs_, 1);
  layout->addWidget(edit_, 1);
  setMinimumHeight(edit_->sizeHint().height() + 2);

  suggestions_ = new QStringListModel(this);
  completer_ = new QCompleter(suggestions_, this);
  completer_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
  completer_->setCaseSensitivity(Qt::CaseInsensitive);
  completer_->setMaxVisibleItems(12);
  completer_->setWidget(edit_);
  completer_->popup()->setObjectName(QStringLiteral("FileAddressSuggestions"));
  completer_->popup()->setStyleSheet(QStringLiteral(
      "QListView{background:#20211E;color:#CCCCCC;border:1px solid #484A45;outline:0;padding:2px;}"
      "QListView::item{padding:3px 6px;border-radius:3px;}"
      "QListView::item:selected{background:#493729;color:#EEEEEE;}"));
  // Installed after QCompleter's own filter, so this one runs first.
  completer_->popup()->installEventFilter(this);
  connect(completer_, qOverload<const QString&>(&QCompleter::highlighted), this,
          [this](const QString& text) { edit_->setText(text); });
  connect(completer_, qOverload<const QString&>(&QCompleter::activated), this,
          [this](const QString& text) { submit(text); });
  connect(edit_, &QLineEdit::textEdited, this, [this] {
    tab_matches_.clear();
    refresh_suggestions();
  });

  roots_ = chevron_button();
  roots_->setObjectName(QStringLiteral("FileAddressRoots"));
  roots_->setAccessibleName(QStringLiteral("Browse drives and locations"));
  roots_->setToolTip(QStringLiteral("Drives and locations"));
  connect(roots_, &QToolButton::clicked, this, [this] { show_roots_menu(roots_); });
  overflow_ = crumb_button(QStringLiteral("«"));
  overflow_->setObjectName(QStringLiteral("FileAddressParents"));
  overflow_->setAccessibleName(QStringLiteral("Browse parent folders"));
  overflow_->setToolTip(QStringLiteral("Parent folders"));
  connect(overflow_, &QToolButton::clicked, this, [this] { show_overflow_menu(); });
}

QToolButton* FileAddressBar::crumb_button(const QString& text) {
  auto* button = new QToolButton(crumbs_);
  button->setText(text);
  button->setCursor(system_cursor(Qt::ArrowCursor));
  button->setToolButtonStyle(Qt::ToolButtonTextOnly);
  button->setFocusPolicy(Qt::NoFocus);
  return button;
}

QToolButton* FileAddressBar::chevron_button() {
  auto* button = new QToolButton(crumbs_);
  button->setProperty("crumbChevron", true);
  button->setIcon(ui_icon(u"chevron-right", {12, 12}, QByteArrayLiteral("#8A8C86"), devicePixelRatioF()));
  button->setIconSize({12, 12});
  button->setFixedWidth(16);
  button->setCursor(system_cursor(Qt::ArrowCursor));
  button->setFocusPolicy(Qt::NoFocus);
  return button;
}

void FileAddressBar::set_folder(const QString& folder) {
  folder_ = clean_path(folder);
  edit_->setText(QDir::toNativeSeparators(folder_));
  rebuild_crumbs();
  end_edit();
}

void FileAddressBar::rebuild_crumbs() {
  // Deferred: a crumb or its menu may be the sender that triggered this rebuild.
  for (auto& crumb : crumbs_list_) {
    for (QToolButton* button : {crumb.name, crumb.chevron}) {
      button->hide();
      button->deleteLater();
    }
  }
  crumbs_list_.clear();
  while (crumbs_layout_->count() > 0) delete crumbs_layout_->takeAt(0);
  crumbs_layout_->addWidget(overflow_);
  crumbs_layout_->addWidget(roots_);
  const QStringList chain = ancestors(folder_);
  for (qsizetype i = 0; i < chain.size(); ++i) {
    Crumb crumb{chain[i], crumb_button(crumb_label(chain[i])), chevron_button()};
    for (auto* button : {crumb.name, crumb.chevron}) button->setProperty("hotkeyExcluded", true);
    crumb.name->setToolTip(QDir::toNativeSeparators(chain[i]));
    crumb.chevron->setToolTip(QStringLiteral("Folders in %1").arg(crumb_label(chain[i])));
    const QString path = chain[i];
    const QString next = i + 1 < chain.size() ? chain[i + 1] : QString{};
    // Name and chevron share one action: the folder's subfolder menu.
    QToolButton* name = crumb.name;
    QToolButton* chevron = crumb.chevron;
    connect(name, &QToolButton::clicked, this,
            [this, name, chevron, path, next] { show_children_menu(name, chevron, path, next); });
    connect(chevron, &QToolButton::clicked, this,
            [this, name, chevron, path, next] { show_children_menu(name, chevron, path, next); });
    crumbs_layout_->addWidget(crumb.name);
    crumbs_layout_->addWidget(crumb.chevron);
    crumbs_list_.push_back(crumb);
  }
  crumbs_layout_->addStretch(1);
  layout_crumbs();
}

// Collapses leading crumbs into the overflow button until the path fits,
// always keeping the current folder and some empty space for text entry.
void FileAddressBar::layout_crumbs() {
  if (crumbs_list_.empty()) return;
  const int available = crumbs_->width() - 4 - kEditTarget;
  auto width_of = [](QWidget* widget) { return widget->sizeHint().width(); };
  int total = width_of(roots_);
  for (const auto& crumb : crumbs_list_) total += width_of(crumb.name) + width_of(crumb.chevron);
  std::size_t hidden = 0;
  if (total > available) {
    total += width_of(overflow_) - width_of(roots_);
    while (total > available && hidden + 1 < crumbs_list_.size()) {
      total -= width_of(crumbs_list_[hidden].name) + width_of(crumbs_list_[hidden].chevron);
      ++hidden;
    }
  }
  overflow_->setVisible(hidden > 0);
  roots_->setVisible(hidden == 0);
  for (std::size_t i = 0; i < crumbs_list_.size(); ++i) {
    crumbs_list_[i].name->setVisible(i >= hidden);
    crumbs_list_[i].chevron->setVisible(i >= hidden);
  }
  overflow_->setProperty("hiddenCrumbs", static_cast<int>(hidden));
}

void FileAddressBar::show_children_menu(QToolButton* anchor, QToolButton* chevron, const QString& folder,
                                        const QString& highlight) {
  QMenu menu(this);
  menu.setProperty("hotkeyExcluded", true);
  QString chosen;
  // Ancestor crumbs offer navigation; the current folder is already open.
  if (!same_path(folder, folder_)) {
    menu.addAction(lucide(u"folder-open", QByteArrayLiteral("#C9955E")),
                   QStringLiteral("Open \u201C%1\u201D").arg(crumb_label(folder)), this,
                   [&chosen, folder] { chosen = folder; });
    menu.addSeparator();
  }
  const QIcon icon = lucide(u"folder", QByteArrayLiteral("#C9955E"));
  const QFileInfoList entries = subfolders(folder, false);
  int added = 0;
  for (const auto& entry : entries) {
    if (added++ == kMenuLimit) {
      menu.addAction(QStringLiteral("More folders… (type the path)"))->setEnabled(false);
      break;
    }
    const QString path = clean_path(entry.absoluteFilePath());
    auto* action = menu.addAction(icon, entry.fileName(), this, [&chosen, path] { chosen = path; });
    if (!highlight.isEmpty() && same_path(path, highlight)) {
      QFont font = action->font();
      font.setBold(true);
      action->setFont(font);
      menu.setActiveAction(action);
    }
  }
  if (entries.isEmpty()) menu.addAction(QStringLiteral("No subfolders"))->setEnabled(false);
  chevron->setIcon(ui_icon(u"chevron-down", {12, 12}, QByteArrayLiteral("#E48A3A"), devicePixelRatioF()));
  menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  chevron->setIcon(ui_icon(u"chevron-right", {12, 12}, QByteArrayLiteral("#8A8C86"), devicePixelRatioF()));
  if (!chosen.isEmpty()) submit(chosen);
}

void FileAddressBar::show_roots_menu(QToolButton* anchor) {
  QMenu menu(this);
  menu.setProperty("hotkeyExcluded", true);
  QString chosen;
  menu.addAction(lucide(u"house"), QStringLiteral("Home"), this,
                 [&chosen] { chosen = clean_path(QDir::homePath()); });
  std::vector<Place> drives, network;
  collect_volumes(drives, network);
  if (!drives.empty()) menu.addSection(QStringLiteral("Drives"));
  for (const auto& place : drives)
    menu.addAction(lucide(place.icon), place.label, this, [&chosen, path = place.path] { chosen = path; });
  if (!network.empty()) menu.addSection(QStringLiteral("Network"));
  for (const auto& place : network)
    menu.addAction(lucide(place.icon), place.label, this, [&chosen, path = place.path] { chosen = path; });
  menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  if (!chosen.isEmpty()) submit(chosen);
}

void FileAddressBar::show_overflow_menu() {
  QMenu menu(this);
  menu.setProperty("hotkeyExcluded", true);
  QString chosen;
  const int hidden = overflow_->property("hiddenCrumbs").toInt();
  const QIcon icon = lucide(u"folder", QByteArrayLiteral("#C9955E"));
  for (int i = hidden - 1; i >= 0; --i) {
    const QString path = crumbs_list_[static_cast<std::size_t>(i)].path;
    menu.addAction(icon, crumb_label(path), this, [&chosen, path] { chosen = path; });
  }
  menu.exec(overflow_->mapToGlobal(QPoint(0, overflow_->height())));
  if (!chosen.isEmpty()) submit(chosen);
}

bool FileAddressBar::editing() const { return edit_->isVisible(); }

void FileAddressBar::begin_edit() {
  crumbs_->hide();
  edit_->show();
  edit_->setText(QDir::toNativeSeparators(folder_));
  edit_->setFocus(Qt::ShortcutFocusReason);
  edit_->selectAll();
  tab_matches_.clear();
}

void FileAddressBar::end_edit() {
  completer_->popup()->hide();
  tab_matches_.clear();
  if (!edit_->isVisible()) return;
  const bool had_focus = edit_->hasFocus();
  edit_->hide();
  crumbs_->show();
  edit_->setText(QDir::toNativeSeparators(folder_));
  layout_crumbs();
  if (had_focus && parentWidget()) parentWidget()->setFocus(Qt::OtherFocusReason);
}

QString FileAddressBar::resolve(const QString& text) const {
  const QString typed = expand_user_path(text);
  if (typed.isEmpty()) return {};
  return QDir::cleanPath(QDir::isAbsolutePath(typed) ? typed : QDir(folder_).filePath(typed));
}

void FileAddressBar::submit(const QString& text) {
  completer_->popup()->hide();
  const QString path = resolve(text);
  if (path.isEmpty()) {
    end_edit();
    return;
  }
  if (path_submitted && !path_submitted(path)) {
    if (!editing()) begin_edit();
    edit_->setText(text);
    edit_->selectAll();
    return;
  }
  end_edit();
}

// Folders whose names start with the last typed path segment, as full entries
// that keep the typed folder part (so "~/Do" suggests "/home/me/Documents").
QStringList FileAddressBar::suggestions(const QString& text) const {
  const QString typed = expand_user_path(text);
  if (typed.isEmpty()) return {};
  const qsizetype slash = typed.lastIndexOf(QLatin1Char('/'));
  const QString typed_folder = typed.left(slash + 1);
  const QString prefix = typed.mid(slash + 1);
  const QString base = typed_folder.isEmpty() ? folder_ : resolve(typed_folder);
  QStringList result;
#ifdef Q_OS_WIN
  if (typed_folder.isEmpty())
    for (const auto& drive : QDir::drives()) {
      const QString root = drive.absoluteFilePath();
      if (root.startsWith(prefix, Qt::CaseInsensitive)) result.push_back(QDir::toNativeSeparators(root));
    }
#endif
  if (base.isEmpty() || !QFileInfo(base).isDir()) return result;
  for (const auto& entry : subfolders(base, prefix.startsWith(QLatin1Char('.')))) {
    if (!entry.fileName().startsWith(prefix, Qt::CaseInsensitive)) continue;
    result.push_back(QDir::toNativeSeparators(typed_folder + entry.fileName()));
    if (result.size() >= kSuggestionLimit) break;
  }
  return result;
}

void FileAddressBar::refresh_suggestions() {
  const QStringList list = suggestions(edit_->text());
  suggestions_->setStringList(list);
  if (list.isEmpty() || !edit_->hasFocus()) {
    completer_->popup()->hide();
    return;
  }
  completer_->complete();
  completer_->popup()->setCurrentIndex({});
}

void FileAddressBar::complete_tab(bool backwards) {
  auto* popup = completer_->popup();
  if (popup->isVisible()) {
    tab_matches_ = suggestions_->stringList();
    const int row = popup->currentIndex().row();
    tab_index_ = row >= 0 ? row : backwards ? static_cast<int>(tab_matches_.size()) - 1 : 0;
    popup->hide();
  } else if (tab_matches_.isEmpty()) {
    tab_matches_ = suggestions(edit_->text());
    tab_index_ = backwards ? static_cast<int>(tab_matches_.size()) - 1 : 0;
  } else {
    const int count = static_cast<int>(tab_matches_.size());
    tab_index_ = (tab_index_ + (backwards ? count - 1 : 1)) % count;
  }
  if (tab_matches_.isEmpty()) return;
  edit_->setText(tab_matches_[tab_index_]);
  edit_->end(false);
}

bool FileAddressBar::eventFilter(QObject* watched, QEvent* event) {
  if (watched == crumbs_ && event->type() == QEvent::MouseButtonPress) {
    begin_edit();
    return true;
  }
  if (!completer_) return QFrame::eventFilter(watched, event);  // Still constructing.
  const bool popup = watched == completer_->popup();
  if ((watched == edit_ || popup) && event->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(event);
    switch (key->key()) {
      case Qt::Key_Tab:
      case Qt::Key_Backtab:
        complete_tab(key->key() == Qt::Key_Backtab || key->modifiers().testFlag(Qt::ShiftModifier));
        return true;
      case Qt::Key_Return:
      case Qt::Key_Enter: {
        const QModelIndex current = completer_->popup()->currentIndex();
        submit(popup && current.isValid() ? current.data().toString() : edit_->text());
        return true;
      }
      case Qt::Key_Escape:
        if (popup) return false;  // QCompleter closes its popup first.
        end_edit();
        return true;
      default:
        return false;
    }
  }
  if (watched == edit_ && event->type() == QEvent::FocusOut) {
    const auto reason = static_cast<QFocusEvent*>(event)->reason();
    if (reason != Qt::PopupFocusReason && !completer_->popup()->isVisible()) end_edit();
  }
  return QFrame::eventFilter(watched, event);
}

void FileAddressBar::mousePressEvent(QMouseEvent* event) {
  if (!editing()) begin_edit();
  QFrame::mousePressEvent(event);
}

void FileAddressBar::resizeEvent(QResizeEvent* event) {
  QFrame::resizeEvent(event);
  layout_crumbs();
}

}  // namespace vecto::ui::windows
