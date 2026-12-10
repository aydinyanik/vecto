#include "hierarchy_particle_controls.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "hierarchy_tree_style.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QTreeView>

namespace vecto::ui::windows {
namespace {
core::CreationMode mode() {
  const auto keys=QApplication::keyboardModifiers();
  if(keys.testFlag(Qt::AltModifier))return core::CreationMode::parent;
  if(keys.testFlag(Qt::ControlModifier))return core::CreationMode::sibling;
  return core::CreationMode::child;
}
QString text(std::string_view value) {return QString::fromUtf8(value.data(),qsizetype(value.size()));}
}
void activate_particle_row(QTreeView& tree,const QModelIndex& index,int slot,core::EditorServices& editor,
                           const std::function<void()>& changed,const std::function<void(QString)>& failed) {
  const core::Uuid owner{index.data(Qt::UserRole+2).toString().toStdString()};
  const auto* group=editor.session.document().find_group(owner);
  if(!group || !group->particles_3d)return;
  const bool condition=group->particles_3d->role==core::Particle3DRole::condition;
  // Menu activation can synchronously refresh/delete this row. Queue the command on
  // the tree, which owns the row and outlives its replacement during selection sync.
  const auto run=[&editor,&tree,owner,changed,failed](std::function<core::ActionResult(core::CreationMode)> command) {
    const auto creation_mode=mode();
    QTimer::singleShot(0,&tree,[&editor,owner,changed,failed,command=std::move(command),creation_mode] {
      const auto previous=editor.session.selection();
      auto result=editor.session.set_selection(owner);
      if(result.ok)result=command(creation_mode);
      if(!result.ok) {
        (void)editor.session.set_selection(previous.ordered,previous.primary);
        failed(QString::fromStdString(result.message));
      }
      changed();
    });
  };
  if(index.data(Qt::UserRole+3).toBool()) {
    run([&editor](core::CreationMode insertion){return editor.creation.create_particles_3d(core::Particle3DRole::emitter,insertion);});
    return;
  }
  auto* row=new QMenu(&tree);row->setToolTipsVisible(true);
  row->setObjectName(QStringLiteral("ParticleHierarchy%1").arg(slot==0?"Behavior":slot==1?"Force":"Condition"));
  QObject::connect(row,&QMenu::aboutToHide,row,&QObject::deleteLater);
  const auto add_condition=[&](QMenu& menu) {
    for(std::size_t i=0;i<core::kParticle3DConditionProperties.size();++i) {
      auto label=text(core::kParticle3DConditionProperties[i]);label[0]=label[0].toUpper();
      if(i==0)label=QStringLiteral("Chance Only");
      auto* action=menu.addAction(label);
      action->setToolTip(attribute_tooltip(QStringLiteral("ParticleHierarchyCondition")));
      QObject::connect(action,&QAction::triggered,row,[run,&editor,i] {
        run([&editor,i](core::CreationMode insertion) {
          core::Particle3DIntent intent;intent.role=core::Particle3DRole::condition;
          intent.condition_property=static_cast<core::Particle3DConditionProperty>(i);
          if(intent.condition_property==core::Particle3DConditionProperty::collisions)intent.condition_value=0; // Collisions > 0.
          return editor.creation.create_node(core::NodeKind::group,insertion,core::ConstraintKind::hinge,
              nullptr,core::ForceKind::directional,false,nullptr,nullptr,nullptr,false,false,nullptr,nullptr,
              false,nullptr,nullptr,nullptr,false,&intent);
        });
      });
    }
  };
  if(slot==0) {
    auto* behaviors=row;
    for(const auto& info:core::kParticle3DRoles) {
      if(!core::particle_3d_operator(info.role) && info.role!=core::Particle3DRole::trail && info.role!=core::Particle3DRole::connect &&
          info.role!=core::Particle3DRole::kaleidoscope &&
          (condition || info.role!=core::Particle3DRole::group))continue;
      if(info.role==core::Particle3DRole::condition) {add_condition(*behaviors->addMenu(QStringLiteral("Condition")));continue;}
      auto* action=behaviors->addAction(text(info.name));action->setToolTip(attribute_tooltip(text(info.action)));
      QObject::connect(action,&QAction::triggered,row,[run,&editor,role=info.role] {
        run([&editor,role](core::CreationMode insertion){return editor.creation.create_particles_3d(role,insertion);});
      });
    }
  } else if(slot==1) {
      auto* forces=row;
      for(unsigned i=0;i<core::kForceKindCount;++i) {
        const auto kind=static_cast<core::ForceKind>(i);
        auto* action=forces->addAction(text(core::force_kind_name(kind)));
        action->setToolTip(attribute_tooltip(QStringLiteral("CreatePhysicsForce%1").arg(i)));
        QObject::connect(action,&QAction::triggered,row,[run,&editor,kind] {
          run([&editor,kind](core::CreationMode insertion){return editor.physics.create_force(kind,insertion);});
        });
      }
  } else if(condition) {
    add_condition(*row);
  }
  const auto rect=hierarchy_add_button_rect(tree.visualRect(index),
      hierarchy_control_x(kHierarchyNameLeft,index.data(kHierarchyDepthRole).toInt()),index.data(Qt::UserRole+4).toStringList(),slot,tree.font());
  row->popup(tree.viewport()->mapToGlobal(rect.bottomLeft()));

}
}
