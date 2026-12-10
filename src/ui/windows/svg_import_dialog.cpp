#include "svg_import_dialog.hpp"
#include "svg_import_prepare.hpp"
#include "product_dialog.hpp"
#include "ui_theme.hpp"
#include "vecto/application/svg_import.hpp"
#include "vecto/application/psd_import.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QPointer>
#include <QtCore/QStringList>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>

namespace vecto::ui::windows {
namespace {
using Prepared=PreparedSvgImport;
// Layered PSD sources are linked, so the whole file is retained once for all layers; a large one
// stays on disk (its size and time), and its layers decode from the file.
std::shared_ptr<const core::ImageOriginal> read_photoshop(QFile& input) {
  auto source=std::make_shared<core::ImageOriginal>();
  if (input.size()>qint64(core::image_limits::resident_source_bytes)) {
    std::error_code error;
    const auto path=std::filesystem::path(input.fileName().toStdU16String());
    const auto modified=std::filesystem::last_write_time(path,error);
    if (error) throw std::runtime_error("Photoshop document is unreadable");
    source->file_size=std::uint64_t(input.size()); source->file_time=modified.time_since_epoch().count();
    return source;
  }
  source->bytes.resize(std::size_t(input.size()));
  if (input.read(reinterpret_cast<char*>(source->bytes.data()),input.size())!=input.size())
    throw std::runtime_error("Photoshop document could not be read completely");
  return source;
}
}
bool photoshop_file(const QString& file) {
  const auto suffix=QFileInfo(file).suffix().toLower();
  return suffix==QStringLiteral("psd") || suffix==QStringLiteral("psb");
}
QString photoshop_notes(const application::PsdImport& psd) {
  QStringList notes;
  if (psd.flattened) notes << QStringLiteral("Placed the flattened composite: layers import from RGB and grayscale documents only.");
  if (psd.skipped_layers) notes << QStringLiteral("%1 adjustment, fill or empty layers were skipped.").arg(psd.skipped_layers);
  if (psd.masks) notes << QStringLiteral("%1 layer masks were ignored.").arg(psd.masks);
  if (psd.clipped) notes << QStringLiteral("%1 clipped layers were placed unclipped.").arg(psd.clipped);
  if (psd.effects) notes << QStringLiteral("%1 layers with layer effects were placed without them.").arg(psd.effects);
  if (psd.unmapped_blends) notes << QStringLiteral("%1 Dissolve or unknown blend modes became Normal.").arg(psd.unmapped_blends);
  return notes.join('\n');
}
PreparedSvgImport prepare_svg_import(const QString& file,const QString& resource_directory,const QString& name) {
  const bool psd=photoshop_file(file);
  QFile input(file);
  if (!input.open(QIODevice::ReadOnly) || input.size()<=0 || (!psd && input.size()>64LL*1024*1024))
    throw std::runtime_error(psd ? "Photoshop document is unreadable or empty" : "SVG is unreadable, empty, or exceeds 64 MiB");
  Prepared result;
  const auto artwork_name=(name.isEmpty()?QFileInfo(file).completeBaseName():name).toUtf8().toStdString();
  if (psd) {
    const auto locator=QFileInfo(file).absoluteFilePath().toUtf8().toStdString();
    result.psd=application::decode_psd(read_photoshop(input),locator,artwork_name);
    result.artwork=std::move(result.psd->artwork);
  } else {
    const auto bytes=input.readAll();
    if (bytes.size()!=input.size()) throw std::runtime_error("SVG could not be read completely");
    result.artwork=application::decode_svg({reinterpret_cast<const std::uint8_t*>(bytes.constData()),std::size_t(bytes.size())},
                                          (resource_directory.isEmpty()?QFileInfo(file).absolutePath():resource_directory).toUtf8().toStdString());
  }
  result.artwork.name=artwork_name;
  ImageLinkJob::SourceMemo sources;
  std::size_t decoded{};
  const auto prepare=[&](auto&& self,application::SvgImportNode& node)->void {
    if (node.kind==application::SvgImportNode::Kind::image) {
      auto image=ImageLinkJob::prepare(node.image,false,{},result.images,&sources);
      if (result.images.emplace(core::image_content_key(image.intent),image.pixels).second &&
          (decoded+=core::image_pixel_bytes(*image.pixels))>core::image_limits::decoded_budget())
        throw std::runtime_error("Imported images exceed the " +
            core::image_limits::budget_text(core::image_limits::decoded_budget()) + " decoded image limit");
      node.image=std::move(image.intent);
    }
    for (auto& child:node.children) self(self,child);
  };
  prepare(prepare,result.artwork.root);
  return result;
}
namespace {
// Owns the import worker. The parser has no stop point, so Cancel abandons the
// job to its owner window, which discards the result once the worker ends. The
// destructor waits for the bounded worker, so it never outlives the window.
class SvgImportJob final:public QObject {
 public:
  using QObject::QObject;
  ~SvgImportJob() override { if (work.valid()) work.wait(); }
  std::future<Prepared> work;
  QPointer<QDialog> dialog;
  bool done{},abandoned{};
  void finish() { done=true; if (abandoned) deleteLater(); else if (dialog) dialog->accept(); }
};
}
bool import_svg_dialog(core::EditorServices& editor,QWidget* parent,QString file,bool new_artboard,core::CreationMode mode,
                       QString resource_directory,QString name) {
  if (file.isEmpty()) return false;
  const auto session=editor.session.document_session_generation();
  const auto revision=editor.session.document().mutation_revision();
  try {
  // Without an owner window an abandoned worker could outlive the application.
  QWidget* owner=parent?parent->window():nullptr;
  // Without an owner the import cannot be abandoned, so it offers no Cancel.
  const bool psd=photoshop_file(file);
  ProgressDialog progress(parent,psd?QStringLiteral("Place Photoshop Layers"):QStringLiteral("Import SVG"),
                          psd?QStringLiteral("Reading Photoshop layers…"):QStringLiteral("Reading SVG and preparing editable artwork…"),
                          owner?QStringLiteral("Cancel"):QString{});
  auto job=std::make_unique<SvgImportJob>();
  job->dialog=&progress;
  job->work=std::async(std::launch::async,[file,resource_directory,name,job=job.get()] {
    // Report completion from the event loop once the worker ends, even on
    // failure; the job outlives the worker because its destructor waits.
    struct Finished {
      SvgImportJob* job;
      ~Finished() { QMetaObject::invokeMethod(job,[job=job] { job->finish(); },Qt::QueuedConnection); }
    } finished{job};
    return prepare_svg_import(file,resource_directory,name);
  });
  progress.setObjectName("SvgImportProgress");
  progress.setWindowModality(Qt::ApplicationModal);
  // The queued completion is delivered inside exec().
  progress.exec();
  if (!job->done && owner) { job->abandoned=true; job.release()->setParent(owner); return false; } // Cancelled.
    auto prepared=job->work.get();
    if (editor.session.document_session_generation()!=session || editor.session.document().mutation_revision()!=revision)
      throw std::runtime_error("Document changed during SVG import; please retry");
    const auto result=editor.creation.import_svg(prepared.artwork,new_artboard,mode,
                                                 prepared.psd?"Place Photoshop Layers":"Import SVG");
    if (!result.ok) throw std::runtime_error(result.message);
    for (auto& [key,pixels]:prepared.images) editor.images.publish_image(key,std::move(pixels));
    if (prepared.psd) {
      if (const auto notes=photoshop_notes(*prepared.psd); !notes.isEmpty())
        show_message(parent,DialogTone::info,QStringLiteral("Photoshop layers placed"),notes);
    } else if (prepared.artwork.rasterized_scopes || prepared.artwork.outlined_texts)
      show_message(parent,DialogTone::info,QStringLiteral("SVG imported"),
          QStringLiteral("%1 unsupported object/group scopes were embedded as PNG.\n%2 text objects were converted to editable outlines.")
          .arg(prepared.artwork.rasterized_scopes).arg(prepared.artwork.outlined_texts));
    return true;
  } catch (const std::exception& error) {
    show_message(parent,DialogTone::error,photoshop_file(file)?QStringLiteral("Photoshop import failed"):QStringLiteral("SVG import failed"),
                 QString::fromUtf8(error.what()));
    return false;
  }
}
} // namespace vecto::ui::windows
