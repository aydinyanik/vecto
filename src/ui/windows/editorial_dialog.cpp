#include "editorial_dialog.hpp"
#include "window_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "file_browser_dialog.hpp"
#include "ui_theme.hpp"
#include "vecto/otio/editorial.hpp"
#ifdef VECTO_VIDEO_MEDIA
#include "vecto/application/video_media.hpp"
#endif
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QTimer>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QLabel>
#include "product_dialog.hpp"
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QVBoxLayout>
#include <future>

namespace vecto::ui::windows {
namespace {
class Preparation final : public QDialog {
 public:
  Preparation(QWidget* parent, const QString& title, std::stop_source& stop) : QDialog(parent), stop_(stop) {
    setWindowTitle(title); setObjectName("OtioPreparation"); setStyleSheet(product_theme());
    auto* layout=new QVBoxLayout(this); label_=new QLabel(title,this); layout->addWidget(label_);
    auto* progress=new QProgressBar(this); progress->setRange(0,0); layout->addWidget(progress);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Cancel,this); layout->addWidget(buttons);
    install_title_bar(*this,{},true);
    connect(buttons,&QDialogButtonBox::rejected,this,&Preparation::reject); setModal(true);
  }
  void reject() override { stop_.request_stop(); label_->setText("Cancelling…"); }
 private: std::stop_source& stop_; QLabel* label_{};
};
template<class T> T wait(std::future<T>& work,QWidget* parent,const QString& title,std::stop_source& stop) {
  Preparation progress(parent,title,stop); QTimer timer;
  QObject::connect(&timer,&QTimer::timeout,&progress,[&] {
    if(work.wait_for(std::chrono::seconds(0))==std::future_status::ready) progress.accept();
  });
  timer.start(30); progress.exec(); timer.stop(); return work.get();
}
bool report(QWidget* parent,const QString& title,const std::vector<std::string>& lines) {
  QDialog dialog(parent); dialog.setObjectName("OtioImportReport"); dialog.setWindowTitle(title);
  dialog.setStyleSheet(product_theme()); dialog.resize(720,420);
  auto* layout=new QVBoxLayout(&dialog); auto* text=new QPlainTextEdit(&dialog); text->setReadOnly(true);
  QStringList details; for(const auto& line:lines) details.push_back(QString::fromStdString(line));
  text->setPlainText(details.join('\n')); layout->addWidget(text);
  auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog); layout->addWidget(buttons);
  QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
  QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
  install_title_bar(dialog,{},true);
  return dialog.exec()==QDialog::Accepted;
}
}
PreparedOtioImport prepare_otio_import(const QString& file,double rate,const core::Document& base,const core::Uuid& active,std::stop_token token) {
  QFile input(file);
  if(!input.open(QIODevice::ReadOnly) || input.size()<=0 || input.size()>32LL*1024*1024)
    throw std::runtime_error("OTIO file is unreadable, empty or exceeds 32 MiB");
  const auto bytes=input.readAll(); if(bytes.size()!=input.size()) throw std::runtime_error("OTIO file changed while reading");
  auto source=std::filesystem::path(QFileInfo(file).absoluteFilePath().toStdU16String());
  auto prepared=otio::parse_editorial({bytes.constData(),static_cast<std::size_t>(bytes.size())},source,rate,token);
  std::function<void(core::EditorialImport&)> prepare_media = [&](core::EditorialImport& sequence) {
  bool dimensions{};
  for(auto& track:sequence.tracks) for(auto& image:track.clips) {
    if(token.stop_requested()) throw std::runtime_error("Cancelled");
    if(image.video->editorial->missing_reference) continue;
    try {
#ifdef VECTO_VIDEO_MEDIA
      auto media=application::prepare_video_media(image,token);
      image.digest=std::move(media.digest); image.interpretation=std::move(media.interpretation);
      image.width=media.width; image.height=media.height; image.video=std::move(media.video);
      image.video_source=std::move(media.video_source); image.recording_source=std::move(media.recording_source);
      image.audio_source=std::move(media.audio_source);
      if(!dimensions && !core::is_editorial_audio(image)) { sequence.width=image.width; sequence.height=image.height; dimensions=true; }
#else
      throw std::runtime_error("Video decoding unavailable on this platform");
#endif
    } catch(const std::exception& e) {
      if(token.stop_requested()) throw;
      prepared.report.push_back(image.name+": unresolved media placeholder — "+e.what());
    }
  }
  for(auto& track:sequence.tracks) for(auto& placement:track.compositions) {
    prepare_media(*placement.source);
    if(!dimensions) { sequence.width=placement.source->width; sequence.height=placement.source->height; dimensions=true; }
  }
  };
  prepare_media(prepared);
  prepared.report.insert(prepared.report.begin(),"New artboard: "+prepared.name+" · "+std::to_string(prepared.intent.origin.rate)+" fps · "+std::to_string(prepared.tracks.size())+" Video tracks");
  auto candidate=core::prepare_editorial_import(base,active,prepared,token);
  return {std::move(candidate),std::move(prepared.report)};
}
bool write_otio_file(const QString& file,const std::string& text,std::stop_token token) {
  QSaveFile output(file);
  if(!output.open(QIODevice::WriteOnly) || output.write(text.data(),static_cast<qint64>(text.size()))!=static_cast<qint64>(text.size()))
    throw std::runtime_error("Unable to write OTIO file");
  if(token.stop_requested()) { output.cancelWriting(); return false; }
  if(!output.commit()) throw std::runtime_error("Unable to atomically publish OTIO file");
  return true;
}
bool import_editorial_dialog(core::EditorServices& editor,QWidget* parent,QString file) {
  if(file.isEmpty()) file=run_file_browser(parent,{.mode=FileBrowserMode::open,.title=QStringLiteral("Import OpenTimelineIO into a new artboard"),.filters=QStringLiteral("OpenTimelineIO (*.otio)")});
  if(file.isEmpty()) return false;
  const auto session=editor.session.document_session_generation(), revision=editor.session.document().mutation_revision();
  const auto rate=editor.timeline.active_timeline().fps; std::stop_source stop;
  try {
    auto work=std::async(std::launch::async,[file,rate,base=editor.session.document(),active=editor.session.active_artboard_id(),token=stop.get_token()] {
      return prepare_otio_import(file,rate,base,active,token);
    });
    auto prepared=wait(work,parent,"Preparing OpenTimelineIO media…",stop);
    if(stop.stop_requested() || !report(parent,"Review OpenTimelineIO import",prepared.report)) return false;
    if(editor.session.document_session_generation()!=session || editor.session.document().mutation_revision()!=revision)
      throw std::runtime_error("Document changed during OTIO preparation; import again");
    const auto result=editor.editorial.import_editorial(std::move(prepared.document));
    if(!result.ok) throw std::runtime_error(result.message);
    return true;
  } catch(const std::exception& e) {
    if(!stop.stop_requested()) show_message(parent,DialogTone::error,"OTIO import failed",QString::fromUtf8(e.what()));
    return false;
  }
}
bool export_editorial_dialog(core::EditorServices& editor,QWidget* parent,QString file) {
  std::stop_source stop;
  try {
    auto work=std::async(std::launch::async,[document=editor.session.document(),board=editor.session.active_artboard_id()] { return otio::serialize_editorial(document,board); });
    auto prepared=wait(work,parent,"Preparing editable OpenTimelineIO…",stop);
    if(stop.stop_requested() || !report(parent,"Review editable OTIO export",prepared.report)) return false;
    if(file.isEmpty()) file=run_file_browser(parent,{.mode=FileBrowserMode::save,.title=QStringLiteral("Export editable OpenTimelineIO"),.filters=QStringLiteral("OpenTimelineIO (*.otio)")});
    if(file.isEmpty()) return false;
    if(!file.endsWith(".otio",Qt::CaseInsensitive)) file+=".otio";
    auto save=std::async(std::launch::async,[file,text=std::move(prepared.json),token=stop.get_token()] {
      return write_otio_file(file,text,token);
    });
    return wait(save,parent,"Saving OpenTimelineIO…",stop);
  } catch(const std::exception& e) { show_message(parent,DialogTone::error,"OTIO export failed",QString::fromUtf8(e.what())); return false; }
}
} // namespace vecto::ui::windows
