#include "header_bar.hpp"

#include "../windows/command_search_field.hpp"
#include "../windows/ui_icons.hpp"
#include "../windows/vecto_wordmark.hpp"
#include "../windows/window_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QLabel>
#include <QtWidgets/QMenuBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTabBar>
#include <algorithm>
#include "../windows/attribute_help.hpp"

namespace vecto_desktop {

using namespace vecto::ui::windows;

HeaderBar::HeaderBar(QWidget& window, Commands commands) : QObject(&window) {
  header_ = new WindowHeader(&window);
  header_->setObjectName(QStringLiteral("header"));
  wordmark_ = new VectoWordmark(header_);
  menu_bar_ = new QMenuBar(header_);
  title_ = new QLabel(QStringLiteral("Untitled"), header_);
  title_->setAlignment(Qt::AlignCenter);
  title_->setAccessibleName(QStringLiteral("Centered document title and dirty indicator"));
  project_tabs_ = new QTabBar(header_);
  project_tabs_->setObjectName(QStringLiteral("ProjectTabs"));
  project_tabs_->setAccessibleName(QStringLiteral("Open projects"));
  project_tabs_->setExpanding(false);
  project_tabs_->setUsesScrollButtons(true);
  project_tabs_->setElideMode(Qt::ElideMiddle);
  project_tabs_->setDocumentMode(true);
  project_tabs_->setDrawBase(false);
  bind_attribute_help(project_tabs_, QStringLiteral("ProjectTabs"));
  search_ = new CommandSearchField(header_);
  search_->setPlaceholderText(QStringLiteral("Search commands"));
  search_->setAccessibleName(QStringLiteral("Command search"));
  auto button = [&](QString text, std::function<void()> action) {
    auto* value = new QPushButton(std::move(text), header_);
    connect(value, &QPushButton::clicked, this, std::move(action));
    return value;
  };
  new_ = button(QStringLiteral("New"), std::move(commands.request_new));
  open_ = button(QStringLiteral("Open"), std::move(commands.open));
  save_ = button(QStringLiteral("Save"), std::move(commands.save));
  undo_ = button(QStringLiteral("Undo"), std::move(commands.undo));
  redo_ = button(QStringLiteral("Redo"), std::move(commands.redo));
  set_icon_button(new_, u"file-plus", QStringLiteral("New document"));
  set_icon_button(open_, u"folder-open", QStringLiteral("Open document"));
  bind_attribute_help(new_, QStringLiteral("NewDocumentMenuAction"));
  bind_attribute_help(open_, QStringLiteral("OpenDocumentMenuAction"));
  set_icon_button(save_, u"save", QStringLiteral("Save document"));
  set_icon_button(undo_, u"undo-2", QStringLiteral("Undo"));
  set_icon_button(redo_, u"redo-2", QStringLiteral("Redo"));
  for (auto* command : {new_, open_, save_, undo_, redo_}) command->hide();
}

void HeaderBar::sync_title(const QString& document_name, const vecto::core::EditorServices& editor) {
  // The editing profile stays visible beside the document name.
  const auto profile = editor.session.document().color.color_profile();
  const auto profile_label = vecto::core::color_profile_label(profile);
  title_->setText(document_name + QStringLiteral(" · ") +
                  (profile == vecto::core::ColorProfile::adobe_rgb ? QStringLiteral("Adobe RGB")
                   : profile == vecto::core::ColorProfile::display_p3 ? QStringLiteral("Display P3")
                                                                      : QStringLiteral("sRGB")) +
                  (editor.session.dirty() ? QStringLiteral("  ●") : QString{}));
  title_->setToolTip(QStringLiteral("Document color profile: ") +
                     QString::fromLatin1(profile_label.data(), static_cast<qsizetype>(profile_label.size())));
}

void HeaderBar::set_history_available(bool can_undo, bool can_redo) {
  undo_->setEnabled(can_undo); redo_->setEnabled(can_redo);
}

void HeaderBar::apply_layout(int window_width, const QRect& title, const QRect& search) {
  header_->setGeometry(4, top_gutter, window_width - 8, height);
  wordmark_->move(14, 4);
  menu_bar_->setGeometry(wordmark_->x() + wordmark_->width() + 16, 4,
                         menu_bar_->sizeHint().width(), 28);
  title_->setGeometry(title);
  title_->hide();
  search_->setGeometry(search);
  const int left = menu_bar_->geometry().right() + 16;
  const bool show_search = search.x() - left >= 160;
  search_->setVisible(show_search);
  // Leave a gap for window dragging; the tab bar consumes pointer events itself.
  const int right = (show_search ? search.x() - 62 : search.right()) - 24;
  project_tabs_->setGeometry(left, 4, std::max(0, right - left), 28);
  int command_x = 6;
  for (auto* command : {new_, open_, save_, undo_, redo_}) {
    command->setGeometry(command_x, 4, 36, 28); command_x += 40;
  }
}

}  // namespace vecto_desktop
