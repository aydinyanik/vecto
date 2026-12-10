#include "skottie_preview_window.hpp"
#include "window_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "skottie_preview_canvas.hpp"
#include "../../renderer/skottie_preview.hpp"
#include "ui_theme.hpp"
#include "lottie_export_widgets.hpp"
#include "lottie_rasterizer.hpp"
#include <QtWidgets/QtWidgets>
#include <atomic>
#include <cmath>
#include <future>
#include <thread>

namespace vecto::ui::windows {
struct SkottiePreviewWindow::State {
  explicit State(core::EditorServices& e):editor(e),session(e.session.document_session_generation()) {}
  core::EditorServices& editor;
  std::uint64_t session{},serial{},job_serial{},job_revision{};
  core::Uuid requested_root;
  application::LottieQuality quality{application::LottieQuality::high};
  bool busy{},playing{},fit{true};
  double frame{},speed{1},fps{},load_ms{};
  QString outcome{QStringLiteral("Empty — select a preview root")};
  QElapsedTimer clock;
  QTimer* timer{};
  QLabel *info{},*status{},*time{};
  QPushButton *play{},*cancel{},*refresh{};
  QCheckBox* loop{};
  QSlider* scrub{};
  QPlainTextEdit* report{};
  SkottiePreviewCanvas* canvas{};
  std::shared_ptr<const application::LottieCandidate> candidate;
  std::shared_ptr<renderer::SkottieAnimation> animation;
  std::optional<application::LottieSnapshot> pending;
  struct Completion {
    std::shared_ptr<const application::LottieCandidate> candidate;
    std::shared_ptr<renderer::SkottieAnimation> animation;
    QString error;
    double load_ms{};
  };
  std::atomic_bool loading{};
  std::future<Completion> completion;
  std::jthread worker;
};
SkottiePreviewWindow::SkottiePreviewWindow(core::EditorServices& editor,QWidget* parent,renderer::TransparencyBackground background)
    :QDialog(parent,Qt::Window|Qt::WindowMinMaxButtonsHint),state_(std::make_unique<State>(editor)) {
  auto& s=*state_;setObjectName("SkottiePreviewWindow");setWindowTitle(QStringLiteral("Vecto — Skottie Preview"));setModal(false);
  setStyleSheet(product_theme());setPalette(product_palette());resize(960,720);setMinimumSize(600,460);
  auto* layout=new QVBoxLayout(this);
  s.info=new QLabel(this);s.info->setObjectName("SkottieInfo");s.info->setWordWrap(true);s.info->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(s.info);
  s.canvas=new SkottiePreviewCanvas(this);s.canvas->background=background;layout->addWidget(s.canvas,1);
  s.canvas->background_changed=[this]{display();};
  s.canvas->failed=[this](QString error){state_->playing=false;state_->outcome=QStringLiteral("Failed — GPU presentation: ")+error;describe();};
  auto* transport=new QHBoxLayout;layout->addLayout(transport);
  s.play=new QPushButton(QStringLiteral("Play"),this);s.play->setObjectName("SkottiePlay");transport->addWidget(s.play);
  s.scrub=new QSlider(Qt::Horizontal,this);s.scrub->setObjectName("SkottieScrub");s.scrub->setRange(0,10000);s.scrub->setAccessibleName(QStringLiteral("Preview time"));transport->addWidget(s.scrub,1);
  s.time=new QLabel(this);s.time->setObjectName("SkottieTime");transport->addWidget(s.time);
  auto* controls=new QHBoxLayout;layout->addLayout(controls);
  s.loop=new QCheckBox(QStringLiteral("Loop"),this);s.loop->setChecked(true);controls->addWidget(s.loop);
  auto* speed=new QComboBox(this);speed->setObjectName("SkottieSpeed");speed->setAccessibleName(QStringLiteral("Playback speed"));
  for(double value:{.25,.5,1.,1.5,2.})speed->addItem(QString::number(value)+QStringLiteral("×"),value);
  speed->setCurrentIndex(2);controls->addWidget(speed);
  auto* fit=new QComboBox(this);fit->setObjectName("SkottieFit");fit->setAccessibleName(QStringLiteral("Preview scale"));fit->addItems({QStringLiteral("Fit"),QStringLiteral("Actual size")});controls->addWidget(fit);
  auto* background_button=new QPushButton(QStringLiteral("Transparent Background"),this);background_button->setObjectName("SkottieBackground");controls->addWidget(background_button);
  controls->addStretch();s.refresh=new QPushButton(QStringLiteral("Refresh"),this);s.refresh->setObjectName("SkottieRefresh");controls->addWidget(s.refresh);
  s.cancel=new QPushButton(QStringLiteral("Cancel"),this);s.cancel->setObjectName("SkottieCancel");controls->addWidget(s.cancel);
  s.status=new QLabel(this);s.status->setObjectName("SkottieStatus");s.status->setWordWrap(true);s.status->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(s.status);
  auto* diagnostics=new QCheckBox(QStringLiteral("Scope diagnostics and costs"),this);layout->addWidget(diagnostics);
  s.report=new QPlainTextEdit(this);s.report->setObjectName("SkottieReport");s.report->setReadOnly(true);s.report->setMaximumHeight(150);s.report->hide();layout->addWidget(s.report);
  connect(diagnostics,&QCheckBox::toggled,s.report,&QWidget::setVisible);
  connect(s.play,&QPushButton::clicked,this,[this]{auto& s=*state_;s.playing=!s.playing;s.outcome.clear();s.clock.restart();describe();});
  connect(s.scrub,&QSlider::valueChanged,this,[this](int value){auto& s=*state_;if(!s.candidate)return;s.playing=false;s.outcome.clear();
    s.frame=value/10000.*s.candidate->output_frame(s.candidate->source_end);display();});
  connect(speed,&QComboBox::currentIndexChanged,this,[this,speed]{state_->speed=speed->currentData().toDouble();state_->clock.restart();});
  connect(fit,&QComboBox::currentIndexChanged,this,[this](int index){state_->fit=index==0;display();});
  connect(background_button,&QPushButton::clicked,this,[this,background_button]{QMenu menu(this);state_->canvas->populate_menu(menu);menu.exec(background_button->mapToGlobal(QPoint{0,background_button->height()}));});
  connect(s.refresh,&QPushButton::clicked,this,[this]{request(state_->requested_root,state_->quality,state_->fps);});
  connect(s.cancel,&QPushButton::clicked,this,&SkottiePreviewWindow::cancel);
  // Keyboard transport: Space plays/pauses; arrows step one output frame; Home/End
  // reach the first/last displayed frame. The Menu key opens the canvas background menu.
  const auto shortcut=[this](QKeySequence keys,auto action) {
    auto* item=new QShortcut(keys,this);item->setContext(Qt::WindowShortcut);connect(item,&QShortcut::activated,this,action);
  };
  shortcut(QKeySequence(Qt::Key_Space),[this]{if(state_->candidate)state_->play->click();});
  shortcut(QKeySequence(Qt::Key_Left),[this]{seek(std::ceil(state_->frame)-1);});
  shortcut(QKeySequence(Qt::Key_Right),[this]{seek(std::floor(state_->frame)+1);});
  shortcut(QKeySequence(Qt::Key_Home),[this]{seek(0);});
  shortcut(QKeySequence(Qt::Key_End),[this]{if(state_->candidate)seek(state_->candidate->output_frame(state_->candidate->source_end));});
  s.timer=new QTimer(this);s.timer->setTimerType(Qt::PreciseTimer);s.timer->setInterval(16);connect(s.timer,&QTimer::timeout,this,&SkottiePreviewWindow::poll);s.timer->start();
  s.clock.start();install_scrollbar_hover_cursors(*this);install_title_bar(*this);describe();
}
SkottiePreviewWindow::~SkottiePreviewWindow() {release();}
void SkottiePreviewWindow::seek(double frame) {
  auto& s=*state_;if(!s.candidate)return;
  s.playing=false;s.outcome.clear();s.frame=std::clamp(frame,0.,s.candidate->output_frame(s.candidate->source_end));display();
}
void SkottiePreviewWindow::request(core::Uuid root,application::LottieQuality quality,double fps) {
  auto& s=*state_;if(s.session!=s.editor.session.document_session_generation()) {release();s.session=s.editor.session.document_session_generation();}
  ++s.serial;s.worker.request_stop();s.pending.reset();s.requested_root=root;s.quality=quality;s.fps=fps;
  s.outcome=QStringLiteral("Capturing — ")+QString::fromStdString(std::string(s.editor.session.document().name_of(root)));
  show();raise();activateWindow();describe();
  try {s.pending=application::capture_lottie(s.editor,std::move(root));if(!s.busy)start();}
  catch(const std::exception& error) {s.outcome=QStringLiteral("Blocked — ")+QString::fromUtf8(error.what());describe();}
}
void SkottiePreviewWindow::start() {
  auto& s=*state_;if(!s.pending)return;
  auto capture=std::move(*s.pending);capture.fps=s.fps;capture.rasterizer=lottie_rasterizer();
  capture.appearance_probe=lottie_appearance_probe();s.pending.reset();s.busy=true;s.loading=false;
  s.job_serial=s.serial;s.job_revision=capture.output.source_revision;s.outcome=QStringLiteral("Converting captured scope…");
  auto promise=std::make_shared<std::promise<State::Completion>>();s.completion=promise->get_future();
  s.worker=std::jthread([&s,promise,capture=std::move(capture),quality=s.quality](std::stop_token stop) mutable {
    State::Completion result;
    try {
      result.candidate=std::make_shared<application::LottieCandidate>(application::analyze_lottie(std::move(capture),quality,stop));
      if(!stop.stop_requested() && result.candidate->exportable()) {
        s.loading=true;QElapsedTimer load;load.start();
        result.animation=renderer::SkottieAnimation::load(result.candidate->json);result.load_ms=load.nsecsElapsed()/1e6;
      }
    } catch(const std::exception& error) {result.error=QString::fromUtf8(error.what());}
    promise->set_value(std::move(result));
  });describe();
}
void SkottiePreviewWindow::cancel() {
  auto& s=*state_;++s.serial;s.worker.request_stop();s.pending.reset();s.outcome=QStringLiteral("Canceled");describe();
}
void SkottiePreviewWindow::release() {
  cancel();auto& s=*state_;s.playing=false;s.canvas->clear();s.animation.reset();s.candidate.reset();s.report->clear();s.frame=0;describe();
}
void SkottiePreviewWindow::reject() {release();QDialog::reject();}
void SkottiePreviewWindow::closeEvent(QCloseEvent* event) {release();QDialog::closeEvent(event);}
void SkottiePreviewWindow::showEvent(QShowEvent* event) {
  QDialog::showEvent(event);auto& s=*state_;if(!s.timer->isActive()) {s.clock.restart();s.timer->start();}
}
void SkottiePreviewWindow::poll() {
  auto& s=*state_;bool published{};
  // Hidden with no conversion in flight: nothing to deliver until showEvent resumes polling.
  if(!isVisible() && !s.busy) {s.timer->stop();return;}
  if(s.session!=s.editor.session.document_session_generation() || !s.editor.session.document_open()) {
    if(s.session!=s.editor.session.document_session_generation() || s.candidate || s.pending || s.job_serial==s.serial || isVisible())release();
    s.session=s.editor.session.document_session_generation();hide();
  }
  if(s.busy && s.job_serial==s.serial && s.job_revision!=s.editor.session.document().mutation_revision()) {
    cancel();s.outcome=QStringLiteral("Stale — source changed during conversion; refresh to recapture");
  }
  if(s.busy && s.completion.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
    auto result=s.completion.get();s.busy=false;
    if(s.job_serial==s.serial) {
      QString report;
      if(result.candidate)for(const auto& row:result.candidate->rows) {
        report+=QStringLiteral("%1 · %2 · %3 bytes\n%4\n").arg(QString::fromStdString(row.name),QString::fromUtf8(application::lottie_status_name(row.status)))
            .arg(qulonglong(row.bytes.total())).arg(QString::fromStdString(row.reason));
        if(report.size()>64000) {report+=QStringLiteral("\nFurther rows omitted from this display.");break;}
      }
      s.report->setPlainText(report);
      if(result.animation) {
        if(!s.candidate || s.candidate->root!=result.candidate->root)s.frame=0;
        s.candidate=std::move(result.candidate);s.animation=std::move(result.animation);s.load_ms=result.load_ms;
        s.frame=std::clamp(s.frame,0.,s.candidate->output_frame(s.candidate->source_end));
        s.playing=true;s.outcome.clear();display();published=true;
      } else {
        s.outcome=result.error.isEmpty()?QStringLiteral("Blocked — see scope diagnostics"):QStringLiteral("Failed — ")+result.error;
        if(result.candidate && !result.candidate->diagnostic.empty())s.outcome+=QStringLiteral(" · ")+QString::fromStdString(result.candidate->diagnostic);
      }
    }
    if(s.pending)start();
  }
  // Publish the initial/retained frame as its own transport tick, without
  // replacing it again in this poll before the canvas can paint it.
  if(published) {s.clock.restart();return;}
  if(!s.editor.session.document_open())return;
  const double elapsed=s.clock.restart()/1000.;
  if(s.playing && s.candidate && isVisible()) {
    const double duration=s.candidate->output_frames();
    s.frame+=elapsed*s.speed*s.candidate->fps;
    if(s.frame>=duration) {
      if(s.loop->isChecked())s.frame=std::fmod(s.frame,duration);
      else {s.frame=s.candidate->output_frame(s.candidate->source_end);s.playing=false;}
    }
    display();
  } else describe();
}
void SkottiePreviewWindow::display() {
  auto& s=*state_;if(s.animation)s.canvas->set_frame(s.animation->frame(s.frame,s.fit,s.canvas->background));describe();
}
void SkottiePreviewWindow::describe() {
  auto& s=*state_;const bool loaded=bool(s.candidate);
   const bool stale=loaded && (s.candidate->source_revision!=s.editor.session.document().mutation_revision() || !s.editor.session.document().contains_node(s.candidate->root) || s.candidate->quality!=s.quality ||
       s.candidate->fps!=(s.fps>0?s.fps:s.candidate->source_fps));
  QString state=s.outcome;
  if(s.busy && s.job_serial==s.serial)state=s.loading?QStringLiteral("Loading in Skottie…"):QStringLiteral("Converting captured scope…");
  if(state.isEmpty())state=s.playing?QStringLiteral("Playing"):QStringLiteral("Paused");
  if(stale)state+=QStringLiteral(" · STALE captured revision — refresh to update");
  if(loaded && !s.outcome.isEmpty())state+=QStringLiteral(" · Showing last-good capture");
  s.status->setText(state);setProperty("skottieBusy",s.busy);setProperty("skottieLoaded",loaded);setProperty("skottieFrame",s.frame);
  if(s.animation) {
    const auto timing=s.animation->timing();setProperty("skottieLoadMs",s.load_ms);
    setProperty("skottieMaxSeekMs",timing.max_seek_ms);setProperty("skottieMaxRenderMs",timing.max_render_ms);setProperty("skottieFramesDrawn",qulonglong(timing.frames));
  }
  s.play->setEnabled(loaded);s.scrub->setEnabled(loaded);s.play->setText(s.playing?QStringLiteral("Pause"):QStringLiteral("Play"));
  s.cancel->setEnabled(s.busy || s.pending.has_value());s.refresh->setEnabled(s.editor.session.document().contains_node(s.requested_root));
  QString info=QString::fromUtf8(renderer::skottie_preview_profile);
  if(loaded) {
    const auto& c=*s.candidate;
    info=QStringLiteral("%1 · %2 · %3 × %4 · %5 fps · Revision %6\n%7\n%8 bytes · %9 Final sample · Eval %10 ms · Convert %11 ms · Origin (%12, %13) · Load %14 ms")
        .arg(QString::fromStdString(c.name),c.root==c.artboard?QStringLiteral("Artboard"):QStringLiteral("Object subtree / transparent"))
        .arg(c.width).arg(c.height).arg(c.fps).arg(c.source_revision).arg(info).arg(qulonglong(c.json.size()))
         .arg(qulonglong(c.evaluated_samples)).arg(c.evaluation_ms,0,'f',1).arg(c.conversion_ms,0,'f',1).arg(c.origin.x).arg(c.origin.y).arg(s.load_ms,0,'f',1);
    info+=QStringLiteral(" · %1 quality").arg(QString::fromStdString(std::string(application::lottie_quality_name(c.quality))));
    s.time->setText(QStringLiteral("%1 s · %2 f · source %3 f").arg(s.frame/c.fps,0,'f',2).arg(s.frame,0,'f',2)
        .arg(c.source_start+s.frame*c.source_fps/c.fps,0,'f',2));
    const QSignalBlocker blocker(s.scrub);const double span=c.output_frame(c.source_end);
    s.scrub->setValue(span>0?int(std::min(10000.,s.frame/span*10000)):0);
  } else s.time->setText(QStringLiteral("—"));
  s.info->setText(info);
}
} // namespace vecto::ui::windows
