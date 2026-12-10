#include "hinge_controls.hpp"
#include "attribute_group_header.hpp"
#include "vecto/core/physics_commands.hpp"

namespace vecto::ui::windows {

HingeControls::HingeControls(core::EditorServices& editor,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* parent,
    std::function<std::optional<core::Uuid>(QPoint)> object_at_global)
  :QWidget(parent),editor_(editor),changed_(std::move(changed)),failed_(std::move(failed)) {
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(4,4,4,4);layout->setSpacing(4);
  layout->setAlignment(Qt::AlignTop);
  auto* heading=new QLabel(QStringLiteral("Physics constraint · editable source attachments"),this);layout->addWidget(heading);
  clone_=new CloneHingeControls(editor_,changed_,failed_,object_at_global,this);layout->addWidget(clone_);
  endpoint_section_=new QWidget(this);auto* endpointLayout=new QVBoxLayout(endpoint_section_);
  endpointLayout->setContentsMargins(0,0,0,0);layout->addWidget(endpoint_section_);
  { auto* layout=endpointLayout;
  for(int i=0;i<2;++i) {
    const QString label=i?QStringLiteral("Endpoint B"):QStringLiteral("Endpoint A");
    layout->addWidget(new AttributeGroupTitle(label,endpoint_section_));
    auto& object=objects_[i];
    object=new ObjectReferencePicker({
        [this,i](auto id){pickObject(i,id);},
        [this](const auto& id){return QString::fromStdString(std::string(editor_.session.document().name_of(id)));},
        object_at_global},this);
    object->setObjectName(QStringLiteral("hinge.object.%1").arg(i));
    object->setLabels(label+" object","World","Drop an object, or pick from the canvas or Object Manager",
        "Clear object and use World at the attachment position");
    auto* objectRow=new QHBoxLayout;objectRow->addWidget(new QLabel("Object",this));
    objectRow->addWidget(object,1);layout->addLayout(objectRow);
    auto& location=locations_[i];
    location=new ObjectReferencePicker({
        [this,i](auto id){pickLocation(i,id);},
        [this,i](const auto& id){
          if(findNull(i,id))return QString::fromStdString(std::string(editor_.session.document().name_of(id)));
          const auto* tag=findTag(i,id);
          if(!tag)return QString{};
          return QString::fromStdString(tag->name)+(tag->members.size()==1?QStringLiteral(" (1 point)"):
              QStringLiteral(" (%1 points, average)").arg(tag->members.size()));
        },{},
        [this,i](const QMimeData* mime)->std::optional<core::Uuid>{
          if(const auto id=object_reference_from_mime(mime);id&&findNull(i,*id))return id;
          if(!mime||!mime->hasFormat(kHingeTagMime))return {};
          const auto parts=QString::fromUtf8(mime->data(kHingeTagMime)).split('|');
          const auto* e=endpoint(i);
          if(parts.size()!=2||!e||!e->owner||parts[0]!=QString::fromStdString(e->owner->text()))return {};
          const core::Uuid id{parts[1].toStdString()};return findTag(i,id)?std::optional{id}:std::nullopt;
        },
        [this,i](const QModelIndex& item)->std::optional<core::Uuid>{
          if(item.isValid()) {
            const auto role=item.data(Qt::UserRole+1).toString()=="attachment-tag"?Qt::UserRole+2:Qt::UserRole;
            const core::Uuid id{item.data(role).toString().toStdString()};if(findNull(i,id))return id;
          }
          if(!item.isValid()||item.data(Qt::UserRole+1).toString()!="point-selection-tag")return {};
          const core::Uuid id{item.data(Qt::UserRole).toString().toStdString()};
          return findTag(i,id)?std::optional{id}:std::nullopt;
        }},this);
    location->setObjectName(QStringLiteral("hinge.location.%1").arg(i));
    location->setLabels(label+" attachment location","Pivot","Drop or pick a child null or selection set from this object's Object Manager rows",
        "Clear location and use the object pivot");
    location_rows_[i]=new QWidget(this);auto* locationRow=new QHBoxLayout(location_rows_[i]);
    locationRow->setContentsMargins(0,0,0,0);locationRow->addWidget(new QLabel("Location",this));
    locationRow->addWidget(location,1);layout->addWidget(location_rows_[i]);
    for(int axis=0;axis<2;++axis) {
      const int slot=i*2+axis;
      numbers_[slot]=number(layout,QStringLiteral("hinge.offset.%1").arg(slot),axis?QStringLiteral("Offset Y"):QStringLiteral("Offset X"),-1e6,1e6,0);
      connect(numbers_[slot],&QDoubleSpinBox::valueChanged,this,[this,i,axis](double value){
        if(!start())return;
        preview(editor_.physics.edit_physics_constraints([&](auto& c){auto& e=i?c.b:c.a;(axis?e.offset.y:e.offset.x)=value;}));
      });
    }
  }
  }
  pair_property_rows(endpointLayout, numbers_[0]->parentWidget(), numbers_[1]->parentWidget());
  pair_property_rows(endpointLayout, numbers_[2]->parentWidget(), numbers_[3]->parentWidget());
  // The kind's heading and its stops flag go here once the flags exist.
  const int stops_at=layout->count();
  for(int i=0;i<2;++i) {
    numbers_[4+i]=number(layout,i?"hinge.upper_angle":"hinge.lower_angle",i?"Upper stop (°)":"Lower stop (°)",-178,178,i?90:-90);
    connect(numbers_[4+i],&QDoubleSpinBox::valueChanged,this,[this,i](double value){
      if(!start())return;
      preview(editor_.physics.edit_physics_constraints([&](auto& c){(i?c.upper_angle:c.lower_angle)=value;}));
    });
  }
  pair_property_rows(layout, numbers_[4]->parentWidget(), numbers_[5]->parentWidget());
  guide_=new ConstraintGuideControls(editor_,changed_,failed_,this);layout->addWidget(guide_);
  motor_=new ConstraintMotorControls(editor_,changed_,failed_,this);layout->addWidget(motor_);
  connection_=new ConstraintConnectionControls(editor_,changed_,failed_,this);layout->addWidget(connection_);
  const std::array flags{std::pair{"Constraint enabled",static_cast<bool core::PhysicsConstraintIntent::*>(&core::PhysicsConstraintIntent::enabled)},
      std::pair{"Angular stops",&core::PhysicsConstraintIntent::limits_enabled},
      std::pair{"Connected bodies collide",&core::PhysicsConstraintIntent::collide_connected}};
  for(const auto& [label,member]:flags) {
    auto* box=new MixedStateCheckBox(QString::fromUtf8(label),this);box->setAccessibleName(box->text());
    if(member==&core::PhysicsConstraintIntent::limits_enabled)layout->insertWidget(stops_at,box);
    else layout->addWidget(box);
    flags_.push_back({box,member});
    bind_check_default(box, core::PhysicsConstraintIntent{}.*member);
    connect(box,&QCheckBox::clicked,this,[this,member](bool value){
      if(!refreshing_)finish(editor_.physics.edit_physics_constraints([&](auto& c){c.*member=value;}));
    });
  }
  pair_property_rows(layout,flags_[0].first,flags_[2].first);
  body_title_=new AttributeGroupTitle(QStringLiteral("Constraint"),this);layout->insertWidget(stops_at,body_title_);
  auto* align=new QPushButton(QStringLiteral("Use A as common pivot"),this);
  align_=align;
  align->setObjectName(QStringLiteral("hinge.align"));align->setAccessibleName(align->text());
  layout->insertWidget(layout->indexOf(endpoint_section_)+1,align,0,Qt::AlignLeft);
  connect(align,&QPushButton::clicked,this,[this]{finish(editor_.physics.align_hinge_pivots());});
  status_=new QLabel(this);status_->setWordWrap(true);status_->setObjectName(QStringLiteral("hinge.status"));
  status_->setAccessibleName(QStringLiteral("Hinge endpoint diagnostics"));layout->addWidget(status_);
  refresh();
}

void HingeControls::refresh() {
  if(gesture_)return;
  refreshing_=true;std::vector<const core::PhysicsConstraintIntent*> hinges;
  for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* c=editor_.session.document().physics.find_physics_constraint(id))hinges.push_back(c);
  setVisible(!hinges.empty());
  if(hinges.empty()){refreshing_=false;return;}
  const bool single=hinges.size()==1;
  const auto* first=hinges.front();
  const bool same=std::ranges::all_of(hinges,[&](const auto* c){return c->settings.kind==first->settings.kind;});
  const bool isHinge=same&&first->settings.kind==core::ConstraintKind::hinge;
  const bool isTarget=same&&first->settings.kind==core::ConstraintKind::target_spring;
  const bool isSlider=same&&(first->settings.kind==core::ConstraintKind::slider||first->settings.kind==core::ConstraintKind::suspension);
  if(same) {
    using K=core::ConstraintKind;
    const auto kind=first->settings.kind;
    const QString title=kind==K::hinge?"Stops":kind==K::distance?"Distance":kind==K::spring?"Spring":kind==K::tether?"Tether":
        kind==K::slider?"Guide":kind==K::weld?"Compliance":kind==K::suspension?"Suspension":kind==K::target_spring?"Target":"Constraint";
    body_title_->setText(title.toUpper());body_title_->setAccessibleName(title);
  }
  body_title_->setVisible(same);
  guide_->refresh();motor_->refresh();connection_->refresh();
  for(int i=4;i<6;++i)numbers_[i]->parentWidget()->setVisible(isHinge);
  flags_[1].first->setVisible(isHinge||isSlider);
  flags_[2].first->setVisible(!isTarget);
  flags_[1].first->setText(isSlider?"Translation stops":"Angular stops");
  const auto eligible=std::ranges::count_if(hinges,[&](const auto* c){return !editor_.session.document().effective_lock(c->id,core::LockScope::transform);});
  clone_->refresh(*first,single,eligible!=0);endpoint_section_->setVisible(!first->cloner);align_->setVisible(!first->cloner&&isHinge);
  for(int i=0;i<2;++i) {
    const auto& e=i?first->b:first->a;
    objects_[i]->setReference(e.owner);objects_[i]->setMixed(!single);
    objects_[i]->setEnabled(single&&eligible);
    if(i&&isTarget)objects_[i]->setEnabled(false);
    locations_[i]->setReference(e.tag?e.tag:e.location);locations_[i]->setMixed(!single);
    location_rows_[i]->setVisible(!single||e.owner.has_value());
    locations_[i]->setEnabled(single&&eligible&&e.owner.has_value());
  }
  const auto value=[](const auto& c,int index){
    if(index>=4)return index==4?c.lower_angle:c.upper_angle;
    const auto& e=index<2?c.a:c.b;return index%2?e.offset.y:e.offset.x;
  };
  for(int i=0;i<6;++i) {
    if(const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id()))
      numbers_[i]->setLengthUnit(i<4?std::optional{board->settings.unit}:std::nullopt);
    const bool mixed=std::ranges::any_of(hinges,[&](const auto* c){return value(*c,i)!=value(*first,i);});
    set_numeric_mixed(*numbers_[i],mixed,mixed?std::nullopt:std::optional{value(*first,i)});
    numbers_[i]->setEnabled(eligible!=0);
    if(i==2||i==3)numbers_[i]->parentWidget()->setVisible(!isTarget);
  }
  for(const auto& [box,member]:flags_) {
    const bool mixed=std::ranges::any_of(hinges,[&](const auto* c){return c->*member!=first->*member;});
    box->setCheckState(mixed?Qt::PartiallyChecked:first->*member?Qt::Checked:Qt::Unchecked);
    box->setEnabled(eligible!=0);
  }
  QString diagnostic;
  if(first->a.external)diagnostic+="A retains an external body reference. ";
  if(first->b.external)diagnostic+="B retains an external body reference. ";
  const auto* board=editor_.session.document().owning_artboard(first->id);
  if(board&&!first->cloner) {
    const auto* world=editor_.session.document().physics.physics_world(board->id);
    const auto source=core::sampled_document_at_frame(editor_.session.document(),world?world->start_frame:0,0,{});
    for(int i=0;i<2;++i) {
      std::string reason;const auto p=core::resolve_attachment(source,board->id,i?first->b:first->a,reason);
      diagnostic+=(i?"B: ":"A: ")+(p?QStringLiteral("(%1, %2) ").arg(p->x,0,'f',2).arg(p->y,0,'f',2):QString::fromStdString(reason)+" ");
    }
    core::PhysicsDefinition definition;definition.world.artboard=board->id;
    if(first->version<1||first->version>4)diagnostic+="Unsupported constraint version; disabled. ";
    if(first->a.owner==first->b.owner)diagnostic+="Same-body endpoints are invalid. ";
  }
  diagnostic+=QString::fromStdString(core::hinge_diagnostic(editor_.session.document(),*first));
  status_->setText(diagnostic);refreshing_=false;
}

bool HingeControls::findNull(int i,const core::Uuid& id) const {
  const auto* e=endpoint(i);const auto& doc=editor_.session.document();const auto* group=doc.find_group(id);
  if(!e||!e->owner||!group||!group->children.empty())return false;
  auto parent=group->parent;while(parent&&parent!=e->owner)parent=doc.parent_of(*parent);
  return parent.has_value();
}

const core::AttachmentReference* HingeControls::endpoint(int i) const {
  if(editor_.session.inspected_selection().ordered.size()!=1)return nullptr;
  const auto* c=editor_.session.document().physics.find_physics_constraint(editor_.session.inspected_selection().ordered.front());
  return c?(i?&c->b:&c->a):nullptr;
}

const core::PointSelectionTag* HingeControls::findTag(int i,const core::Uuid& id) const {
  const auto* e=endpoint(i);if(!e||!e->owner)return nullptr;
  const auto* path=editor_.session.document().find_path(*e->owner);if(!path)return nullptr;
  const auto tag=std::ranges::find(path->point_selection_tags,id,&core::PointSelectionTag::id);
  return tag==path->point_selection_tags.end()?nullptr:&*tag;
}

void HingeControls::pickObject(int i,std::optional<core::Uuid> id) {
  if(!endpoint(i))return;
  if(id&&!editor_.session.document().physics.rigid_body(*id)) {
    failed_("Choose an object with a Rigid Body tag");return;
  }
  core::Point position{};
  if(!id) {
    const auto& doc=editor_.session.document();
    const auto* board=doc.owning_artboard(editor_.session.inspected_selection().ordered.front());
    if(!board)return;
    const auto* world=doc.physics.physics_world(board->id);
    const auto source=core::sampled_document_at_frame(doc.physics.physics_source_document(),world?world->start_frame:0,0,{});
    std::string reason;const auto point=core::attachment_position(source,board->id,*endpoint(i),reason);
    if(!point){failed_(QString::fromStdString(reason));return;}position=*point;
  }
  finish(editor_.physics.edit_physics_constraints([&](auto& c){
    auto& e=i?c.b:c.a;e=core::AttachmentReference{};e.owner=id;e.offset=position;
  }));
}

void HingeControls::pickLocation(int i,std::optional<core::Uuid> id) {
  const auto* e=endpoint(i);if(!e||!e->owner||(id&&!findTag(i,*id)&&!findNull(i,*id)))return;
  finish(editor_.physics.edit_physics_constraints([&](auto& c){
    auto& ref=i?c.b:c.a;ref.tag.reset();ref.location.reset();
    if(id){if(findNull(i,*id))ref.location=id;else ref.tag=id;}
    ref.offset={};ref.use_object_pivot=true;
    ref.reduction=core::AttachmentReduction::centroid;
  }));
}

ui::ScrubbableDoubleSpinBox* HingeControls::number(QVBoxLayout* layout,QString id,QString label,double low,double high,double initial) {
  auto* row=ui::make_numeric_field(label,initial,{.object_name=id,.minimum=low,.maximum=high,.keyboard_tracking=false},this);
  layout->addWidget(row);auto* field=row->editor();
  field->setEditingCanceledCallback([this]{gesture_.cancel();});
  connect(field,&QDoubleSpinBox::editingFinished,this,[this]{gesture_.commit();});
  return field;
}

bool HingeControls::start() {return !refreshing_ && gesture_.begin("Hinge Attributes");}

void HingeControls::preview(const core::ActionResult& result) {if(!result.ok)failed_(QString::fromStdString(result.message));changed_();}

void HingeControls::finish(const core::ActionResult& result) {preview(result);refresh();}

}  // namespace vecto::ui::windows
