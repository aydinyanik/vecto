#include "hsv_curve_graph.hpp"
#include "mixed_value_widgets.hpp"
#include "ui_theme_colors.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/action_result.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QMimeData>
#include <QtGui/QClipboard>
#include <QtWidgets/QApplication>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
HsvCurveGraph::HsvCurveGraph(core::EditorServices& editor,Targets targets,Apply apply,
    SplineProfileEditor::GestureCallbacks gestures,std::function<void()> changed,std::function<void()> previewed,
    std::function<void(QString)> failed,QWidget* parent)
    :QWidget(parent),editor_(editor),targets_(std::move(targets)),apply_(std::move(apply)),gestures_(std::move(gestures)),
     changed_(std::move(changed)),previewed_(std::move(previewed)),failed_(std::move(failed)) {
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  curve_=new SplineProfileEditor(editor_,SplineProfileEditor::Owner::effect,{},"HSV Range",{},-1,1,{},
      [this](auto) {refresh_coordinates();bindings_.refresh();},changed_,
      [this] {refresh_coordinates();bindings_.refresh();previewed_();},failed_,this,
      [this](const auto& points,bool) {return this->apply(points,false);},core::default_hsv_curve());
  curve_->setObjectName("HsvCurveGraph");curve_->setGestureCallbacks(gestures_);
  curve_->setWholeProfileApplyCallback([this](const auto& points,bool) {return this->apply(points,true);});
  curve_->setCurvePresentation(QPen(QColor("#E8B66E"),2),{},false,true);
  bindings_.leading(editor_,curve_,{.animatable=true,.label="HSV Range",.addresses=[this] {return addresses();},.compound=true},
      changed_,failed_,this);layout->addWidget(curve_);
  auto* coordinates=new QHBoxLayout;
  for (bool is_input:{true,false}) {
    auto* wrapper=ui::make_numeric_field(is_input?"Input":"Adjustment",0,
        {.accessible_name=is_input?"HSV Curve Point Input":"HSV Curve Point Adjustment",.minimum=-360,.maximum=360,.decimals=2,.step=1},this);
    auto* field=wrapper->editor();(is_input?input_:output_)=field;coordinates->addWidget(wrapper);
    field->setObjectName(is_input?"HsvCurvePointInput":"HsvCurvePointAdjustment");
    bindings_.leading(editor_,field,{.animatable=true,.addresses=[this,is_input] {return addresses(is_input?"position":"value");}},
        changed_,failed_,this);
    connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,is_input](double value) {
      if (refreshing_ || !gestures_.begin()) return;
      explicit_coordinate_=is_input;
      curve_->editSelectedPointCoordinate(is_input,value/(is_input?(channel_<3?360.0:100.0):output_scale()));
      explicit_coordinate_.reset();previewed_();
    });
    connect(field,&QDoubleSpinBox::editingFinished,this,[this] {gestures_.finish();});
    field->setEditingCanceledCallback([this] {gestures_.cancel();});
  }
  layout->addLayout(coordinates);
  auto* view_row=new QHBoxLayout;
  auto* rotation=ui::make_numeric_field("Hue Axis",0,{.accessible_name="Hue axis rotation (view only)",.minimum=0,.maximum=359,.decimals=1,.step=1},this);
  rotation_=rotation->editor();rotation_->setObjectName("HsvHueAxis");rotation_->setSuffix("°");view_row->addWidget(rotation);
  auto* width=ui::make_numeric_field("Range Width",30,{.accessible_name="Picked range width",.minimum=.2,.maximum=100,.decimals=1,.step=1},this);
  width_=width->editor();width_->setSuffix("%");view_row->addWidget(width);layout->addLayout(view_row);
  connect(rotation_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this] {refresh(channel_);});
  auto* tools=new QHBoxLayout;
  const auto button=[&](const char* label,std::function<void()> command) {
    auto* b=new QPushButton(label,this);tools->addWidget(b);connect(b,&QPushButton::clicked,this,std::move(command));return b;
  };
  button("Reset",[this] {curve_->editValue(core::default_hsv_curve(channel_));});
  button("Copy",[this] {
    QJsonArray points;for (const auto& p:curve_->profile()) points.append(QJsonArray{p.position,p.value,p.in_handle.x,p.in_handle.y,p.out_handle.x,p.out_handle.y,p.tangents_linked});
    auto* mime=new QMimeData;mime->setData("application/x-vecto-hsv-curve",QJsonDocument(points).toJson(QJsonDocument::Compact));QApplication::clipboard()->setMimeData(mime);
  });
  button("Paste",[this] {
    const auto data=QJsonDocument::fromJson(QApplication::clipboard()->mimeData()->data("application/x-vecto-hsv-curve"));
    if (!data.isArray() || data.array().size()<2 || data.array().size()>64) return;
    std::vector<core::SplineProfilePoint> points;
    for (const auto& value:data.array()) {const auto p=value.toArray();if(p.size()!=7 || !p[6].isBool()) return;
      for(int i=0;i<6;++i) if(!p[i].isDouble() || !std::isfinite(p[i].toDouble())) return;
      points.push_back({core::make_uuid_v7(),p[0].toDouble(),p[1].toDouble(),{p[2].toDouble(),p[3].toDouble()},{p[4].toDouble(),p[5].toDouble()},p[6].toBool()});}
    curve_->editValue(std::move(points));
  });
  auto* presets=new QComboBox(this);presets->addItems({"Preset…","Soft boost","Soft reduction","Protect shadows","Protect highlights"});
  tools->addWidget(presets);connect(presets,qOverload<int>(&QComboBox::activated),this,[this,presets](int index) {
    if (index<=0) return;
    auto points=core::hsv_curve_range(core::default_hsv_curve(channel_),index==3?.75:index==4?.25:.5,.45,channel_<3);
    for (auto& p:points) if (p.position>0 && p.position<1) p.value=(index==2?-.25:.25)*std::max(0.0,1.0-std::abs(p.position-(index==3?.75:index==4?.25:.5))/.225);
    curve_->editValue(std::move(points));presets->setCurrentIndex(0);
  });layout->addLayout(tools);
}
bool HsvCurveGraph::gestureActive() const {return curve_->gestureActive();}
double HsvCurveGraph::output_scale() const {
  const auto entries=targets_();return channel_==0?180.0:(channel_==2 || channel_==5) && !entries.empty() && entries.front().settings.exposure?4.0:100.0;
}
core::ActionResult HsvCurveGraph::apply(const std::vector<core::SplineProfilePoint>& points,bool whole) {
  const auto entries=targets_();if (entries.empty()) return {false,"No selected HSV Curves filter"};
  core::HsvCurveEdit edit{entries.front().selection.effect,channel_,points,whole,{}};
  if (explicit_coordinate_ && curve_->selected_point_ids().size()==1)
    edit.coordinate=std::pair{curve_->selected_point_ids().front(),std::string(*explicit_coordinate_?"position":"value")};
  return apply_(std::move(edit));
}
std::vector<core::AnimationPropertyAddress> HsvCurveGraph::addresses(std::string_view coordinate) const {
  std::vector<core::AnimationPropertyAddress> result;const auto entries=targets_();if (entries.empty()) return result;
  const auto& primary=entries.front().settings.curves[channel_];
  for (const auto& id:curve_->selected_point_ids()) {
    const auto found=std::ranges::find(primary,id,&core::SplineProfilePoint::id);if (found==primary.end()) continue;
    const auto index=std::size_t(found-primary.begin());
    for (const auto& target:entries) {
      const auto& points=target.settings.curves[channel_];
      const auto mapped=core::corresponding_profile_index(index,primary.size(),points.size());if (!mapped) return {};
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) { const auto m=channel_<3 && *mapped+1==points.size() && std::string_view(ID)=="value"?0:*mapped; if ((coordinate.empty() || coordinate==ID) && core::hsv_curve_field_used(channel_,ID,m,points.size())) result.push_back({target.selection.definition,core::effect_animation_property(target.selection.effect,core::hsv_curve_point_field(channel_,points[m].id,ID))}); }
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }return result;
}
void HsvCurveGraph::refresh(std::size_t channel) {
  if (gestureActive()) return;channel_=channel;const auto entries=targets_();if (entries.empty()) return;
  refreshing_=true;const auto& first=entries.front().settings.curves[channel_];curve_->setProfile(first);
  curve_->setDefaultValue(core::default_hsv_curve(channel_));
  auto count=first.size();bool mixed{},topology{};
  for (const auto& t:entries) {const auto& p=t.settings.curves[channel_];count=std::min(count,p.size());topology|=p.size()!=first.size();
    mixed|=!std::ranges::equal(first,p,[](const auto& a,const auto& b) {return a.position==b.position && a.value==b.value && a.in_handle==b.in_handle && a.out_handle==b.out_handle;});}
  curve_->setCorrespondingPointCount(count,topology);curve_->setProperty("vectoMixed",mixed);
  const bool hue=channel_<3;const bool brightness=channel_==2 || channel_==5;
  curve_->setRangePresentation(hue,hue?rotation_->value()/360:0,hue?"Input Hue (°)":channel_==3?"Input Linear Luminance (%)":"Input Saturation (%)",
      channel_==0?"Hue Offset (°)":brightness?(entries.front().settings.exposure?"Exposure (stops)":"HSV Value Offset (%)"):"Saturation Gain (%)",entries.front().settings.hue_range_shift/360);
  rotation_->parentWidget()->setVisible(hue);refreshing_=false;refresh_coordinates();bindings_.refresh();setHistogram(histogram_);
}
void HsvCurveGraph::refresh_coordinates() {
  const auto& points=curve_->profile();const auto ids=curve_->selected_point_ids();
  if (ids.size()!=1) {input_->setEnabled(false);output_->setEnabled(false);return;}
  const auto found=std::ranges::find(points,ids.front(),&core::SplineProfilePoint::id);if (found==points.end()) return;
  const auto index=std::size_t(found-points.begin());const auto entries=targets_();bool corresponding=true,mixed_x{},mixed_y{};
  for (const auto& t:entries) {const auto& p=t.settings.curves[channel_];const auto m=core::corresponding_profile_index(index,points.size(),p.size());
    if (!m) {corresponding=false;continue;}mixed_x|=p[*m].position!=found->position;mixed_y|=p[*m].value!=found->value;}
  refreshing_=true;const auto in_scale=channel_<3?360.0:100.0;const auto out_scale=output_scale();
  input_->setRange(0,in_scale);input_->setSuffix(channel_<3?"°":"%");output_->setRange(-out_scale,out_scale);
  output_->setSuffix(channel_==0?"°":out_scale==4?" stops":"%");
  set_numeric_mixed(*input_,mixed_x,found->position*in_scale);set_numeric_mixed(*output_,mixed_y,found->value*out_scale);
  input_->setEnabled(corresponding && index>0 && index+1<points.size());output_->setEnabled(corresponding);refreshing_=false;
}
void HsvCurveGraph::setHistogram(HistogramPresentation histogram) {
  histogram_=std::move(histogram);auto view=histogram_;const auto entries=targets_();
  if(channel_<3 && !entries.empty()) {view.rotation=(rotation_->value()+entries.front().settings.hue_range_shift)/360;view.rotation-=std::floor(view.rotation);}
  curve_->setHistogram(std::move(view));
}
void HsvCurveGraph::sample(std::array<double,3> hsv,double luminance,bool insert) {
  const auto entries=targets_();if (entries.empty()) return;
  double x=channel_<3?hsv[0]-entries.front().settings.hue_range_shift/360:channel_==3?luminance:hsv[1];
  if (channel_<3) x-=std::floor(x);else x=std::clamp(x,0.0,1.0);
  sample_=x;curve_->setSampleMarker(x);
  if (insert) {
    curve_->editValue(core::hsv_curve_range(curve_->profile(),x,width_->value()/200,channel_<3),true);
    const auto& points=curve_->profile();
    const auto center=std::ranges::min_element(points,{},[x](const auto& p) {return std::abs(p.position-x);});
    if(center!=points.end()) curve_->selectPoint(center->id);
  }
}
} // namespace vecto::ui::windows
