#include "inspector_refresh.hpp"
#include "composition_controls.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "mixed_value_widgets.hpp"
#include "collapsible_attribute_section.hpp"

namespace vecto::ui::windows {

CompositionControls::CompositionControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
    std::function<void(QString)> error,
    std::function<void(const core::Uuid&)> frame_source)
  : editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)), error_(std::move(error)), frame_source_(std::move(frame_source)) {
  setObjectName("ArtboardInstanceProperties");
  auto* layout=new QVBoxLayout(this); layout->setContentsMargins(2,2,2,2); layout->setSpacing(6);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Source"),this));
  layout->addWidget(new QLabel("Source Artboard",this)); source_=new QComboBox(this); source_->setObjectName("composition.source");
  source_->setAccessibleName("Source Artboard"); source_->setPlaceholderText(QStringLiteral("—")); layout->addWidget(source_);
  auto* commands=new QHBoxLayout;commands->setContentsMargins(0,0,0,0);layout->addLayout(commands);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Timing"),this));
  time_=new QLabel(this);time_->setObjectName("composition.mappedTime");time_->setWordWrap(true);
  connect(source_,&QComboBox::currentIndexChanged,this,[this](int i) {
    if (refreshing_ || i<0) return; finish();
    done(editor_.artboards.set_composition_sources(placements(),core::Uuid{source_->itemData(i).toString().toStdString()}));
  });
  for (std::size_t i=0;i<core::kCompositionNumbers.size();++i) {
    const auto& p=core::kCompositionNumbers[i]; const std::string id(p.id);
    auto* field=ui::make_numeric_field(QString::fromUtf8(p.label.data(),int(p.label.size())),core::ArtboardCompositionIntent{}.*p.member,
        {.object_name=QString::fromStdString(id),.minimum=p.low,.maximum=p.high,.decimals=4,.step=p.step},this);
    auto* number=field->editor(); numbers_[i]=number;
    (void)bindings_.leading(editor_,number,{.animatable=true,.property=id},changed_,error_,this);
    connect(number,&QDoubleSpinBox::valueChanged,this,[this,id](double value){submit(id,value,false);});
    connect(number,&QDoubleSpinBox::editingFinished,this,[this]{finish();});
    number->setEditingCanceledCallback([this]{gesture_.cancel();});
    layout->addWidget(field);
  }
  // kCompositionNumbers: in, out, offset, speed, hold.
  pair_property_rows(layout,numbers_[0]->parentWidget(),numbers_[1]->parentWidget());
  pair_property_rows(layout,numbers_[2]->parentWidget(),numbers_[3]->parentWidget());
  auto* hold=numbers_[4]->parentWidget();layout->removeWidget(hold);
  mode_=new QComboBox(this); mode_->setObjectName("composition.playback"); mode_->setAccessibleName("Playback outside source range");
  mode_->addItems({"Transparent","Hold Frame","Hold Ends","Loop"});
  mode_->setPlaceholderText(QStringLiteral("—"));
  bind_property_default(mode_,std::string(core::kCompositionPlaybackNames[0]),[this](std::string v){submit("composition.playback",v,true);});
  (void)bindings_.leading(editor_,mode_,{.animatable=true,.property="composition.playback"},changed_,error_,this);
  connect(mode_,&QComboBox::currentIndexChanged,this,[this](int i){if(i>=0)submit("composition.playback",std::string(core::kCompositionPlaybackNames[std::size_t(i)]),true);});
  auto* mode_label=new QLabel(QStringLiteral("Outside Range"),this);mode_label->setBuddy(mode_);
  auto* mode_row=new QHBoxLayout;mode_row->setContentsMargins(0,0,0,0);mode_row->addWidget(mode_label);mode_row->addWidget(mode_,1);
  layout->addLayout(mode_row);layout->addWidget(hold);layout->addWidget(time_);
  // Source options are low-frequency; they are built inside a closed fold.
  QWidget* options{};QVBoxLayout* option_rows{};
  auto* fold=new CollapsibleAttributeSection(QStringLiteral("Source Options"),[&](QWidget* section){
    options=new QWidget(section);option_rows=new QVBoxLayout(options);
    option_rows->setContentsMargins(0,0,0,0);option_rows->setSpacing(4);return options;
  },this);
  fold->setObjectName(QStringLiteral("compositionSourceOptions"));fold->setDefaultExpanded(false);
  for (std::size_t i=0;i<flags_.size();++i) {
    const std::string id=i ? "composition.preserve_frame_rate" : "composition.ignore_background";
    auto* field=new MixedStateCheckBox(i ? "Preserve Source Frame Rate" : "Ignore Source Background",options,false); flags_[i]=field;
    field->setObjectName(QString::fromStdString(id)); field->setAccessibleName(field->text());
    (void)bindings_.leading(editor_,field,{.animatable=true,.property=id},changed_,error_,this);
    connect(field,&QCheckBox::checkStateChanged,this,[this,id](Qt::CheckState state){if(state!=Qt::PartiallyChecked)submit(id,state==Qt::Checked,true);});
    option_rows->addWidget(field);
  }
  layout->addWidget(fold);
  for (const bool unique : {false,true}) {
    auto* button=new QPushButton(unique ? "Make Unique" : "Open Artboard",this); commands_.push_back(button); commands->addWidget(button);
    connect(button,&QPushButton::clicked,this,[this,unique]{
      finish();const auto ids=placements();if(ids.size()!=1)return;
      const auto result=unique ? editor_.artboards.make_artboard_unique(ids[0]) : editor_.artboards.open_artboard(ids[0]);
      if(result.ok&&!unique&&frame_source_)frame_source_(editor_.session.active_artboard_id());done(result);
    });
  }
  commands->addStretch(1);
  layout->addStretch(1);
}

void CompositionControls::refresh() {
  refreshing_=true; const auto properties=editor_.properties.common_properties(); const auto ids=placements();
  const auto value=[&](std::string_view id)->const core::PropertyDescriptor* { const auto it=std::ranges::find(properties,id,&core::PropertyDescriptor::id);return it==properties.end()?nullptr:&*it; };
  for(std::size_t i=0;i<numbers_.size();++i) if(const auto* p=value(core::kCompositionNumbers[i].id);p&&!InspectorRefresh::preserve_pending_input(numbers_[i], editor_)) {
    const QSignalBlocker blocker(numbers_[i]); set_numeric_mixed(*numbers_[i],p->mixed,p->common_value?std::optional{std::get<double>(*p->common_value)}:std::nullopt);
  }
  { const QSignalBlocker blocker(mode_); int index=-1;
    if(const auto* p=value("composition.playback");p&&!p->mixed&&p->common_value) { const auto& name=std::get<std::string>(*p->common_value);
      const auto it=std::ranges::find(core::kCompositionPlaybackNames,name);if(it!=core::kCompositionPlaybackNames.end())index=int(it-core::kCompositionPlaybackNames.begin()); }
    mode_->setCurrentIndex(index);
  }
  for(std::size_t i=0;i<flags_.size();++i) if(const auto* p=value(i?"composition.preserve_frame_rate":"composition.ignore_background")) {
    const QSignalBlocker blocker(flags_[i]); flags_[i]->setCheckState(p->mixed||!p->common_value?Qt::PartiallyChecked:std::get<bool>(*p->common_value)?Qt::Checked:Qt::Unchecked);
  }
  { const QSignalBlocker blocker(source_); QStringList names,ids_text;
    for(const auto& board:editor_.session.document().artboards()){names.push_back(QString::fromStdString(board.name));ids_text.push_back(QString::fromStdString(board.id.text()));}
    if(names!=source_names_||ids_text!=source_ids_){source_names_=names;source_ids_=ids_text;source_->clear();for(int i=0;i<names.size();++i)source_->addItem(names[i],ids_text[i]);}
    std::optional<core::Uuid> source;bool mixed{};
    for(const auto& id:ids){const auto next=editor_.session.document().find_group(id)->composition->source;if(source&&*source!=next)mixed=true;source=next;}
    source_->setCurrentIndex(source&&!mixed?source_->findData(QString::fromStdString(source->text())):-1);
  }
  for(auto* button:commands_)button->setEnabled(ids.size()==1);
  time_->clear();
  if(ids.size()==1) {
    const auto* group=editor_.session.displayed_document().find_group(ids[0]);
    const auto* parent=editor_.session.document().owning_artboard(ids[0]);
    const auto* source=editor_.session.document().find_artboard(group->composition->source);
    if(parent&&source) {
      const auto& c=*group->composition;const auto seconds=editor_.timeline.current_frame()/parent->timeline.fps;
      const auto elapsed=core::composition_elapsed_seconds(editor_.session.document(),ids[0],c.in_seconds,seconds,c.speed);
      const auto mapped=core::composition_source_seconds(c,seconds,source->timeline.playback_start,source->timeline.playback_end,source->timeline.fps,elapsed);
      time_->setText(QStringLiteral("Parent %1: %2 f (%3 fps)\nSource time: %4").arg(QString::fromStdString(parent->name))
          .arg(double(editor_.timeline.current_frame()),0,'g',7).arg(parent->timeline.fps,0,'g',6)
          .arg(mapped?QStringLiteral("%1 f (%2 fps)").arg(*mapped*source->timeline.fps,0,'g',7).arg(source->timeline.fps,0,'g',6):QStringLiteral("Outside range — transparent")));
    }
  }
  bindings_.refresh();refreshing_=false;
}

std::vector<core::Uuid> CompositionControls::placements() const {std::vector<core::Uuid> result;for(const auto& id:editor_.session.inspected_selection().ordered)if(const auto* g=editor_.session.document().find_group(id);g&&g->composition)result.push_back(id);return result;}

void CompositionControls::done(const core::ActionResult& result) {if(!result.ok)error_(QString::fromStdString(result.message));changed_();refresh();}

void CompositionControls::submit(std::string property,core::PropertyValue value,bool commit) {
  if(refreshing_||(!gesture_&&editor_.session.transaction_active())||!gesture_.begin("Edit Artboard Instance")||
     !gesture_.check(editor_.properties.stream_properties({{std::move(property),std::move(value)}})))return;
  if(commit)finish();else {refresh();preview_();}
}

void CompositionControls::finish() {gesture_.commit();}

}  // namespace vecto::ui::windows
