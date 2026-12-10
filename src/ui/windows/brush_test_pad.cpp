#include "brush_test_pad.hpp"
#include "../system_cursor.hpp"
#include "ui_theme_colors.hpp"
#include <algorithm>

namespace vecto::ui::windows {

BrushTestPad::BrushTestPad(QWidget* parent)
  :QWidget(parent) {
  setObjectName(QStringLiteral("BrushTestPad"));setAccessibleName(QStringLiteral("Paint to test the brush"));
  setToolTip(QStringLiteral("Paint with mouse or pen · Right-click for reset and transparent background"));
  setFocusPolicy(Qt::StrongFocus);setCursor(system_cursor(Qt::CrossCursor));setAttribute(Qt::WA_TabletTracking);
  const auto stored=QSettings().value(QStringLiteral("brushes/previewBackground"),1).toInt();
  background_=Background(std::clamp(stored,0,3));
}

BrushTestPad::~BrushTestPad() {closing_->store(true);pool_.clear();pool_.waitForDone();}

void BrushTestPad::setBrush(const core::AppearanceEntry& brush) {
  if(brush_ && *brush_==brush)return;
  brush_=brush;++generation_;update();
}

void BrushTestPad::resetPreview() {drawing_=tablet_=false;show_sample_=false;strokes_.clear();if(mouseGrabber()==this)releaseMouse();update();}

std::size_t BrushTestPad::strokeCount() const {return strokes_.size();}

void BrushTestPad::populateContextMenu(QMenu& menu) {
  auto* reset=menu.addAction(QStringLiteral("Reset preview"));connect(reset,&QAction::triggered,this,[this]{resetPreview();});
  populate_transparency_choices(*menu.addMenu(QStringLiteral("Transparent Background")),background_,this,[this](auto value) {
    background_=value;QSettings().setValue(QStringLiteral("brushes/previewBackground"),int(value));update();
  });
}

void BrushTestPad::resizeEvent(QResizeEvent*) {invalidate();}

void BrushTestPad::contextMenuEvent(QContextMenuEvent* event) {showContextMenu(event->globalPos());event->accept();}

void BrushTestPad::paintEvent(QPaintEvent*) {
  QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
  const bool dark=background_==Background::checkerboard_dark;
  painter.fillRect(rect(),background_==Background::black ? Qt::black : dark ? QColor(51,51,51):Qt::white);
  if(background_==Background::checkerboard_light || dark) {
    const QColor color=dark ? QColor(71,71,71):QColor(217,217,217);
    for(int y=0;y<height();y+=8)for(int x=0;x<width();x+=8)if((x/8+y/8)%2)painter.fillRect(x,y,8,8,color);
  }
  if(brush_) {
    if(strokes_.empty() && show_sample_) {
      if(!sample_.isNull())painter.drawImage(0,0,sample_);
    } else for(auto& stroke:strokes_) {
      // The stroke being drawn follows the pointer, so it renders right here.
      if(stroke.image.isNull()){stroke.image=renderStroke(*brush_,stroke,size(),devicePixelRatioF());stroke.rendered=generation_;}
      painter.drawImage(0,0,stroke.image);
    }
    scheduleRender();
  }
  painter.setOpacity(1);painter.setPen(QColor(155,157,149));
  if(strokes_.empty())painter.drawText(rect().adjusted(12,5,-40,-6),Qt::AlignLeft|Qt::AlignBottom,QStringLiteral("Paint here to test your brush"));
  painter.setPen(QColor("#3A3A3A"));painter.setBrush(Qt::NoBrush);
  const qreal radius = ui_corner_radius(4, this);
  painter.drawRoundedRect(rect().adjusted(0,0,-1,-1),radius,radius);
}

void BrushTestPad::mousePressEvent(QMouseEvent* event) {
  if(event->button()==Qt::RightButton) {showContextMenu(event->globalPosition().toPoint());event->accept();return;}
  if(tablet_ || event->button()!=Qt::LeftButton){event->ignore();return;}
  begin(event->position(),1,false,{});event->accept();
}

void BrushTestPad::mouseMoveEvent(QMouseEvent* event) {if(drawing_ && !tablet_)append(event->position(),1,false,{});}

void BrushTestPad::mouseReleaseEvent(QMouseEvent* event) {
  if(drawing_ && !tablet_ && event->button()==Qt::LeftButton){append(event->position(),1,false,{});finishStroke();event->accept();}
}

void BrushTestPad::tabletEvent(QTabletEvent* event) {
  if(event->type()==QEvent::TabletPress && event->button()==Qt::RightButton) {
    showContextMenu(event->globalPosition().toPoint());event->accept();return;
  }
  const core::Point tilt{std::clamp(event->xTilt()/90.,-1.,1.),std::clamp(event->yTilt()/90.,-1.,1.)};
  const double roll=tablet_roll(*event);
  const bool pressure=event->pointingDevice() && event->pointingDevice()->capabilities().testFlag(QInputDevice::Capability::Pressure);
  if(event->type()==QEvent::TabletPress && event->button()==Qt::LeftButton){tablet_=true;begin(event->position(),event->pressure(),pressure,tilt,roll);}
  else if(event->type()==QEvent::TabletMove && drawing_ && event->pressure()>0)append(event->position(),event->pressure(),pressure,tilt,roll);
  else if(event->type()==QEvent::TabletRelease && drawing_){finishStroke();tablet_=false;}
  event->accept();
}

void BrushTestPad::keyPressEvent(QKeyEvent* event) {
  if(event->key()==Qt::Key_Escape && drawing_){strokes_.pop_back();drawing_=tablet_=false;releaseMouse();update();event->accept();}
  else QWidget::keyPressEvent(event);
}

void BrushTestPad::showContextMenu(QPoint global) {
  if(menu_ && menu_->isVisible())return;
  if(drawing_) {finishStroke();tablet_=false;}
  auto* menu=new QMenu(this);menu_=menu;menu->setObjectName(QStringLiteral("BrushPreviewMenu"));
  menu->setAttribute(Qt::WA_DeleteOnClose);populateContextMenu(*menu);menu->popup(global);
}

void BrushTestPad::invalidate() {++generation_;update();}

struct BrushTestPad::Render {
  core::AppearanceEntry brush;std::uint64_t generation{};QSize size;qreal dpr{};
  std::vector<Stroke> strokes;bool sample{};QImage sample_image;std::atomic<int> remaining{};
};

// One render runs at a time; when it lands, a still-stale pad starts the next
// one, so continuous edits show intermediate results at the render rate.
void BrushTestPad::scheduleRender() {
  if(render_pending_ || !brush_)return;
  auto render=std::make_shared<Render>();
  render->brush=*brush_;render->generation=generation_;render->size=size();render->dpr=devicePixelRatioF();
  for(const auto& stroke:strokes_)if(!stroke.image.isNull() && stroke.rendered!=generation_) {
    auto& copy=render->strokes.emplace_back(stroke);copy.image={};
  }
  render->sample=strokes_.empty() && show_sample_ && sample_generation_!=generation_;
  const int tasks=int(render->strokes.size())+(render->sample ? 1:0);
  if(!tasks)return;
  render->remaining=tasks;render_pending_=true;
  const auto finished=[this,render,closing=closing_] {
    if(render->remaining.fetch_sub(1)==1 && !closing->load())
      QMetaObject::invokeMethod(this,[this,render]{applyRender(*render);},Qt::QueuedConnection);
  };
  for(std::size_t i=0;i<render->strokes.size();++i)pool_.start([render,i,finished,closing=closing_] {
    if(!closing->load())render->strokes[i].image=renderStroke(render->brush,render->strokes[i],render->size,render->dpr);
    finished();
  });
  if(render->sample)pool_.start([render,finished,closing=closing_] {
    if(!closing->load())render->sample_image=brush_thumbnail_image(render->brush,render->size,render->dpr,true,true);
    finished();
  });
}

void BrushTestPad::applyRender(const Render& render) {
  render_pending_=false;
  for(const auto& result:render.strokes) {
    // Strokes edited or removed meanwhile keep their own, newer image.
    const auto stroke=std::ranges::find(strokes_,result.id,&Stroke::id);
    if(stroke==strokes_.end() || stroke->image.isNull() || stroke->rendered>=render.generation)continue;
    if(!result.image.isNull())stroke->image=result.image;
    stroke->rendered=render.generation;
  }
  if(render.sample && sample_generation_<render.generation) {
    if(!render.sample_image.isNull())sample_=render.sample_image;
    sample_generation_=render.generation;
  }
  update();
}

void BrushTestPad::begin(QPointF p,double pressure,bool available,core::Point tilt,double roll) {
  if(!brush_)return;if(strokes_.size()==8)strokes_.erase(strokes_.begin());
  Stroke stroke;stroke.id=++next_stroke_id_;
  if(brush_->brush_randomize_per_stroke && !brush_->brush_lock_seed)stroke.seed_offset=std::fmod(1664525.*++sequence_,2147483648.);
  pen_filter_=core::PenInputFilter(brush_->brush_behavior.get().pen);
  pressure=pen_filter_.apply({{p.x(),p.y()},pressure,steady_seconds()},available).pressure;
  stroke.samples.push_back(capture_brush_input(speed_,{p.x(),p.y()},pressure,available,tilt,roll));strokes_.push_back(std::move(stroke));
  show_sample_=false;drawing_=true;setFocus();update();
}

void BrushTestPad::append(QPointF raw,double pressure,bool available,core::Point tilt,double roll) {
  auto& stroke=strokes_.back();if(stroke.samples.size()>=1024)return;
  const auto processed=pen_filter_.apply({{raw.x(),raw.y()},pressure,steady_seconds()},available);
  const QPointF p{processed.position.x,processed.position.y};pressure=processed.pressure;
  if(std::hypot(stroke.samples.back().position.x-p.x(),stroke.samples.back().position.y-p.y())<.25)return;
  stroke.samples.push_back(capture_brush_input(speed_,{p.x(),p.y()},pressure,available,tilt,roll,&stroke.samples.back()));stroke.image={};update();
}

void BrushTestPad::finishStroke() {
  drawing_=false;if(mouseGrabber()==this)releaseMouse();auto& stroke=strokes_.back();
  const auto fit=geometry::fit_pencil_stroke(stroke.samples,25,false);
  if(!fit.cubics.empty()) {
    stroke.path.elements.push_back({core::PathVerb::move,{fit.cubics.front().start}});
    for(const auto& cubic:fit.cubics)stroke.path.elements.push_back({core::PathVerb::cubic,{cubic.control1,cubic.control2,cubic.end}});
    stroke.input=fit.pressure;
  }
  stroke.image={};update();
}

// Touches no QPixmap or widget state: it also runs on the pad's worker threads.
QImage BrushTestPad::renderStroke(const core::AppearanceEntry& brush,const Stroke& stroke,QSize size,qreal dpr) {
  QImage image(size*dpr,QImage::Format_ARGB32_Premultiplied);
  if(image.isNull())return image;
  image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
  auto entry=core::evaluate_appearance_entry(brush);entry.brush_seed=std::fmod(entry.brush_seed+stroke.seed_offset,2147483648.);
  if(entry.brush_family==core::BrushFamily::none) {
    entry.brush_family=core::BrushFamily::basic;entry.brush_behavior.write().mappings[0].control=core::BrushControl::pressure;
    entry.brush_behavior.write().mappings[0].minimum=0;entry.brush_behavior.write().mappings[0].maximum=1;
  }
  auto path=stroke.path;
  if(path.elements.empty()) {
    double length{};core::Point previous{};
    for(std::size_t i=0;i<stroke.samples.size();++i) {
      const auto& sample=stroke.samples[i];if(i)length+=std::hypot(sample.position.x-previous.x,sample.position.y-previous.y);
      path.elements.push_back({i ? core::PathVerb::line:core::PathVerb::move,{sample.position}});
      entry.source_pressure_profile.push_back({length,sample.pressure_available ? sample.pressure:1,sample.tilt_x,sample.tilt_y,sample.velocity,sample.roll});previous=sample.position;
    }
    if(stroke.samples.size()==1)path.elements.push_back({core::PathVerb::line,{{previous.x+.01,previous.y}}});
    for(auto& knot:entry.source_pressure_profile)knot.position/=std::max(.001,length);
  } else entry.source_pressure_profile=stroke.input;
  const auto table=geometry::build_arc_length_table(path,core::EvaluationQuality::preview);
  const auto coverage=geometry::evaluate_brush(entry,path,table,{});
  QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);
  const auto& opacity=brush.brush_behavior.get().mappings[core::kBrushOpacityChannel];
  paint_brush_marks(painter,coverage,!opacity.active() ? brush.opacity:1,512,
      [&](const geometry::BrushMark& mark) {
        const auto color=core::color_in_space(mark.color.value_or(brush.color),core::ColorSpace::srgb);
        return QColor(core::sdr_byte(color.red),core::sdr_byte(color.green),core::sdr_byte(color.blue),core::sdr_byte(color.alpha));
      });
  const auto device=painter.deviceTransform();painter.end();
  return masked_brush_preview(std::move(image),coverage,device);
}

BrushPreviewResetButton::BrushPreviewResetButton(QWidget* parent)
  :QToolButton(parent) {
  setObjectName(QStringLiteral("BrushPreviewReset"));setIcon(ui_icon(u"rotate-cw"));
  setFixedSize(26,26);setAutoRaise(true);setCursor(system_cursor(Qt::PointingHandCursor));
  setFocusPolicy(Qt::NoFocus);setAttribute(Qt::WA_Hover);
  setToolTip(QStringLiteral("Reset test strokes"));setAccessibleName(toolTip());
  setStyleSheet(QStringLiteral("QToolButton{min-width:0;min-height:0;background:#242522;border:1px solid #45463E;border-radius:3px;padding:3px;}QToolButton:hover{background:#494B42;border-color:#999C92;}QToolButton:pressed{background:#5B4937;}"));
}

void BrushPreviewResetButton::tabletEvent(QTabletEvent* event) {
  if(event->type()==QEvent::TabletPress && event->button()==Qt::LeftButton) {
    pen_pressed_=true;setDown(true);
  } else if(event->type()==QEvent::TabletMove && pen_pressed_)setDown(rect().contains(event->position().toPoint()));
  else if(event->type()==QEvent::TabletRelease && pen_pressed_) {
    const bool activate=isDown() && rect().contains(event->position().toPoint());
    pen_pressed_=false;setDown(false);if(activate)click();
  }
  event->accept(); // Never synthesize a second click or propagate pen input into a canvas.
}

BrushPreviewPanel::BrushPreviewPanel(QWidget* parent)
  :QWidget(parent),pad_(new BrushTestPad(this)) {
  auto* layout=new QGridLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
  layout->setRowStretch(0,1);layout->setColumnStretch(0,1);
  layout->setRowMinimumHeight(2,6);layout->setColumnMinimumWidth(2,6);
  layout->addWidget(pad_,0,0,3,3);
  // Siblings: ignored tablet/button input cannot bubble into the paint surface.
  auto* reset=new BrushPreviewResetButton(this);
  layout->addWidget(reset,1,1,Qt::AlignRight|Qt::AlignBottom);
  connect(reset,&QToolButton::clicked,pad_,[this]{pad_->resetPreview();});
}

BrushTestPad* BrushPreviewPanel::pad() const {return pad_;}

}  // namespace vecto::ui::windows
