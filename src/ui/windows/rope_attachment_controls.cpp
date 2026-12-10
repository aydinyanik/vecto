#include "rope_attachment_controls.hpp"
#include "vecto/core/physics_commands.hpp"

namespace vecto::ui::windows {

RopeAttachmentControls::RopeAttachmentControls(core::EditorServices& editor,std::function<void()> changed,
    std::function<void(QString)> failed,std::function<std::optional<core::Uuid>(QPoint)> object_at_global,
    QWidget* parent)
  :QWidget(parent),editor_(editor),changed_(changed),failed_(failed) {
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
  layout->addWidget(new QLabel("New body attachment",this));
  source_=setPicker(false);source_->setObjectName("rope.attachment.source");layout->addWidget(source_);
  object_=new ObjectReferencePicker({[this](auto id){
    if(id&&!editor_.session.document().physics.rigid_body(*id)){failed_("Choose a Rigid Body target");return;}
    target_=core::AttachmentReference{};target_.owner=id;object_->setReference(id);location_->setReference({});
  },[this](const auto& id){return QString::fromStdString(std::string(editor_.session.document().name_of(id)));},object_at_global},this);
  object_->setObjectName("rope.attachment.object");object_->setLabels("Rope target body","Choose body...","Pick or drop a Rigid Body","Clear target body");layout->addWidget(object_);
  location_=setPicker(true);location_->setObjectName("rope.attachment.location");layout->addWidget(location_);
  each_=new MixedStateCheckBox("Each member (capture separate body offsets)",this);each_->setObjectName("rope.attachment.each");each_->setAccessibleName(each_->text());layout->addWidget(each_);
  side_=new QComboBox(this);side_->addItems({"Both sides","Before","After"});side_->setObjectName("rope.attachment.side");side_->setAccessibleName("Attachment material side");layout->addWidget(side_);
  auto* add=new QPushButton("Attach Point Set to Body",this);add->setObjectName("rope.attachment.add");add->setAccessibleName(add->text());layout->addWidget(add);
  connect(add,&QPushButton::clicked,this,[this]{
    if(!source_tag_){failed_("Choose a source point set");return;}
    finish(editor_.physics.attach_rope(*source_tag_,target_,static_cast<core::RopeAttachmentSide>(side_->currentIndex()),each_->isChecked()));
  });
  rows_=new QVBoxLayout;layout->addLayout(rows_);
}

void RopeAttachmentControls::refresh() {
  if(gesture_)return;
  if(const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
    for(auto* field:findChildren<QDoubleSpinBox*>())
      if(auto* numeric=dynamic_cast<ui::ScrubbableDoubleSpinBox*>(field)) numeric->setLengthUnit(board->settings.unit);
  const auto* r=selected();setEnabled(r&&editor_.session.document().find_path(r->owner));
  setToolTip(r&&!editor_.session.document().find_path(r->owner)?"Body attachments require authored Curve anchors. Point Loom supports generated World pin sets.":"");
  const auto owner=r?std::optional{r->owner}:std::nullopt;
  if(owner!=owner_){owner_=owner;source_tag_.reset();target_={};source_->setReference({});object_->setReference({});location_->setReference({});}
  // Recreate rows only when their authored values, owning source or the
  // names/states their titles derive from changed, not on every edit.
  const auto values=r?r->attachments:std::vector<core::RopeAttachment>{};
  std::vector<QString> titles;titles.reserve(values.size());
  for(const auto& a:values) {
    const auto* tag=findTag(owner_,a.source_tag);
    QString title=tag?QString::fromStdString(tag->name):QStringLiteral("Missing source set (inactive)");
    title+=" → "+QString::fromStdString(std::string(editor_.session.document().name_of(*a.target.owner)));
    if(!editor_.session.document().object_of(*a.target.owner))title+=" (missing body, inactive)";
    title+=a.each_member?" · Each member":" · Single";
    title+=std::ranges::all_of(a.members,[](const auto& m){return !m.segment;})?" · Both sides":" · Captured incident side";
    title+=QStringLiteral(" · %1 captured point(s)").arg(a.members.size());
    if(a.target.external)title+=" · external reference";
    titles.push_back(std::move(title));
  }
  if(values==shown_&&rows_owner_==owner&&titles==shown_titles_)return;
  shown_=values;rows_owner_=owner;shown_titles_=titles;
  while(auto* item=rows_->takeAt(0)){if(item->widget()){item->widget()->hide();item->widget()->deleteLater();}delete item;}
  for(std::size_t index=0;index<values.size();++index) {
    const auto& a=values[index];
    auto* row=new QWidget(this);auto* layout=new QVBoxLayout(row);layout->setContentsMargins(0,6,0,6);rows_->addWidget(row);
    auto* label=new QLabel(titles[index],row);label->setWordWrap(true);layout->addWidget(label);
    for(int axis=0;axis<2;++axis) {
      const core::AttachmentReference defaults;
      auto* numeric=ui::make_numeric_field(axis?"Target offset Y":"Target offset X",axis?defaults.offset.y:defaults.offset.x,
          {.object_name=QStringLiteral("rope.attachment.offset.%1.%2").arg(QString::fromStdString(a.id.text())).arg(axis),
           .accessible_name=axis?"Attachment target local offset Y":"Attachment target local offset X",
           .minimum=-1e6,.maximum=1e6,.decimals=3,.step=1,.keyboard_tracking=false},row);layout->addWidget(numeric);
      auto* field=numeric->editor();
      if(const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id())) field->setLengthUnit(board->settings.unit);
      field->setValue(axis?a.target.offset.y:a.target.offset.x);
      connect(field,&QDoubleSpinBox::valueChanged,this,[this,id=a.id,axis](double value){
        if(!gesture_.begin("Rope attachment offset"))return;
        const auto result=editor_.physics.edit_ropes([&](auto& r){for(auto& a:r.attachments)if(a.id==id)(axis?a.target.offset.y:a.target.offset.x)=value;});
        if(!result.ok)failed_(QString::fromStdString(result.message));changed_();
      });
      connect(field,&QDoubleSpinBox::editingFinished,this,[this]{gesture_.commit();});
      field->setEditingCanceledCallback([this]{gesture_.cancel();});
    }
    auto* remove=new QPushButton("Remove Attachment",row);remove->setObjectName("rope.attachment.remove."+QString::fromStdString(a.id.text()));remove->setAccessibleName(remove->text());layout->addWidget(remove);
    connect(remove,&QPushButton::clicked,this,[this,id=a.id]{finish(editor_.physics.edit_ropes([&](auto& r){std::erase_if(r.attachments,[&](const auto& a){return a.id==id;});}));});
  }
}

const core::RopeIntent* RopeAttachmentControls::selected() const {const auto& s=editor_.session.inspected_selection().ordered;return s.size()==1?editor_.session.document().physics.rope(s[0]):nullptr;}

const core::PointSelectionTag* RopeAttachmentControls::findTag(std::optional<core::Uuid> owner,const core::Uuid& id) const {
  const auto* p=owner?editor_.session.document().find_path(*owner):nullptr;if(!p)return nullptr;
  const auto t=std::ranges::find(p->point_selection_tags,id,&core::PointSelectionTag::id);return t==p->point_selection_tags.end()?nullptr:&*t;
}

bool RopeAttachmentControls::targetNull(const core::Uuid& id) const {
  const auto& doc=editor_.session.document();const auto* group=doc.find_group(id);if(!target_.owner||!group||!group->children.empty())return false;
  auto parent=group->parent;while(parent&&parent!=target_.owner)parent=doc.parent_of(*parent);return parent.has_value();
}

ObjectReferencePicker* RopeAttachmentControls::setPicker(bool target) {
  auto* picker=new ObjectReferencePicker({[this,target](auto id){
    if(id&&!findTag(target?target_.owner:owner_,*id)&&!(target&&targetNull(*id)))return;
    if(target){target_.tag.reset();target_.location.reset();target_.offset={};if(id){if(targetNull(*id))target_.location=id;else target_.tag=id;}location_->setReference(id);}
    else {source_tag_=id;source_->setReference(id);}
  },[this,target](const auto& id){
    if(target&&targetNull(id))return QString::fromStdString(std::string(editor_.session.document().name_of(id)));
    const auto* tag=findTag(target?target_.owner:owner_,id);return tag?QStringLiteral("%1 (%2 points)").arg(QString::fromStdString(tag->name)).arg(tag->members.size()):QString{};
  },{},[this,target](const QMimeData* mime)->std::optional<core::Uuid>{
    if(target)if(const auto id=object_reference_from_mime(mime);id&&targetNull(*id))return id;
    if(!mime||!mime->hasFormat("application/x-vecto-point-tag-reference"))return {};
    const auto parts=QString::fromUtf8(mime->data("application/x-vecto-point-tag-reference")).split('|');const auto owner=target?target_.owner:owner_;
    if(parts.size()!=2||!owner||parts[0]!=QString::fromStdString(owner->text()))return {};
    const core::Uuid id{parts[1].toStdString()};return findTag(owner,id)?std::optional{id}:std::nullopt;
  },[this,target](const QModelIndex& item)->std::optional<core::Uuid>{
    if(!item.isValid())return {};const core::Uuid id{item.data(Qt::UserRole).toString().toStdString()};
    if(target&&targetNull(id))return id;
    return item.data(Qt::UserRole+1).toString()=="point-selection-tag"&&findTag(target?target_.owner:owner_,id)?std::optional{id}:std::nullopt;
  }},this);
  picker->setLabels(target?"Target location":"Rope source point set",target?"Object pivot":"Choose point set...",
    target?"Pick or drop a target selection set or child null":"Pick or drop this Rope's source point set",target?"Clear location and use target pivot":"Clear source set");return picker;
}

void RopeAttachmentControls::finish(const core::ActionResult& result) {if(!result.ok)failed_(QString::fromStdString(result.message));changed_();refresh();}

}  // namespace vecto::ui::windows
