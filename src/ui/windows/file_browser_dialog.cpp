#include "file_browser_dialog.hpp"
#include "attribute_help.hpp"
#include "window_header.hpp"

#include "file_address_bar.hpp"
#include "file_browser_support.hpp"
#include "file_places_list.hpp"
#include "file_search_results.hpp"
#include "file_confirmation_dialog.hpp"
#include "ui_icons.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSettings>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtGui/QAbstractFileIconProvider>
#include <QtGui/QFileSystemModel>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeySequence>
#include <QtGui/QShortcut>
#include <QtGui/QWindow>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include "product_dialog.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include "product_dialog.hpp"
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeView>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <vector>

namespace vecto::ui::windows {
namespace {

using namespace file_browser;

const QString kGeometryKey = QStringLiteral("fileBrowser/geometry");
const QString kSplitterKey = QStringLiteral("fileBrowser/splitter");

// Line edit with a leading search icon and a trailing clear button, both centered
// on the field's real height; QLineEdit::addAction and the built-in clear button
// position themselves from style metrics and sit low here.
class SearchField final : public QLineEdit {
 public:
  explicit SearchField(QWidget* parent)
      : QLineEdit(parent), icon_(new QLabel(this)), clear_(new QToolButton(this)) {
    icon_->setPixmap(ui_icon_pixmap(u"search", {14, 14}, QByteArrayLiteral("#8A8C86"), qApp->devicePixelRatio()));
    icon_->setFixedSize(14, 14);
    icon_->setAttribute(Qt::WA_TransparentForMouseEvents);
    icon_->setAttribute(Qt::WA_TranslucentBackground);
    icon_->setAutoFillBackground(false);
    icon_->setStyleSheet(QStringLiteral("background:transparent;border:0;padding:0;margin:0;"));
    clear_->setAutoRaise(true);
    // Only the glyph shows, in every state; the shared icon tint marks hover.
    clear_->setObjectName(QStringLiteral("FileBrowserClearSearch"));
    clear_->setStyleSheet(QStringLiteral(
        "QToolButton#FileBrowserClearSearch,QToolButton#FileBrowserClearSearch:hover,"
        "QToolButton#FileBrowserClearSearch:pressed{background:transparent;border:0;padding:0;margin:0;}"));
    clear_->setFocusPolicy(Qt::NoFocus);
    clear_->setCursor(Qt::ArrowCursor);
    set_icon_button(clear_, u"x", QStringLiteral("Clear search"), {14, 14});
    clear_->setFixedSize(20, 20);
    clear_->hide();
    bind_attribute_help(clear_, QStringLiteral("FileBrowserClearSearch"));
    setTextMargins(18, 0, clear_->width(), 0);
    connect(clear_, &QToolButton::clicked, this, [this] {
      clear();
      setFocus();
    });
    connect(this, &QLineEdit::textChanged, this, [this](const QString& text) {
      clear_->setVisible(!text.isEmpty());
    });
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLineEdit::resizeEvent(event);
    icon_->move(8, (height() - icon_->height()) / 2);
    clear_->move(width() - clear_->width() - 3, (height() - clear_->height()) / 2);
  }

 private:
  QLabel* icon_;
  QToolButton* clear_;
};

class FileBrowserDialog final : public QDialog {
 public:
  FileBrowserDialog(QWidget* parent, FileBrowserRequest request)
      : QDialog(parent), request_(std::move(request)) {
    setObjectName(QStringLiteral("FileBrowserDialog"));
    setWindowTitle(request_.title);
    setModal(true);
    build();
    install_title_bar(*this, {}, true);
    places_->set_document_folder(request_folder());
    places_->rebuild();
    navigate(initial_folder());
    if (save_mode()) {
      name_edit_->setText(request_.suggested_name);
      name_edit_->setFocus();
      const qsizetype dot = request_.suggested_name.lastIndexOf(QLatin1Char('.'));
      name_edit_->setSelection(0, dot > 0 ? dot : request_.suggested_name.size());
    } else {
      view_->setFocus();
    }
    update_accept();
  }

  ~FileBrowserDialog() override {
    results_->stop();
    QSettings settings;
    settings.setValue(kGeometryKey, saveGeometry());
    settings.setValue(kSplitterKey, splitter_->saveState());
  }

  QStringList selected() const { return selected_; }

 private:
  bool save_mode() const { return request_.mode == FileBrowserMode::save; }
  bool folder_mode() const { return request_.mode == FileBrowserMode::folder; }

  // A start folder is used as-is; a file path contributes its folder.
  QString request_folder() const {
    if (request_.current_path.isEmpty()) return {};
    const QFileInfo info(request_.current_path);
    return clean_path(info.isDir() ? info.absoluteFilePath() : info.absolutePath());
  }

  QToolButton* tool_button(QStringView icon, const QString& tip, QWidget* owner) {
    auto* button = new QToolButton(owner);
    button->setAutoRaise(true);
    set_icon_button(button, icon, tip, {18, 18});
    return button;
  }

  void build() {
    resize(960, 600);
    setStyleSheet(QStringLiteral(
        "QTreeView#FileBrowserFiles{background:#161715;border:0;border-radius:6px;outline:0;}"
        "QTreeView#FileBrowserFiles::item{padding:3px 2px;}"
        "QTreeView#FileBrowserFiles::item:selected{background:#493729;color:#EEEEEE;}"
        "QPushButton#FileBrowserAccept{background:#E48A3A;color:#1B1A17;border:1px solid #E48A3A;"
        "border-radius:4px;padding:5px 18px;font-weight:600;}"
        "QPushButton#FileBrowserAccept:hover{background:#F0A05B;border-color:#F0A05B;}"
        "QPushButton#FileBrowserAccept:disabled{background:#3A332C;border-color:#3A332C;color:#7A7064;}"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(4);
    back_ = tool_button(u"arrow-left", QStringLiteral("Back (Alt+Left)"), this);
    forward_ = tool_button(u"arrow-right", QStringLiteral("Forward (Alt+Right)"), this);
    up_ = tool_button(u"arrow-up", QStringLiteral("Parent folder (Alt+Up / Backspace)"), this);
    auto* refresh = tool_button(u"rotate-cw", QStringLiteral("Refresh (F5)"), this);
    address_ = new FileAddressBar(this);
    search_ = new SearchField(this);
    search_->setPlaceholderText(QStringLiteral("Search"));
    search_->setAccessibleName(QStringLiteral("Search this folder and subfolders"));
    bind_attribute_help(search_, QStringLiteral("FileBrowserSearch"));
    search_->setFixedWidth(180);
    bookmark_ = tool_button(u"bookmark-plus", QStringLiteral("Bookmark this folder (Ctrl+D)"), this);
    bookmark_->setCheckable(true);
    auto* new_folder = tool_button(u"folder-plus", QStringLiteral("New folder"), this);
    for (auto* widget : {static_cast<QWidget*>(back_), static_cast<QWidget*>(forward_),
                         static_cast<QWidget*>(up_), static_cast<QWidget*>(refresh)})
      bar->addWidget(widget);
    bar->addSpacing(4);
    bar->addWidget(address_, 1);
    bar->addWidget(search_);
    bar->addWidget(bookmark_);
    bar->addWidget(new_folder);
    root->addLayout(bar);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setChildrenCollapsible(false);
    places_ = new FilePlacesList(splitter_);
    places_->setMinimumWidth(170);

    model_ = new QFileSystemModel(this);
    model_->setIconProvider(&icons_);
    model_->setReadOnly(false);  // Allows New Folder; rename/delete stay disabled in the view.
    model_->setFilter(folder_mode() ? QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Drives
                                    : QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Drives);
    model_->setNameFilterDisables(false);
    view_ = new QTreeView(splitter_);
    view_->setObjectName(QStringLiteral("FileBrowserFiles"));
    view_->setAccessibleName(QStringLiteral("Files"));
    view_->setModel(model_);
    view_->setRootIsDecorated(false);
    view_->setItemsExpandable(false);
    view_->setUniformRowHeights(true);
    view_->setSortingEnabled(true);
    view_->sortByColumn(0, Qt::AscendingOrder);
    view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view_->setSelectionMode(request_.mode == FileBrowserMode::open_many
                                ? QAbstractItemView::ExtendedSelection : QAbstractItemView::SingleSelection);
    view_->setIconSize({16, 16});
    view_->hideColumn(2);
    view_->header()->setStretchLastSection(false);
    view_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    view_->header()->resizeSection(1, 90);
    view_->header()->resizeSection(3, 150);
    results_ = new FileSearchResults(&icons_, this);
    results_->view()->setSelectionMode(view_->selectionMode());
    pages_ = new QStackedWidget(splitter_);
    pages_->addWidget(view_);
    pages_->addWidget(results_);
    splitter_->addWidget(places_);
    splitter_->addWidget(pages_);
    splitter_->setStretchFactor(1, 1);
    splitter_->setSizes({220, 740});
    root->addWidget(splitter_, 1);

    auto* footer = new QHBoxLayout;
    footer->setSpacing(6);
    auto* name_label = new QLabel(save_mode() ? QStringLiteral("File name")
                                  : folder_mode() ? QStringLiteral("Folder") : QStringLiteral("File"), this);
    name_edit_ = new QLineEdit(this);
    name_edit_->setObjectName(QStringLiteral("FileBrowserName"));
    name_edit_->setAccessibleName(QStringLiteral("File name"));
    bind_attribute_help(name_edit_, QStringLiteral("FileBrowserName"));
    if (folder_mode()) name_edit_->setPlaceholderText(QStringLiteral("Leave empty to choose the folder shown"));
    name_label->setBuddy(name_edit_);
    filter_combo_ = new QComboBox(this);
    filter_combo_->setAccessibleName(QStringLiteral("File type"));
    // Long extension lists must not determine the footer's width allocation.
    filter_combo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    bind_attribute_help(filter_combo_, QStringLiteral("FileBrowserType"));
    for (const auto& filter : request_.filters.split(QStringLiteral(";;"), Qt::SkipEmptyParts))
      filter_combo_->addItem(filter, patterns_of(filter));
    filter_combo_->setVisible(filter_combo_->count() > 0 && !folder_mode());
    auto* cancel = new QPushButton(QStringLiteral("Cancel"), this);
    accept_ = new QPushButton(save_mode() ? QStringLiteral("Save")
                              : folder_mode() ? QStringLiteral("Select Folder") : QStringLiteral("Open"), this);
    accept_->setObjectName(QStringLiteral("FileBrowserAccept"));
    accept_->setIcon(ui_icon(save_mode() ? u"save" : folder_mode() ? u"folder" : u"folder-open", {16, 16},
                             QByteArrayLiteral("#1B1A17"), qApp->devicePixelRatio()));
    accept_->setDefault(true);
    footer->addWidget(name_label);
    footer->addWidget(name_edit_, 3);
    footer->addWidget(filter_combo_, 1);
    footer->addSpacing(8);
    footer->addWidget(cancel);
    footer->addWidget(accept_);
    root->addLayout(footer);

    QSettings settings;
    restoreGeometry(settings.value(kGeometryKey).toByteArray());
    splitter_->restoreState(settings.value(kSplitterKey).toByteArray());

    connect(back_, &QToolButton::clicked, this, [this] { step_history(-1); });
    connect(forward_, &QToolButton::clicked, this, [this] { step_history(1); });
    connect(up_, &QToolButton::clicked, this, [this] { go_up(); });
    connect(refresh, &QToolButton::clicked, this, [this] { places_->rebuild(); navigate(current_, false); });
    connect(bookmark_, &QToolButton::clicked, this, [this] { places_->toggle_bookmark(current_); });
    connect(new_folder, &QToolButton::clicked, this, [this] { create_folder(); });
    address_->path_submitted = [this](const QString& path) { return open_typed_path(path); };
    // Debounced so each keystroke does not restart the subfolder walk.
    search_timer_ = new QTimer(this);
    search_timer_->setSingleShot(true);
    search_timer_->setInterval(150);
    connect(search_timer_, &QTimer::timeout, this, [this] { apply_filter(); });
    connect(search_, &QLineEdit::textChanged, this, [this] {
      if (search_->text().trimmed().isEmpty()) {
        apply_filter();  // Leaving search mode is immediate.
      } else {
        search_timer_->start();
      }
    });
    connect(filter_combo_, &QComboBox::currentIndexChanged, this, [this] { apply_filter(); });
    places_->navigate_requested = [this](const QString& folder) { navigate(folder); };
    places_->bookmarks_changed = [this] { update_bookmark_button(); };
    connect(view_, &QTreeView::activated, this, [this](const QModelIndex& index) { activate(index); });
    connect(view_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { name_from_selection(); });
    connect(results_->view(), &QTreeView::activated, this,
            [this](const QModelIndex& index) { activate_result(index); });
    connect(results_->view()->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { name_from_selection(); });
    connect(name_edit_, &QLineEdit::textChanged, this, [this] { update_accept(); });
    connect(name_edit_, &QLineEdit::returnPressed, this, [this] { accept_input(); });
    connect(accept_, &QPushButton::clicked, this, [this] { accept_input(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    auto shortcut = [this](QKeySequence keys, QWidget* scope, auto action) {
      auto* item = new QShortcut(keys, scope);
      if (scope != this) item->setContext(Qt::WidgetWithChildrenShortcut);
      connect(item, &QShortcut::activated, this, action);
    };
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Left), this, [this] { step_history(-1); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Right), this, [this] { step_history(1); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Up), this, [this] { go_up(); });
    shortcut(QKeySequence(Qt::Key_Backspace), view_, [this] { go_up(); });
    shortcut(QKeySequence(Qt::Key_F5), this, [this] { places_->rebuild(); navigate(current_, false); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_L), this, [this] { address_->begin_edit(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this, [this] { search_->setFocus(); search_->selectAll(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_D), this, [this] { places_->toggle_bookmark(current_); });
  }

  QString initial_folder() const {
    if (const QString folder = request_folder(); !folder.isEmpty() && QFileInfo(folder).isDir())
      return folder;
    const QString last = QSettings().value(kLastFolderKey).toString();
    if (!last.isEmpty() && QFileInfo(last).isDir()) return last;
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QFileInfo(documents).isDir() ? documents : QDir::homePath();
  }

  void update_bookmark_button() {
    const bool marked = places_->bookmarked(current_);
    bookmark_->setChecked(marked);
    set_icon_button(bookmark_, marked ? u"bookmark" : u"bookmark-plus",
                    marked ? QStringLiteral("Remove bookmark (Ctrl+D)")
                           : QStringLiteral("Bookmark this folder (Ctrl+D)"),
                    {18, 18});
  }

  void navigate(const QString& folder, bool record = true) {
    const QString target = clean_path(folder);
    if (!QFileInfo(target).isDir()) return;
    if (record && !same_path(target, current_)) {
      history_.erase(history_.begin() + (history_index_ + 1), history_.end());
      history_.push_back(target);
      history_index_ = static_cast<int>(history_.size()) - 1;
    }
    current_ = target;
    model_->setRootPath(target);
    view_->setRootIndex(model_->index(target));
    view_->clearSelection();
    if (folder_mode()) name_edit_->clear();  // Empty selects the folder being shown.
    address_->set_folder(target);
    apply_filter();
    back_->setEnabled(history_index_ > 0);
    forward_->setEnabled(history_index_ + 1 < static_cast<int>(history_.size()));
    up_->setEnabled(!QDir(target).isRoot());
    update_bookmark_button();
    places_->set_current_folder(target);
  }

  void step_history(int delta) {
    const int next = history_index_ + delta;
    if (next < 0 || next >= static_cast<int>(history_.size())) return;
    history_index_ = next;
    navigate(history_[next], false);
  }

  void go_up() {
    QDir folder(current_);
    if (folder.cdUp()) navigate(folder.absolutePath());
  }

  QStringList active_patterns() const {
    return filter_combo_->count() ? filter_combo_->currentData().toStringList() : QStringList{};
  }

  bool searching() const { return pages_->currentWidget() == results_; }

  // The folder view filters by file type only; search text switches to a walk of
  // the shown folder and all of its subfolders.
  void apply_filter() {
    search_timer_->stop();
    const QString needle = search_->text().trimmed();
    const QStringList patterns = active_patterns();
    model_->setNameFilters(patterns.isEmpty() ? QStringList{QStringLiteral("*")} : patterns);
    if (needle.isEmpty()) {
      results_->stop();
      pages_->setCurrentWidget(view_);
      return;
    }
    results_->search({current_, needle, patterns, folder_mode()});
    pages_->setCurrentWidget(results_);
  }

  void activate_result(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (results_->is_dir(index)) {
      const QString folder = results_->path(index);
      search_->clear();
      navigate(folder);
      view_->setFocus();
      return;
    }
    name_from_selection();
    accept_input();
  }

  void activate(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (model_->isDir(index)) {
      navigate(model_->filePath(index));
      return;
    }
    name_from_selection();
    accept_input();
  }

  void name_from_selection() {
    QStringList names;
    if (searching()) {
      // Paths relative to the shown folder, which resolve() maps back.
      for (const auto& index : results_->view()->selectionModel()->selectedRows(0)) {
        if (results_->is_dir(index) == folder_mode())
          names.push_back(QDir(current_).relativeFilePath(results_->path(index)));
      }
    } else {
      for (const auto& index : view_->selectionModel()->selectedRows(0))
        if (model_->isDir(index) == folder_mode()) names.push_back(model_->fileName(index));
    }
    if (names.isEmpty()) return;
    name_edit_->setText(names.size() == 1 ? names.front()
                                          : QLatin1Char('"') + names.join(QStringLiteral("\" \"")) + QLatin1Char('"'));
  }

  QStringList typed_names() const {
    const QString text = name_edit_->text().trimmed();
    if (request_.mode != FileBrowserMode::open_many || !text.startsWith(QLatin1Char('"'))) return {text};
    static const QRegularExpression quoted(QStringLiteral("\"([^\"]+)\""));
    QStringList names;
    for (auto match = quoted.globalMatch(text); match.hasNext();) names.push_back(match.next().captured(1));
    return names;
  }

  QString resolve(const QString& name) const {
    const QString text = expand_user_path(name);
    return QDir::cleanPath(QDir::isAbsolutePath(text) ? text : QDir(current_).filePath(text));
  }

  void finish(QStringList paths) {
    for (auto& path : paths) path = clean_path(path);
    selected_ = paths;
    remember_folder(folder_mode() ? paths.front() : QFileInfo(paths.front()).absolutePath());
    accept();
  }

  bool open_typed_path(const QString& path) {
    const QFileInfo info(path);
    if (info.isDir()) {
      navigate(path);
      view_->setFocus();
    } else if (QFileInfo(info.absolutePath()).isDir()) {
      navigate(info.absolutePath());
      name_edit_->setText(info.fileName());
      name_edit_->setFocus();
    } else {
      return false;
    }
    return true;
  }

  void create_folder() {
    const QString name = prompt_text(this, QStringLiteral("New Folder"), QStringLiteral("Folder name"),
                                     QStringLiteral("New Folder"), QStringLiteral("Create")).value_or(QString{}).trimmed();
    if (name.isEmpty()) return;
    const QModelIndex created = model_->mkdir(model_->index(current_), name);
    if (!created.isValid()) {
      show_message(this, DialogTone::warning, QStringLiteral("New Folder"),
                           QStringLiteral("Could not create \"%1\" here.").arg(name));
      return;
    }
    view_->setCurrentIndex(created);
    view_->scrollTo(created);
  }

  QString with_default_suffix(const QString& path) const {
    const QString name = QFileInfo(path).fileName();
    const QStringList patterns = active_patterns();
    for (const auto& pattern : patterns) {
      if (QRegularExpression::fromWildcard(pattern, Qt::CaseInsensitive).match(name).hasMatch())
        return path;
    }
    for (const auto& pattern : patterns) {
      if (pattern.startsWith(QStringLiteral("*.")) && pattern.indexOf(QLatin1Char('*'), 1) < 0)
        return path + pattern.mid(1);
    }
    return path;
  }

  void update_accept() {
    accept_->setEnabled(folder_mode() || !name_edit_->text().trimmed().isEmpty());
  }

  void accept_input() {
    const QStringList names = typed_names();
    if (names.isEmpty() || names.front().isEmpty()) {
      if (folder_mode()) return finish({current_});
      if (searching()) {
        const QModelIndex index = results_->view()->currentIndex();
        if (index.isValid() && results_->is_dir(index)) activate_result(index);
        return;
      }
      const QModelIndex index = view_->currentIndex();
      if (index.isValid() && model_->isDir(index)) navigate(model_->filePath(index));
      return;
    }
    QString path = resolve(names.front());
    if (folder_mode()) {
      if (QFileInfo(path).isDir()) return finish({path});
      show_message(this, DialogTone::warning, request_.title,
                           QStringLiteral("\"%1\" is not a folder.").arg(QDir::toNativeSeparators(path)));
      return;
    }
    if (names.size() == 1 && QFileInfo(path).isDir()) {
      navigate(path);
      name_edit_->clear();
      return;
    }
    if (!save_mode()) {
      QStringList paths;
      for (const auto& name : names) {
        const QString file = resolve(name);
        if (!QFileInfo(file).isFile()) {
          show_message(this, DialogTone::warning, request_.title,
                               QStringLiteral("\"%1\" was not found.").arg(QDir::toNativeSeparators(file)));
          return;
        }
        paths.push_back(file);
      }
      return finish(paths);
    }
    if (!QFileInfo(QFileInfo(path).absolutePath()).isDir()) {
      show_message(this, DialogTone::warning, request_.title, QStringLiteral("The target folder does not exist."));
      return;
    }
    path = with_default_suffix(path);
    if (request_.confirm_overwrite && QFileInfo::exists(path)) {
      FileConfirmationDialog dialog(FileConfirmationDialog::Action::Replace, this,
                                    QFileInfo(path).fileName());
      if (dialog.exec() != FileConfirmationDialog::Confirm) return;
    }
    finish({path});
  }

  FileBrowserRequest request_;
  LucideFileIcons icons_;
  QFileSystemModel* model_ = nullptr;
  QTreeView* view_ = nullptr;
  FileSearchResults* results_ = nullptr;
  QStackedWidget* pages_ = nullptr;
  QTimer* search_timer_ = nullptr;
  FilePlacesList* places_ = nullptr;
  QSplitter* splitter_ = nullptr;
  FileAddressBar* address_ = nullptr;
  QLineEdit* search_ = nullptr;
  QLineEdit* name_edit_ = nullptr;
  QComboBox* filter_combo_ = nullptr;
  QToolButton* back_ = nullptr;
  QToolButton* forward_ = nullptr;
  QToolButton* up_ = nullptr;
  QToolButton* bookmark_ = nullptr;
  QPushButton* accept_ = nullptr;
  QStringList history_;
  int history_index_ = -1;
  QString current_;
  QStringList selected_;
};

}  // namespace

QStringList run_file_browser_files(QWidget* parent, const FileBrowserRequest& request) {
  // No widget parent: style sheets cascade into child windows, so a caller's sheet (a
  // ProductDialog's transparent QDialog background and large buttons) would leave the
  // browser's window unpainted. The application theme still applies; the transient
  // parent keeps the browser stacked over the caller's window.
  FileBrowserDialog dialog(nullptr, request);
  if (parent) {
    dialog.winId();
    if (auto* handle = dialog.windowHandle())
      handle->setTransientParent(parent->window()->windowHandle());
  }
  return dialog.exec() == QDialog::Accepted ? dialog.selected() : QStringList{};
}

QString run_file_browser(QWidget* parent, const FileBrowserRequest& request) {
  const QStringList paths = run_file_browser_files(parent, request);
  return paths.isEmpty() ? QString{} : paths.front();
}

}  // namespace vecto::ui::windows
