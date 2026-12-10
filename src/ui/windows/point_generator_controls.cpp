#include "point_generator_controls.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/published_frame.hpp"

namespace vecto::ui::windows {

PointGeneratorControls::PointGeneratorControls(core::EditorServices& editor,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* parent)
  :QWidget(parent),editor_(editor),changed_(std::move(changed)),failed_(std::move(failed)) {
  setObjectName("PointGeneratorControls");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(4,4,4,4);
  count_=new QLabel(this);count_->setObjectName("PointGeneratorOutputCount");layout->addWidget(count_);
  identities_=new PointIdentityControls(editor_,changed_,[this]{if(preview_)preview_();},failed_,this);
  layout->addWidget(identities_);
  shared_=new ClonerControls(editor_,changed_,[this]{if(preview_)preview_();},failed_,this,true);
  layout->addWidget(shared_,1);
  display_=new PointSourceDisplayControls(editor_,true,changed_,failed_,this);display_->hide();
  display_->set_preview([this]{if(preview_)preview_();});
  editable_=new QPushButton("Create Editable Point Cloud",this);editable_->setObjectName("CreateEditablePointCloud");layout->addWidget(editable_);
  connect(editable_,&QPushButton::clicked,this,[this]{if(editor_.session.inspected_selection().primary)finish(editor_.creation.create_editable_point_cloud(*editor_.session.inspected_selection().primary));});
  refresh();
}

QWidget* PointGeneratorControls::child_transforms_page() const {return shared_->child_transforms_page();}

QWidget* PointGeneratorControls::display_page() const {return display_;}

void PointGeneratorControls::set_preview(std::function<void()> preview) {preview_=std::move(preview);}

void PointGeneratorControls::refresh(bool node_tool_active) {
  identities_->refresh(node_tool_active);
  bool selected=false,locked=false;
  for(const auto& id:editor_.session.inspected_selection().ordered)if(editor_.session.document().find_point_generator(id)){selected=true;locked|=editor_.session.document().effective_lock(id,core::LockScope::transform);}
  setEnabled(selected&&!locked);display_->setEnabled(selected&&!locked);shared_->child_transforms_page()->setEnabled(selected&&!locked);shared_->refresh();
  display_->refresh();
  editable_->setEnabled(editor_.session.inspected_selection().ordered.size()==1&&!locked);count_->setText("Point Generator");count_->setToolTip({});
  if(editor_.session.inspected_selection().primary) {
    const auto found=editor_.frame.scene().point_sources.find(*editor_.session.inspected_selection().primary);
    if(found!=editor_.frame.scene().point_sources.end()) {
      count_->setText(QString("%1 evaluated points").arg(qulonglong(found->second->points.size())));
      if(found->second->warning)count_->setToolTip(QString::fromStdString(*found->second->warning));
    }
  }
}

void PointGeneratorControls::finish(const core::ActionResult& r) {if(!r.ok)failed_(QString::fromStdString(r.message));changed_();}

}  // namespace vecto::ui::windows
