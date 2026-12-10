#include "lottie_export_window_state.hpp"
#include "application_settings.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QFile>
#include <QtGui/QCloseEvent>
#include "file_browser_dialog.hpp"
#include "lottie_export_widgets.hpp"
#include "lottie_rasterizer.hpp"
#include "ui_icons.hpp"
#include <QtCore/QSettings>
#include <QtGui/QDesktopServices>
#include <fstream>

namespace vecto::ui::windows {
namespace {
std::string resource(const char* path) {
  QFile file(QString::fromUtf8(path));
  if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("Bundled Lottie viewer resource is missing");
  return file.readAll().toStdString();
}
}
LottieExportWindow::LottieExportWindow(core::EditorServices& editor,QWidget* parent,std::function<void(core::Uuid)> locate,
    std::function<renderer::TransparencyBackground()> background)
    :QDialog(parent,Qt::Window|Qt::WindowMinMaxButtonsHint),state_(std::make_unique<State>(editor)) {
  auto& s=*state_;s.locate=std::move(locate);s.background=std::move(background);
  setup_layout();
  connect(s.analyze,&QPushButton::clicked,this,&LottieExportWindow::analyze);
  connect(s.cancel,&QPushButton::clicked,this,&LottieExportWindow::reject);
  connect(s.preview,&QPushButton::clicked,this,[this]{preview(false);});
  connect(s.native_preview,&QPushButton::clicked,this,&LottieExportWindow::preview_skottie);
  connect(s.preview_conversion,&QPushButton::clicked,this,[this]{preview(true);});
  connect(s.save_report,&QPushButton::clicked,this,[this]{choose_export(true);});
  connect(s.export_json,&QPushButton::clicked,this,[this]{choose_export(false);});
  connect(s.search,&QLineEdit::textChanged,this,&LottieExportWindow::filter_report);
  connect(s.filter,&QComboBox::currentIndexChanged,this,&LottieExportWindow::filter_report);
  connect(s.order,&QTabBar::currentChanged,this,&LottieExportWindow::rebuild_report);
  for(auto* tree:{s.hierarchy,s.report})connect(tree,&QTreeWidget::itemSelectionChanged,this,[this,tree] {
    auto& state=*state_;if(state.syncing)return;state.syncing=true;
    state.primary=state.editor.session.selection().primary;state.selection_generation=state.editor.session.selection_intent_generation();
    auto id=tree->currentItem()?tree->currentItem()->data(0,Qt::UserRole).toString():QString{};
    state.preview_root.reset();
    if(state.candidate)for(const auto& row:state.candidate->rows)if(row.id==id.toStdString()) {
      if(!row.source.text().empty())state.preview_root=row.source;break;
    }
    auto* other=tree==state.report?state.hierarchy:state.report;
    if(other==state.hierarchy && state.candidate)for(const auto& row:state.candidate->rows)
      if(QString::fromStdString(row.id)==id && !row.tag && row.id!=row.source.text()) { id=QString::fromStdString(row.source.text());break; }
    for(QTreeWidgetItemIterator it(other);*it;++it)if((*it)->data(0,Qt::UserRole).toString()==id) { other->setCurrentItem(*it);break; }
    state.syncing=false;details();
  });
  connect(s.locate_button,&QPushButton::clicked,this,[this] {
    auto& state=*state_;if(!state.candidate || !state.report->currentItem())return;
    const auto id=state.report->currentItem()->data(0,Qt::UserRole).toString().toStdString();
    for(const auto& row:state.candidate->rows)if(row.id==id && state.editor.session.document().contains_node(row.source))state.locate(row.source);
  });
  s.timer=new QTimer(this);s.timer->setInterval(80);connect(s.timer,&QTimer::timeout,this,&LottieExportWindow::poll);s.timer->start();
  rebuild_report();
}
LottieExportWindow::~LottieExportWindow() {if(!parentWidget())delete state_->skottie.data();}
void LottieExportWindow::showEvent(QShowEvent* event) {
  // Resume polling stopped while hidden; apply any session change before re-analysis.
  if(!state_->timer->isActive()) {poll();state_->timer->start();}
  state_->primary=state_->preview_root=state_->editor.session.selection().primary;
  state_->selection_generation=state_->editor.session.selection_intent_generation();
  QDialog::showEvent(event);if(!state_->busy && (!state_->candidate || state_->stale()))analyze();
}
void LottieExportWindow::analyze() {
  auto& s=*state_;if(s.busy)return;
  try {
    // Shared and immutable: the job copies it only to analyze, and it later renders Final comparison frames.
    const auto capture=std::make_shared<const application::OutputSnapshot>(application::capture_lottie(s.editor,s.editor.session.active_artboard_id()).output);
    s.job_session=s.editor.session.document_session_generation();s.job_revision=capture->source_revision;s.job_artboard=capture->artboard;
    s.job_quality=s.selected_quality();s.job_fps=s.selected_fps();s.job_delivery=s.selected_delivery();s.job_recipe=s.selected_recipe();
    s.busy=true;s.canceling=false;s.publishing=false;s.report_file=false;s.phase=application::LottiePhase::scanning;
    // Branch-scoped selective reconversion: the newest earlier candidate of this session,
    // artboard and output settings lends the work of branches no source change reached.
    std::shared_ptr<const application::LottieReuse> previous;
    for(const auto& c:s.cache)if(c.session==s.job_session && c.artboard==s.job_artboard && c.candidate->reuse &&
        c.recipe.quality==s.job_recipe.quality && c.recipe.fps==s.job_recipe.fps && c.recipe.delivery==s.job_recipe.delivery) {previous=c.candidate->reuse;break;}
    // Only candidates of this exact capture can stand in for an analysis.
    std::erase_if(s.cache,[&s](const State::Cached& c){return c.session!=s.job_session || c.revision!=s.job_revision || c.artboard!=s.job_artboard;});
    const auto hit=std::ranges::find_if(s.cache,[&s](const State::Cached& c){return c.recipe.same_output(s.job_recipe);});
    // A reused candidate that needs no budget alternatives completes without a worker.
    const bool immediate=hit!=s.cache.end() && (!s.job_recipe.budget_bytes || !hit->candidate->exportable() ||
        application::lottie_delivered_bytes(*hit->candidate)<=s.job_recipe.budget_bytes);
    auto promise=std::make_shared<std::promise<State::Completion>>();s.completion=promise->get_future();
    auto job=[&s,promise,capture,fps=s.job_fps,delivery=s.job_delivery,
        quality=s.job_quality,recipe=s.job_recipe,previous,reusable=s.cache,session=s.job_session,revision=s.job_revision,artboard=s.job_artboard](std::stop_token stop) mutable {
      State::Completion result;result.capture=capture;
      try {
        const auto snapshot=[&] {
          application::LottieSnapshot value{*capture,artboard,fps,delivery,lottie_rasterizer(),lottie_appearance_probe()};
          value.raster_density=recipe.raster_density;value.excluded=recipe.excluded;value.previous=previous;return value;
        };
        const auto find=[&](const application::LottieRecipe& wanted)->const State::Cached* {
          for(const auto* entries:{&reusable,&result.analyzed})
            for(const auto& entry:*entries)if(entry.recipe.same_output(wanted))return &entry;
          return nullptr;
        };
        std::shared_ptr<const application::LottieCandidate> candidate;std::optional<std::size_t> transfer;
        if(const auto* reused=find(recipe)) {candidate=reused->candidate;transfer=reused->transfer_bytes;result.reused=true;}
        if(!candidate)candidate=std::make_shared<const application::LottieCandidate>(application::analyze_lottie(snapshot(),quality,stop,[&s](auto phase){s.phase=phase;}));
        if(candidate->exportable()) {
          auto measurement=std::make_shared<application::LottieDeliveryMeasurement>();
          if(!transfer)transfer=lottie_ui::transfer_bytes(*candidate);
          measurement->transfer_bytes=*transfer;measurement->transfer_method=lottie_ui::transfer_method;
          // A budget measures alternatives of the same capture.
          if(recipe.budget_bytes && application::lottie_delivered_bytes(*candidate)>recipe.budget_bytes) {
            measurement->choices=application::measure_lottie_budget_choices(snapshot(),recipe,stop,
                [&](const application::LottieRecipe& option){const auto* entry=find(option);return entry?entry->candidate:nullptr;});
            // Measured alternatives join (or refresh) the cache; the report keeps only their numbers.
            for(auto& choice:measurement->choices) {
              const auto* known=find(choice.recipe);const auto known_transfer=known?known->transfer_bytes:std::nullopt;
              result.analyzed.push_back({session,revision,artboard,choice.recipe,std::move(choice.candidate),known_transfer});
            }
          }
          result.measurement=std::move(measurement);
        }
        result.analyzed.push_back({session,revision,artboard,recipe,candidate,transfer});
        result.candidate=std::move(candidate);
      }
      catch(const std::exception& error) { result.error=QString::fromUtf8(error.what()); }
      promise->set_value(std::move(result));
    };
    if(immediate) {job(std::stop_token{});poll();return;}
    s.worker=std::jthread(std::move(job));
  } catch(const std::exception& error) {
    s.pending_export.clear();
    // A failed refresh keeps the last completed analysis and its revision label.
    if(s.candidate && !s.candidate->rows.empty()) {
      s.status->setText(QStringLiteral("Refresh failed: %1 · Last completed analysis retained (source revision %2)")
          .arg(QString::fromUtf8(error.what())).arg(s.candidate->source_revision));
      refresh_actions();return;
    }
    auto failed=std::make_shared<application::LottieCandidate>();failed->diagnostic=error.what();failed->quality=s.selected_quality();
    failed->artboard=s.editor.session.active_artboard_id();failed->source_revision=s.editor.session.document().mutation_revision();
    s.candidate=std::move(failed);s.capture.reset();s.candidate_recipe=s.selected_recipe();s.measurement.reset();s.status->setText(QString::fromUtf8(error.what()));rebuild_report();
  }
  refresh_actions();
}
void LottieExportWindow::refresh_actions() {
  auto& s=*state_;const bool board=s.editor.session.document_open() && s.editor.session.document().find_artboard(s.editor.session.active_artboard_id())!=nullptr;
  if(s.primary!=s.editor.session.selection().primary || s.selection_generation!=s.editor.session.selection_intent_generation()) {
    s.primary=s.editor.session.selection().primary;s.preview_root=s.primary;s.selection_generation=s.editor.session.selection_intent_generation();
  }
  const bool root=s.editor.session.document_open() && s.preview_root &&
      (s.editor.session.document().find_artboard(*s.preview_root) || s.editor.session.document().object_of(*s.preview_root));
  s.native_preview->setEnabled(root);
  s.native_preview->setToolTip(root?QStringLiteral("Preview root: %1\nCapture the latest selection scope and play its actual Lottie JSON in Skottie.")
      .arg(QString::fromStdString(std::string(s.editor.session.document().name_of(*s.preview_root)))):
      QStringLiteral("Select an artboard or an editable object in the editor, hierarchy or report."));
  const bool candidate=bool(s.candidate), valid=candidate && s.candidate->exportable();
  s.analyze->setEnabled(board && !s.busy);s.quality->setEnabled(!s.busy);s.raster_density->setEnabled(!s.busy);s.output_choice->setEnabled(!s.busy);s.cancel->setVisible(s.busy);refresh_budget();
  s.export_json->setEnabled(board && candidate && !s.busy && (valid || s.stale()));
  s.preview->setEnabled(valid && !s.busy);s.save_report->setEnabled(candidate && !s.busy);
  s.preview_conversion->setEnabled(valid && !s.busy && s.report->currentItem());
  if(!candidate) {
    const auto* artboard=board?s.editor.session.document().find_artboard(s.editor.session.active_artboard_id()):nullptr;
    s.title->setText(artboard?QString::fromStdString(artboard->name):QStringLiteral("No artboard"));
    s.header->setText(board?QStringLiteral("Artboard analysis · Playback range · Scale 100%"):
        QStringLiteral("Open an artboard to analyze Lottie output."));
  }
  else {
    const auto& c=*s.candidate;
    s.title->setText(c.name.empty()?QStringLiteral("Artboard analysis"):QString::fromStdString(c.name));
    s.header->setText(QStringLiteral("Artboard analysis  ·  %1 × %2  ·  %3 fps  ·  %4 s  ·  %5%%6")
        .arg(c.width).arg(c.height).arg(c.fps).arg(c.duration_seconds(),0,'f',1)
        .arg(c.scale*100).arg(s.stale()?QStringLiteral("  ·  STALE"):QString{}));
    const auto* profile=application::find_lottie_profile(s.candidate_recipe.profile);
    s.header->setToolTip(QStringLiteral("Playback range %1–%2 at %3 fps · %4 output frames · Source revision %5 · %6")
        .arg(c.source_start).arg(c.source_end).arg(c.source_fps).arg(c.output_frames()).arg(c.source_revision)
        .arg(profile?QString::fromUtf8(profile->name.data(),qsizetype(profile->name.size()))+' '+QString::fromUtf8(profile->version.data(),qsizetype(profile->version.size())):QString{}));
  }
  const auto phase=static_cast<unsigned>(s.phase.load());
  static const char* phases[]{"Scanning…","Converting…","Measuring…"};
  s.analysis_state->setText(s.busy?(s.canceling?QStringLiteral("Canceling…"):s.publishing?QStringLiteral("Exporting…"):QString::fromUtf8(phases[phase])):
      s.stale()?QStringLiteral("Stale analysis · Refresh to export"):valid?QStringLiteral("Measured · Exact JSON bytes"):
      candidate?QStringLiteral("Partial · Export blocked"):QStringLiteral("Pending analysis"));
  s.analysis_state->setToolTip(candidate?QStringLiteral("Source revision %1 · %2 Final sample(s) · Evaluation %3 ms · Conversion %4 ms")
      .arg(s.candidate->source_revision).arg(qulonglong(s.candidate->evaluated_samples)).arg(s.candidate->evaluation_ms,0,'f',1).arg(s.candidate->conversion_ms,0,'f',1):QString{});
  const auto limits=application::lottie_tolerances(s.selected_quality());
  QString quality_text=QStringLiteral("%1 probe limits: curves %2% · RGB %3/255 · OKLab %4 · mapping %5 / %6 px")
      .arg(QString::fromStdString(std::string(application::lottie_quality_name(s.selected_quality()))))
      .arg(limits.scalar_relative*100).arg(limits.color_channel*255).arg(limits.color_oklab).arg(limits.mapping_coordinate).arg(limits.mapping_pixels);
  if(candidate) {
    const auto& c=*s.candidate;
    quality_text+=QStringLiteral("\n%1 measured probes: curves %2% · RGB %3/255 · OKLab %4 · mapping %5 / %6 px")
        .arg(QString::fromStdString(std::string(application::lottie_quality_name(c.quality))))
        .arg(c.curve_probe_error*100,0,'g',3).arg(c.color_channel_probe_error*255,0,'g',3).arg(c.color_probe_error,0,'g',3)
        .arg(c.mapping_coordinate_probe_error,0,'g',3).arg(c.mapping_pixel_probe_error,0,'g',3);
  }
  s.quality_summary->setText(quality_text);
  s.quality_summary->setToolTip(QStringLiteral("Adaptive conversion probe errors, not a continuous-time or cross-player pixel guarantee.\nAnimated color reserves RGB %1/255 and OKLab %2 for temporal fitting within the total color limits.")
      .arg(limits.temporal_color_channel*255).arg(limits.temporal_color_oklab));
  if(s.export_json->property("lottieExportEnabled")!=QVariant(s.export_json->isEnabled())) {
    s.export_json->setProperty("lottieExportEnabled",s.export_json->isEnabled());
    s.export_json->setIcon(ui_icon(s.export_json->isEnabled()?u"square-arrow-right-exit":u"lock",{20,20},s.export_json->isEnabled()?"#FFB34D":"#777A73",devicePixelRatioF()));
  }
  if(s.host)s.host->stale(s.preview_revision!=s.editor.session.document().mutation_revision() || s.preview_artboard!=s.editor.session.active_artboard_id() || s.preview_quality!=s.selected_quality() || s.preview_fps!=(s.selected_fps()>0?s.selected_fps():s.preview_source_fps) ||
      s.preview_delivery!=s.selected_delivery());
}
void LottieExportWindow::poll() {
  auto& s=*state_;
  // Hidden and idle: showEvent resumes polling.
  if(!isVisible() && !s.busy) {s.timer->stop();return;}
  if(s.session!=s.editor.session.document_session_generation()) {
    s.worker.request_stop();s.canceling=true;s.candidate.reset();s.capture.reset();s.cache.clear();s.host.reset();s.opened_browser=false;
    s.pending_export.clear();s.session=s.editor.session.document_session_generation();s.primary=s.preview_root=s.editor.session.selection().primary;rebuild_report();
  }
  refresh_actions();if(!s.busy)return;
  if(s.completion.wait_for(std::chrono::seconds(0))!=std::future_status::ready) {
    static const char* phases[]{"Scanning captured source…","Converting — Final evaluation / vector output…","Measuring serialized bytes…"};
    s.status->setText(s.canceling?QStringLiteral("Canceling… (Final evaluator calls finish at their next cancellation boundary)"):
        s.publishing?QStringLiteral("Writing same-filesystem temporary output…"):QString::fromUtf8(phases[static_cast<unsigned>(s.phase.load())]));return;
  }
  auto completion=s.completion.get();s.busy=false;s.remember(std::move(completion.analyzed));
  const bool changed=s.job_session!=s.editor.session.document_session_generation() || s.job_revision!=s.editor.session.document().mutation_revision() ||
      s.job_artboard!=s.editor.session.active_artboard_id() || s.job_quality!=s.selected_quality() || s.job_fps!=s.selected_fps() || s.job_delivery!=s.selected_delivery() ||
      (!s.publishing && !s.job_recipe.same_draft(s.selected_recipe()));
  if((s.job_quality!=s.selected_quality() || s.job_fps!=s.selected_fps() || s.job_delivery!=s.selected_delivery() ||
      (!s.publishing && !s.job_recipe.same_draft(s.selected_recipe()))) && !s.report_file && !s.canceling && s.job_session==s.editor.session.document_session_generation()) {analyze();return;}
  if(s.canceling) { s.status->setText(QStringLiteral("Canceled — last completed report retained."));s.pending_export.clear(); }
  else if(!completion.error.isEmpty()) { s.status->setText(completion.error);s.pending_export.clear(); }
  else if(changed && !s.report_file) {
    s.status->setText(QStringLiteral("Source changed during the operation; stale completion discarded. Analyze again."));
    if(!s.pending_export.isEmpty()) { analyze();return; }
  } else if(completion.publication) {
    try { completion.publication->commit();s.status->setText(QStringLiteral("Saved %1").arg(s.staged_path)); }
    catch(const std::exception& error) { s.status->setText(QString::fromUtf8(error.what())); }
    s.pending_export.clear();
  } else if(completion.candidate) {
    s.candidate=std::move(completion.candidate);s.capture=std::move(completion.capture);s.candidate_recipe=s.job_recipe;s.measurement=std::move(completion.measurement);rebuild_report();
    const auto& c=*s.candidate;
    s.status->setText(completion.reused?QStringLiteral("Reused the analysis of these settings · Source revision %1").arg(c.source_revision):
        c.unchanged_branches?QStringLiteral("Reconverted %1 of %2 branches · reused %3 fitted results of unchanged branches · Source revision %4")
            .arg(qulonglong(c.branches-c.unchanged_branches)).arg(qulonglong(c.branches)).arg(qulonglong(c.reused_results)).arg(c.source_revision):
        QStringLiteral("Last analysis just now · Source revision %1").arg(c.source_revision));
    s.status->setToolTip(QString::fromStdString(c.reuse_note));
    if(!s.pending_export.isEmpty()) {
      if(s.candidate->exportable()) { stage_file(s.pending_export,false);return; }
      s.pending_export.clear();
    }
  }
  refresh_actions();
}
void LottieExportWindow::State::remember(std::vector<Cached> entries) {
  for(auto& entry:entries) {
    if(!entry.candidate || entry.session!=editor.session.document_session_generation() ||
        entry.revision!=editor.session.document().mutation_revision() || entry.artboard!=editor.session.active_artboard_id())continue;
    std::erase_if(cache,[&](const Cached& c){return c.recipe.same_output(entry.recipe);});
    cache.insert(cache.begin(),std::move(entry));
  }
  // Keep the most recent entries within both bounds; the newest always survives.
  std::size_t bytes{},kept{};
  for(;kept<cache.size();++kept) {
    const auto& c=*cache[kept].candidate;
    bytes+=c.json.size();for(const auto& asset:c.assets)bytes+=asset.png.size();
    if(c.reuse)bytes+=application::lottie_reuse_bytes(*c.reuse);
    if(kept>=cache_entries || (kept && bytes>cache_bytes))break;
  }
  cache.erase(cache.begin()+std::ptrdiff_t(kept),cache.end());
}
void LottieExportWindow::preview(bool focused) {
  auto& s=*state_;if(!s.candidate || !s.candidate->exportable())return;
  try {
    if(!s.host) {
      s.host=std::make_unique<application::LottiePreviewHost>(resource(":/lottie/viewer.html"),resource(":/lottie/viewer.js"),resource(":/lottie/player.js"),resource(":/lottie/license.txt"));
      s.host->theme(lottie_ui::viewer_theme());
    }
    std::string source;
    if(focused && s.report->currentItem()) {
      const auto id=s.report->currentItem()->data(0,Qt::UserRole).toString().toStdString();
      for(const auto& row:s.candidate->rows)if(row.id==id)source=row.source.text();
    }
    // On-demand Final comparison frames come from the capture this candidate was analyzed from.
    application::LottieReferenceRenderer reference;
    if(s.capture && s.capture->source_revision==s.candidate->source_revision)
      reference=application::lottie_reference_renderer(s.capture,*s.candidate,lottie_rasterizer(),lottie_appearance_probe());
    s.host->publish(s.candidate,source,std::move(reference));s.host->stale(s.stale());
    s.preview_revision=s.candidate->source_revision;s.preview_artboard=s.candidate->artboard;s.preview_quality=s.candidate->quality;
    s.preview_fps=s.candidate->fps;s.preview_source_fps=s.candidate->source_fps;s.preview_delivery=s.candidate->delivery;
    const auto url=QUrl(QString::fromStdString(s.host->url()));
    if(!s.opened_browser)s.opened_browser=QDesktopServices::openUrl(url);
    s.status->setText((s.opened_browser?QStringLiteral("Preview updated. Open this URL again if the viewer was closed: "):
        QStringLiteral("Browser launch failed. Open this URL manually: "))+url.toString());
  } catch(const std::exception& error) { s.status->setText(QString::fromUtf8(error.what())); }
}
void LottieExportWindow::choose_export(bool report) {
  auto& s=*state_;if(!s.candidate || s.busy)return;
  const auto path=run_file_browser(this,{.mode=FileBrowserMode::save,
      .title=report?QStringLiteral("Save Lottie Report"):QStringLiteral("Export Lottie JSON"),.filters=QStringLiteral("JSON (*.json)"),
      .suggested_name=report?QStringLiteral("lottie-report.json"):QStringLiteral("animation.json"),.confirm_overwrite=false});
  if(path.isEmpty())return;
  if(!report && s.stale()) { s.pending_export=path;analyze();return; }
  stage_file(path,report);
}
void LottieExportWindow::stage_file(QString path,bool report) {
  auto& s=*state_;if(!s.candidate || s.busy)return;
  s.busy=true;s.canceling=false;s.publishing=true;s.report_file=report;s.staged_path=path;
  s.job_session=s.editor.session.document_session_generation();s.job_revision=s.candidate->source_revision;s.job_artboard=s.candidate->artboard;
  s.job_quality=s.candidate->quality;s.job_fps=s.selected_fps();s.job_delivery=s.candidate->delivery;
  if(!report)s.pending_export=path;
  const auto candidate=s.candidate;const auto recipe=s.candidate_recipe;
  const auto measurement=s.measurement?s.measurement:std::make_shared<const application::LottieDeliveryMeasurement>();auto promise=std::make_shared<std::promise<State::Completion>>();s.completion=promise->get_future();
  s.worker=std::jthread([promise,candidate,recipe,measurement,path,report](std::stop_token stop) {
    State::Completion result;
    try {
      const auto report_text=report?application::lottie_delivery_report(*candidate,recipe,*measurement):std::string{};
      const auto& bytes=report?report_text:candidate->json;
      // Sidecar PNGs are staged with the JSON and published before it, all or nothing.
      static const std::vector<application::LottieAsset> none;
      const auto& sidecars=!report && candidate->delivery==application::LottieAssetDelivery::sidecar?candidate->assets:none;
      auto publication=std::make_unique<application::LottiePublication>(std::filesystem::path(path.toStdU16String()),bytes,sidecars,stop);
      result.publication=std::move(publication);
    } catch(const std::exception& error) { result.error=QString::fromUtf8(error.what()); }
    promise->set_value(std::move(result));
  });refresh_actions();
}
void LottieExportWindow::preview_skottie() {
  refresh_actions();auto& s=*state_;if(!s.native_preview->isEnabled() || !s.preview_root)return;
  if(!s.skottie)s.skottie=new SkottiePreviewWindow(s.editor,parentWidget(),
      s.background?s.background():renderer::TransparencyBackground::checkerboard_dark);
  s.skottie->request(*s.preview_root,s.selected_quality(),s.selected_fps());
}
void LottieExportWindow::reject() {
  if(state_->busy) { state_->canceling=true;state_->worker.request_stop();return; }close();
}
void LottieExportWindow::closeEvent(QCloseEvent* event) {
  auto& s=*state_;s.canceling=true;s.worker.request_stop();s.pending_export.clear();s.host.reset();s.opened_browser=false;
  auto settings=application_settings();settings.setValue("lottie/geometry",saveGeometry());
  QVariantList widths;for(const int width:s.wide_sizes)widths.push_back(width);settings.setValue("lottie/paneWidths",widths);
  event->accept();hide();
}
} // namespace vecto::ui::windows
