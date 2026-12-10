#include "bone_quick_actions.hpp"

#include "../windows/product_canvas.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <functional>

namespace vecto_desktop {

BoneQuickActions::BoneQuickActions(DesktopShell& shell, QWidget* parent) : QFrame(parent), shell_(shell) {
  setObjectName(QStringLiteral("BoneQuickActions"));
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(4);
  using Rig = vecto::core::DrawingLayerCommands;
  const auto button = [&](const QString& name, const QString& text, const QString& tip,
                          std::function<vecto::core::ActionResult(Rig&)> command) {
    auto* tool = new QToolButton(this);
    tool->setObjectName(name);
    tool->setText(text);
    tool->setToolTip(tip);
    tool->setAccessibleName(text);
    tool->setToolButtonStyle(Qt::ToolButtonTextOnly);
    tool->setFixedHeight(28);
    connect(tool, &QToolButton::clicked, this, [this, command = std::move(command)] {
      const auto result = command(shell_.editor().drawing_layers);
      if (!result.ok) {
        shell_.show_warning(QString::fromStdString(result.message));
        return;
      }
      shell_.canvas().submit_scene();
      shell_.sync_panels({});
    });
    row->addWidget(tool);
    return tool;
  };
  mirror_ = button(QStringLiteral("BoneMirror"), QStringLiteral("Mirror"),
                   QStringLiteral("Mirror the selected Bones across the mirror line (Mirror Bones settings) as "
                                  "symmetric partners"),
                   [](Rig& rig) { return rig.mirror_selected_bones(false); });
  mirror_hierarchy_ = button(QStringLiteral("BoneMirrorHierarchy"), QStringLiteral("Mirror Hierarchy"),
                             QStringLiteral("Mirror the selected Bones and every Bone below them across the "
                                            "mirror line as symmetric partners"),
                             [](Rig& rig) { return rig.mirror_selected_bones(true); });
  divide_ = button(QStringLiteral("BoneDivide"), QStringLiteral("Divide"),
                   QStringLiteral("Split each selected Bone into two halves; the second half carries its children"),
                   [](Rig& rig) { return rig.divide_selected_bones(); });
  reverse_ = button(QStringLiteral("BoneReverse"), QStringLiteral("Reverse"),
                    QStringLiteral("Make the selected Bone the rig root and reverse its parent chain, keeping other "
                                   "branches in place. For several Bones on one chain, the deepest becomes the root."),
                    [](Rig& rig) { return rig.reverse_selected_bone_chain(); });
  dissolve_ = button(QStringLiteral("BoneDissolve"), QStringLiteral("Dissolve"),
                     QStringLiteral("Remove the selected Bones and keep the rest of the hierarchy: their children "
                                    "move up to the parent where they are, and the parent reaches across to a joined chain"),
                     [](Rig& rig) { return rig.dissolve_selected_bones(); });
  hide();
}

void BoneQuickActions::sync() {
  auto& editor = shell_.editor();
  const auto& document = editor.session.document();
  setVisible(std::ranges::any_of(editor.session.selection().ordered,
                                 [&](const auto& id) { return vecto::core::bone_of(document, id) != nullptr; }));
}

}  // namespace vecto_desktop
