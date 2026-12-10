#include "material_menu_actions.hpp"
#include "material_controls.hpp"
#include "attribute_tooltips.hpp"
#include "product_dialog.hpp"
#include "../field_menu_command.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "ui_icons.hpp"
#include "node_fx_controls.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/material_object_surface.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtGui/QActionGroup>
#include <QtWidgets/QScrollArea>
#include <algorithm>
namespace vecto::ui::windows {
void add_material_tag_action(QMenu& menu,core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed) {
  auto* action=menu.addAction("Material");action->setObjectName("surface_material_tag.add");
  menu.setToolTipsVisible(true);action->setToolTip(attribute_tooltip("surface_material_tag.add"));
  QObject::connect(action,&QAction::triggered,action,[&editor,changed,failed] {
    const auto owners=editor.session.selection().ordered;
    const auto result=editor.materials.assign(owners);
    if(!result.ok)failed(QString::fromStdString(result.message));
    else {
      std::vector<core::Uuid> tags;
      for(const auto& tag:editor.session.document().surface_materials.all().tags)
        if(!tag.slot && std::ranges::find(owners,tag.owner)!=owners.end())tags.push_back(tag.id);
      (void)editor.constraints.select_tags(tags);changed();
    }
  });
}
void MaterialControls::report(const core::ActionResult& result) {
  if(!result.ok)failed_(QString::fromStdString(result.message));else changed_();
}
QWidget* MaterialControls::create_rail(QWidget* parent) {
  auto* rail=new QWidget(parent);
  rail->setObjectName(QStringLiteral("MaterialRail"));
  auto* row=new QHBoxLayout(rail);
  row->setContentsMargins(4,4,4,2);
  row->setSpacing(2);
  const auto button=[&](QStringView icon,const char* help,std::function<void()> command) {
    auto* result=new QToolButton(rail);
    result->setAutoRaise(true);
    result->setObjectName(QString::fromLatin1(help));
    set_icon_button(result,icon,attribute_tooltip(help),{16,16});
    QObject::connect(result,&QToolButton::clicked,rail,[this,command=std::move(command)] {
      gesture_.commit();
      command();
    });
    row->addWidget(result);
    return result;
  };
  button(u"plus","surface_material.create",[this]{report(editor_.materials.create("Material"));});
  rail_.apply=button(u"paintbrush","surface_material.apply",[this] {
    if(picked_.size()==1)apply(picked_.front());
  });
  rail_.duplicate=button(u"copy","surface_material.duplicate",[this] {
    const auto picked=picked_surfaces();
    if(picked.size()==1)report(editor_.materials.duplicate(picked.front()));
  });
  rail_.rename=button(u"pencil","surface_material.rename",[this] {
    const auto picked=picked_surfaces();
    if(picked.size()!=1)return;
    const auto id=picked.front();
    const auto* item=editor_.session.document().surface_materials.find(id);
    if(!item)return;
    if(const auto name=prompt_text(panel_,"Rename Material","Name",QString::fromStdString(item->name)))
      report(editor_.materials.rename(id,name->trimmed().toStdString()));
  });
  rail_.select_users=button(u"mouse-pointer-2","surface_material.select_users",[this] {
    if(const auto picked=picked_surfaces();!picked.empty())report(editor_.materials.select_users(picked));
  });
  row->addStretch(1);
  rail_.remove=button(u"trash-2","surface_material.delete",[this] {
    if(const auto picked=picked_surfaces();!picked.empty())report(editor_.materials.erase(picked));
  });
  sync_rail();
  return rail;
}
void MaterialControls::open_graph(const core::Uuid& id) {
  // Show the Material's graph in the Node Graph, opening the panel if closed.
  if(!node_graph_navigation())return;
  if(const auto ref=material_graph_ref(editor_.session.document(),id))
    node_graph_navigation()(*ref,std::nullopt);
}
std::vector<core::Uuid> MaterialControls::picked_surfaces() const {
  std::vector<core::Uuid> result;
  for(const auto& id:picked_)
    if(editor_.session.document().surface_materials.find(id))result.push_back(id);
  return result;
}
std::vector<core::Uuid> MaterialControls::apply_targets() const {
  const auto& doc=editor_.session.document();
  std::vector<core::Uuid> result;
  for(const auto& id:editor_.session.selection().ordered)
    if(doc.contains_node(id) && !core::is_material(doc,id))result.push_back(id);
  return result;
}
void MaterialControls::apply(const core::Uuid& material) {
  const auto targets=apply_targets();
  const auto& doc=editor_.session.document();
  if(targets.empty() || !(core::material_link_target(doc,material) || core::is_material(doc,material)))return;
  // assign replaces an existing All Slots Material tag on the object.
  report(editor_.materials.assign(targets,material));
}
void MaterialControls::sync_rail() {
  const auto picked=picked_surfaces();
  const bool one=picked.size()==1;
  const bool any=!picked.empty();
  if(rail_.apply)rail_.apply->setEnabled(picked_.size()==1 &&
      (core::material_link_target(editor_.session.document(),picked_.front()) || core::is_material(editor_.session.document(),picked_.front())) && !apply_targets().empty());
  if(rail_.duplicate)rail_.duplicate->setEnabled(one);
  if(rail_.rename)rail_.rename->setEnabled(one);
  if(rail_.select_users)rail_.select_users->setEnabled(any);
  if(rail_.remove)rail_.remove->setEnabled(any);
}
void MaterialControls::context(const core::Uuid& id,QPoint point) {
  QMenu menu(panel_);menu.setObjectName("MaterialContextMenu");menu.setToolTipsVisible(true);
  auto* view=menu.addMenu("View");view->setToolTipsVisible(true);auto* views=new QActionGroup(&menu);
  for(const auto& [label,list]:{std::pair{"Grid",false},std::pair{"List",true}}) {
    auto* action=view->addAction(label);action->setCheckable(true);action->setChecked(list_view_==list);views->addAction(action);
    action->setToolTip(attribute_tooltip("surface_material.view"));
    QObject::connect(action,&QAction::triggered,panel_,[this,list]{list_view_=list;refresh();});
  }
  const auto add=[&](const char* label,const char* help,bool enabled,std::function<void()> command) {
    auto* action=menu.addAction(label);action->setObjectName(help);action->setEnabled(enabled);
    action->setToolTip(attribute_tooltip(help));
    QObject::connect(action,&QAction::triggered,panel_,[this,command=std::move(command)] {
      ui::run_field_menu_command(panel_,panel_,command);
    });
  };
  add("New Material","surface_material.create",true,[this]{report(editor_.materials.create("Material"));});
  const auto* material=editor_.session.document().surface_materials.find(id);
  const auto picked=picked_surfaces();
  const auto targets=std::ranges::find(picked,id)!=picked.end()?picked:std::vector{id};
  add("Apply","surface_material.apply",
      (core::material_link_target(editor_.session.document(),id) || core::is_material(editor_.session.document(),id)) && !apply_targets().empty(),
      [this,id]{apply(id);});
  add("Duplicate","surface_material.duplicate",material,[this,id]{report(editor_.materials.duplicate(id));});
  add("Rename…","surface_material.rename",material,[this,id] {
    const auto* item=editor_.session.document().surface_materials.find(id);if(!item)return;
    if(const auto name=prompt_text(panel_,"Rename Material","Name",QString::fromStdString(item->name)))
      report(editor_.materials.rename(id,name->trimmed().toStdString()));
  });
  add("Delete","surface_material.delete",material,[this,targets]{report(editor_.materials.erase(targets));});
  add("Delete Unused","surface_material.delete_unused",true,[this]{report(editor_.materials.delete_unused());});
  const bool imported=material && std::ranges::all_of(targets,[this](const auto& target) {
    const auto* item=editor_.session.document().surface_materials.find(target);
    return item && !item->reference.empty();
  });
  add("Reset to Imported","surface_material.reset_imported",imported,[this,targets]{report(editor_.materials.reset_imported(targets));});
  add("Select Users","surface_material.select_users",material,[this,targets]{report(editor_.materials.select_users(targets));});
  menu.exec(point);
}
}
