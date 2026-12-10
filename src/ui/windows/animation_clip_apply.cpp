#include "animation_clip_apply.hpp"

#include "attribute_tooltips.hpp"
#include "retarget_window.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QMenu>

#include <string_view>

namespace vecto::ui::windows {
namespace {

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

// Rich text is what makes a Qt menu tooltip wrap.
QString menu_tooltip(const QString& help, const QString& detail) {
  return QStringLiteral("<qt>%1<br><br>%2</qt>").arg(help.toHtmlEscaped(), detail.toHtmlEscaped());
}

}  // namespace

void add_apply_clip_menu(QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
                         std::function<void(QString)> failed) {
  auto* submenu = menu.addMenu(QStringLiteral("Apply Clip"));
  submenu->setObjectName(QStringLiteral("animation.clip.apply"));
  submenu->setToolTipsVisible(true);
  auto* entry = submenu->menuAction();
  const auto help = attribute_tooltip(QStringLiteral("animation.clip.apply"));
  const auto& document = editor.session.document();
  const auto roots = document.hierarchy_roots(editor.session.selection().ordered);
  QString unavailable;
  if (document.animation_sources().empty()) unavailable = QStringLiteral("There are no clips yet. Create Clip makes one.");
  else if (roots.size() != 1) unavailable = QStringLiteral("Select one character to apply a clip to.");
  entry->setEnabled(unavailable.isEmpty());
  if (!unavailable.isEmpty()) {
    entry->setToolTip(menu_tooltip(help, unavailable));
    return;
  }
  // A part of a defined character applies to the whole character.
  const auto* character = document.characters.containing(roots.front());
  const auto root = character ? character->owner : roots.front();
  const auto root_name = text_of(document.name_of(root));
  entry->setToolTip(menu_tooltip(help, QStringLiteral("Plays a clip on %1 from the playhead.").arg(root_name)));
  for (const auto& source : document.animation_sources()) {
    auto* action = submenu->addAction(text_of(source.name));
    action->setObjectName(QStringLiteral("animation.clip.apply.source"));
    action->setToolTip(menu_tooltip(help, QStringLiteral("Opens the Retarget window to play this clip on %1.").arg(root_name)));
    // The window binds the parts (through a Retarget Map, or by name) and Apply places the clip.
    QObject::connect(action, &QAction::triggered, action, [&editor, &menu, changed, failed, source = source.id, root] {
      open_retarget_window(editor, changed, failed, &menu, {}, root, source);
    });
  }
}

}  // namespace vecto::ui::windows
