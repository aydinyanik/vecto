#include "attachment_controls.hpp"
#include "attribute_group_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/attachment.hpp"

namespace vecto::ui::windows {

void populate_attachment_roles(QComboBox* field,const core::Document& doc,
    std::optional<core::Uuid> selected,bool mixed) {
  const QSignalBlocker blocker(field);field->clear();field->addItem("None",QString{});
  for(const auto& role:doc.attachments.attachment_roles()) {
    const auto name=QString::fromStdString(role.name);
    const auto duplicate=std::ranges::count(doc.attachments.attachment_roles(),role.name,&core::AttachmentRole::name)>1;
    field->addItem(duplicate?name+" ["+QString::fromStdString(role.id.text().substr(28))+ "]":name,QString::fromStdString(role.id.text()));
    field->setItemData(field->count()-1,QString::fromStdString(role.id.text()),Qt::ToolTipRole);
  }
  field->setCurrentIndex(mixed?-1:field->findData(selected?QString::fromStdString(selected->text()):QString{}));
  field->setPlaceholderText(QString(QChar(0x2014)));
}

std::optional<core::Uuid> selected_attachment_role(QComboBox* field) {
  const auto id=field->currentData().toString();return id.isEmpty()?std::nullopt:std::optional{core::Uuid{id.toStdString()}};
}

AttachmentControls::AttachmentControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,QWidget* parent)
  :QWidget(parent),editor_(editor),changed_(std::move(changed)),failed_(std::move(failed)) {
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(4,4,4,4);
  layout->setAlignment(Qt::AlignTop);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Attachment"),this));
  auto* role_label=new QLabel("Attachment role",this);
  role_=new QComboBox(this);role_->setObjectName("attachment.role");role_->setAccessibleName("Shared attachment role");role_label->setBuddy(role_);
  auto* role_row=new QHBoxLayout;role_row->setContentsMargins(0,0,0,0);role_row->addWidget(role_label);role_row->addWidget(role_,1);layout->addLayout(role_row);
  bind_property_reset(role_, [this] { finish(editor_.physics.assign_attachment_role({})); });
  connect(role_,&QComboBox::currentIndexChanged,this,[this](int i){if(!refreshing_&&i>=0)finish(editor_.physics.assign_attachment_role(selected_attachment_role(role_)));});
  auto* create=new QPushButton("New role...",this);create->setObjectName("attachment.new_role");layout->addWidget(create,0,Qt::AlignLeft);
  connect(create,&QPushButton::clicked,this,[this]{const auto name=prompt_text(this,"New shared attachment role","Role name",{},"Create").value_or(QString{});
    if(!name.trimmed().isEmpty())finish(editor_.physics.assign_attachment_role({},name.trimmed().toStdString()));});
  // The long placement choice keeps a full-width row under its caption.
  auto* placement_label=new QLabel("Placement relative to parent",this);layout->addWidget(placement_label);
  placement_=new QComboBox(this);placement_label->setBuddy(placement_);placement_->setObjectName("attachment.placement");placement_->setAccessibleName("Attachment placement");
  placement_->addItems({"Manual","Top left","Top center","Top right","Left center","Center","Right center","Bottom left","Bottom center","Bottom right"});layout->addWidget(placement_);
  bind_property_reset(placement_, [this] { finish(editor_.physics.set_attachment_placement(std::nullopt)); });
  connect(placement_,&QComboBox::currentIndexChanged,this,[this](int index){if(refreshing_||index<0)return;
    finish(editor_.physics.set_attachment_placement(index?std::optional{core::Point{double((index-1)%3)*.5,double((index-1)/3)*.5}}:std::nullopt));});
  refresh();
}

void AttachmentControls::refresh() {
  refreshing_=true;std::vector<const core::AttachmentTag*> tags;bool eligible=false,tagged=false;
  for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* group=editor_.session.document().find_group(id);group&&group->children.empty()) {
    tags.push_back(editor_.session.document().attachments.attachment_tag(id));eligible|=!editor_.session.document().effective_lock(id,core::LockScope::transform);tagged|=tags.back()!=nullptr;
  }
  setVisible(!tags.empty());if(tags.empty()){refreshing_=false;return;}
  const auto role=[](const auto* t){return t?std::optional{t->role}:std::nullopt;};
  populate_attachment_roles(role_,editor_.session.document(),role(tags.front()),std::ranges::any_of(tags,[&](const auto* t){return role(t)!=role(tags.front());}));role_->setEnabled(eligible);
  const auto placement=[](const auto* t){return t?t->parent_bounds:std::nullopt;};const auto p=placement(tags.front());
  const bool mixed=std::ranges::any_of(tags,[&](const auto* t){return placement(t)!=p;});
  placement_->setCurrentIndex(mixed?-1:p?1+int(p->x*2)+int(p->y*2)*3:0);placement_->setEnabled(eligible&&tagged);
  refreshing_=false;
}

void AttachmentControls::finish(const core::ActionResult& r) {if(!r.ok)failed_(QString::fromStdString(r.message));changed_();refresh();}

}  // namespace vecto::ui::windows
