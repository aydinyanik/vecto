#include "color_analysis_controls.hpp"
#include "screen_color_sampling.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/hsv_curves.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>

namespace vecto::ui::windows {
class ColorScopeView final : public QWidget {
 public:
  explicit ColorScopeView(QWidget* parent):QWidget(parent) {setMinimumHeight(160);setAccessibleName("Input color scope");}
  std::shared_ptr<const application::ColorAnalysisResult> color;int mode{1};
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);p.fillRect(rect(),theme_color(QColor("#262725")));const auto plot=QRectF(rect()).adjusted(28,8,-8,-22);
    p.setPen(theme_color(QColor("#484A46")));p.drawRect(plot);
    for (int i=1;i<4;++i) {p.drawLine(QPointF(plot.left()+plot.width()*i/4,plot.top()),QPointF(plot.left()+plot.width()*i/4,plot.bottom()));
      p.drawLine(QPointF(plot.left(),plot.top()+plot.height()*i/4),QPointF(plot.right(),plot.top()+plot.height()*i/4));}
    if (color) {
      const auto& density=mode==1?color->waveform:color->vectorscope;const auto peak=*std::max_element(density.begin(),density.end());
      if (peak>0) for (int y=0;y<64;++y) for (int x=0;x<64;++x) if (density[y*64+x]>0) {
        auto ink=theme_color(QColor("#87DFA1"));ink.setAlphaF(.2+.8*std::log1p(density[y*64+x])/std::log1p(peak));
        p.fillRect(QRectF(plot.left()+x*plot.width()/64,plot.bottom()-(y+1)*plot.height()/64,plot.width()/64+1,plot.height()/64+1),ink);
      }
    }
    p.setPen(theme_color(QColor("#D8D8D8")));
    p.drawText(QRectF(0,height()-20,width(),18),Qt::AlignCenter,mode==1?"Waveform · Rec.709 Y′ · 0–100%":"Vectorscope · Rec.709 Cb / Cr");
    if (mode==1) {p.drawText(QPointF(1,plot.top()+10),"100");p.drawText(QPointF(8,plot.bottom()),"0");}
    else {
      const auto pos=[&](double cr,double cb) {return QPointF(plot.left()+(cr+.5)*plot.width(),plot.bottom()-(cb+.5)*plot.height());};
      p.setPen(QPen(theme_color(QColor("#A0A29D")),1,Qt::DashLine));p.drawEllipse(plot.center(),plot.width()*.4,plot.height()*.4);
      for (const auto& rgb:std::array<std::array<double,3>,6>{{{1,0,0},{1,1,0},{0,1,0},{0,1,1},{0,0,1},{1,0,1}}}) {
        const double y=.2126*rgb[0]+.7152*rgb[1]+.0722*rgb[2];
        const auto at=pos((rgb[0]-y)/1.5748*.75,(rgb[2]-y)/1.8556*.75);
        p.setPen(QColor::fromRgbF(rgb[0],rgb[1],rgb[2]));p.drawRect(QRectF(at-QPointF(3,3),QSizeF(6,6)));
      }
      // Reference skin-tone direction, not an automatic skin classifier.
      p.setPen(QPen(theme_color(QColor("#C3A27A")),1,Qt::DotLine));p.drawLine(pos(0,0),pos(.38,-.23));
    }
  }
};
ColorAnalysisControls::ColorAnalysisControls(HistogramControls::SourceClock clock,std::function<void()> repaint,
    std::function<void(HistogramPresentation)> histogram,std::function<void(std::array<double,3>,double,bool)> sampled,QWidget* parent)
    :QWidget(parent),clock_(std::move(clock)),repaint_(std::move(repaint)),histogram_(std::move(histogram)),sampled_(std::move(sampled)) {
  setObjectName("ColorAnalysisControls");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(5);
  owner_=new QComboBox(this);owner_->setAccessibleName("Color analysis input owner");layout->addWidget(owner_);
  auto* row=new QHBoxLayout;pick_=new QPushButton("Pick Input Range",this);pick_->setCheckable(true);row->addWidget(pick_);
  area_=new QComboBox(this);area_->addItems({"Point","5 px average","11 px average"});area_->setAccessibleName("Input sample area");row->addWidget(area_);layout->addLayout(row);
  mode_=new QComboBox(this);mode_->addItems({"Distribution only","Waveform","Vectorscope","Analysis off"});mode_->setAccessibleName("Color scope");layout->addWidget(mode_);
  scopes_=new ColorScopeView(this);scopes_->hide();layout->addWidget(scopes_);
  status_=new QLabel(this);status_->setWordWrap(true);layout->addWidget(status_);
  connect(pick_,&QPushButton::toggled,this,[this](bool enabled) {arm(enabled);});
  connect(owner_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this] {arm(false);pick_position_.reset();release();sync();});
  connect(mode_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int mode) {scopes_->mode=mode;scopes_->setVisible(mode==1 || mode==2);sync();});
  timer_.setInterval(100);connect(&timer_,&QTimer::timeout,this,[this] {sync();});
}
ColorAnalysisControls::~ColorAnalysisControls() {arm(false);release();}
void ColorAnalysisControls::setOwners(std::vector<HistogramOwner> owners) {
  if (owners==owners_) return;
  arm(false);release();pick_position_.reset();owners_=std::move(owners);const QSignalBlocker block(owner_);owner_->clear();
  if (owners_.size()!=1) owner_->addItem("Choose input owner…");
  for (const auto& owner:owners_) owner_->addItem(owner.label);owner_->setEnabled(owners_.size()>1);sync();
}
void ColorAnalysisControls::setComponent(unsigned component,double rotation) {view_.color_component=component;view_.rotation=rotation;publish();}
void ColorAnalysisControls::showEvent(QShowEvent* e) {QWidget::showEvent(e);timer_.start();sync();}
void ColorAnalysisControls::hideEvent(QHideEvent* e) {timer_.stop();arm(false);release();QWidget::hideEvent(e);}
void ColorAnalysisControls::release() {
  if (subscription_) application::HistogramService::instance().unsubscribe(subscription_);
  subscription_=0;request_.reset();view_.snapshot={};insert_=false;
}
void ColorAnalysisControls::publish() {histogram_(view_);scopes_->color=view_.snapshot.result?view_.snapshot.result->color:nullptr;scopes_->update();}
void ColorAnalysisControls::sync() {
  const auto index=owner_->currentIndex()-(owners_.size()!=1);
  if (!isVisible() || mode_->currentIndex()==3 || index<0 || index>=int(owners_.size())) {
    arm(false);release();pick_->setEnabled(false);status_->setText(mode_->currentIndex()==3?"Analysis off":"Choose an input owner");publish();return;
  }
  pick_->setEnabled(true);const auto [time,revision]=clock_();
  const application::HistogramRequest next{.source=owners_[index].source,.time=time,.color_analysis=true,.pick=pick_position_};
  auto& service=application::HistogramService::instance();
  if (!request_ || *request_!=next) {
    const bool same_input=!request_ || (request_->source==next.source && request_->time==next.time);
    const bool insert=insert_ && same_input;release();insert_=insert;request_=next;subscription_=service.subscribe(next);
    if(!same_input) arm(false);
  }
  service.invalidate(subscription_,revision);const auto previous=view_.snapshot;view_.snapshot=service.snapshot(subscription_);
  const auto result=view_.snapshot.result;
  if (view_.snapshot.status==application::HistogramStatus::ready && result && result->color) {
    status_->setText(QString("Input · %1 samples · extended sRGB / linear luminance").arg(result->samples));
    if ((result!=previous.result || insert_) && result->color->sample) {
      const auto p=*result->color->sample;std::array<double,3> rgb;
      for (std::size_t c=0;c<3;++c) {const auto a=std::abs(p[c]);rgb[c]=std::copysign(a<=.0031308?12.92*a:1.055*std::pow(a,1/2.4)-.055,p[c]);}
      const bool insert=std::exchange(insert_,false);if (insert) {arm(false);pick_position_.reset();}
      sampled_(core::rgb_hsv(rgb),.2126*p[0]+.7152*p[1]+.0722*p[2],insert);
    } else if (insert_ && !result->color->sample) {insert_=false;arm(false);status_->setText("No covered input at that point");}
  } else status_->setText(view_.snapshot.status==application::HistogramStatus::unavailable?"Input analysis unavailable":"Updating input analysis…");
  if (previous.result!=view_.snapshot.result || previous.status!=view_.snapshot.status) publish();
  if (service.needs_render(next.source.session)) repaint_();
}
void ColorAnalysisControls::arm(bool enabled) {
  if (armed_==enabled) return;armed_=enabled;
  {const QSignalBlocker block(pick_);pick_->setChecked(enabled);}
  if (enabled) {qApp->installEventFilter(this);QApplication::setOverrideCursor(Qt::CrossCursor);}
  else {qApp->removeEventFilter(this);QApplication::restoreOverrideCursor();}
}
bool ColorAnalysisControls::eventFilter(QObject*,QEvent* event) {
  if (!armed_) return false;
  if (event->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape) {arm(false);insert_=false;pick_position_.reset();return true;}
  if (event->type()==QEvent::MouseButtonRelease && swallow_release_) {swallow_release_=false;return true;}
  const bool press=event->type()==QEvent::MouseButtonPress;
  if (!press && event->type()!=QEvent::MouseMove) return false;
  auto* mouse=static_cast<QMouseEvent*>(event);if (press && mouse->button()!=Qt::LeftButton) return false;
  ScreenPoint cursor{};if (!screen_cursor_position(&cursor)) return false;const auto sample=sample_canvas_color(cursor);
  const auto& sources=canvas_color_sources();const auto source=std::ranges::find(sources,sample.source,&CanvasColorSource::identity);
  if (!sample.claimed || source==sources.end() || !source->world_at) return false;
  const auto world=source->world_at(sample.point);const int radius=area_->currentIndex()==1?2:area_->currentIndex()==2?5:0;
  const auto edge=source->world_at({sample.point.x+radius,sample.point.y});
  pick_position_=application::HistogramRequest::Pick{world,std::hypot(edge.x-world.x,edge.y-world.y)};
  if (press) {insert_=true;swallow_release_=true;}sync();return press;
}
} // namespace vecto::ui::windows
