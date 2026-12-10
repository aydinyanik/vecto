#pragma once
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "lottie_export_window.hpp"
#include "vecto/application/lottie_delivery.hpp"
#include "vecto/application/lottie_preview.hpp"
#include <QtWidgets/QBoxLayout>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QTreeWidget>
#include "skottie_preview_window.hpp"
#include <atomic>
#include <array>
#include <future>
#include <thread>
#include <QtCore/QList>
#include <QtCore/QPointer>
#include <QtWidgets/QPushButton>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
struct LottieExportWindow::State {
  explicit State(core::EditorServices& value):editor(value),session(value.session.document_session_generation()) {}
  core::EditorServices& editor;
  std::function<void(core::Uuid)> locate;
  std::function<renderer::TransparencyBackground()> background;
  QPointer<SkottiePreviewWindow> skottie;
  QTimer* timer{};
  std::optional<core::Uuid> preview_root,primary;
  std::uint64_t session{}, job_session{}, job_revision{}, preview_revision{}, selection_generation{};
  core::Uuid job_artboard, preview_artboard;
  application::LottieQuality job_quality{},preview_quality{};
  application::LottieAssetDelivery job_delivery{},preview_delivery{};
  double job_fps{},preview_fps{},preview_source_fps{};
  bool busy{}, canceling{}, publishing{}, report_file{}, opened_browser{}, syncing{};
  std::atomic<application::LottiePhase> phase{application::LottiePhase::scanning};
  QString pending_export, staged_path;
  QLabel *title{}, *header{}, *summary{}, *status{}, *empty{}, *analysis_state{}, *report_note{}, *quality_summary{};
  QLabel *detail_icon{}, *detail_name{}, *detail_status{}, *breadcrumb{}, *reason_title{}, *reason{}, *advice{}, *source_info{};
  std::array<QLabel*,5> summary_values{}, cost_values{};
  std::array<QWidget*,5> summary_cells{};
  std::array<QLabel*,7> impact_values{};
  QWidget *heading{}, *profile{}, *footer_actions{}, *footer{}, *detail{}, *detail_body{}, *hierarchy_header{};
  QGridLayout *heading_layout{}, *summary_layout{}, *footer_layout{};
  QBoxLayout *detail_actions{}, *search_layout{};
  // Per-row recipe choices for the selected breakdown rows (Mixed when they differ).
  QWidget* choices_row{};
  QComboBox* raster_density{};
  QWidget* density_choice{};
  QComboBox* output_choice{};
  QTabBar *order{}, *compact_tabs{};
  bool compact{};
  QList<int> wide_sizes{340,724,412};
  QLineEdit* search{};
  QComboBox *filter{}, *quality{}, *fps{}, *delivery{};
  // LOTTIE-008 delivery recipe: target profile, named recipes, size budget and
  // window-local recipe history. None of it is document state or history.
  QComboBox *target{}, *recipe{}, *budget{}, *choices{};
  QPushButton *save_recipe{}, *delete_recipe{}, *recipe_undo{}, *recipe_redo{}, *apply_choice{};
  QLabel* budget_state{};
  QWidget* budget_bar{};
  std::vector<application::LottieRecipe> recipes, undo, redo;
  application::LottieRecipe draft, job_recipe, candidate_recipe;
  std::shared_ptr<const application::LottieDeliveryMeasurement> measurement;
  bool applying{};
  QSplitter* splitter{};
  QTreeWidget *hierarchy{}, *report{};
  QPushButton *analyze{}, *cancel{}, *export_json{}, *save_report{}, *preview{}, *native_preview{}, *preview_conversion{}, *locate_button{};
  std::shared_ptr<const application::LottieCandidate> candidate;
  // The capture `candidate` was analyzed from (absent for a failed capture).
  std::shared_ptr<const application::OutputSnapshot> capture;
  std::unique_ptr<application::LottiePreviewHost> host;
  // Finished candidates of the current capture (session, revision, artboard), keyed by
  // their output settings; most recent first and bounded by count and bytes.
  struct Cached {
    std::uint64_t session{}, revision{};
    core::Uuid artboard;
    application::LottieRecipe recipe;
    std::shared_ptr<const application::LottieCandidate> candidate;
    std::optional<std::size_t> transfer_bytes;
  };
  static constexpr std::size_t cache_entries=8, cache_bytes=256ull<<20;
  std::vector<Cached> cache;
  // Adds finished candidates that still match the open capture, then enforces the bounds.
  void remember(std::vector<Cached> entries);
  struct Completion {
    std::shared_ptr<const application::LottieCandidate> candidate;
    std::unique_ptr<application::LottiePublication> publication;
    std::shared_ptr<const application::LottieDeliveryMeasurement> measurement;
    // Candidates this job analyzed or measured, for the cache.
    std::vector<Cached> analyzed;
    std::shared_ptr<const application::OutputSnapshot> capture;
    QString error;
    bool reused{};
  };
  std::future<Completion> completion;
  std::jthread worker;
  application::LottieQuality selected_quality() const {
    return static_cast<application::LottieQuality>(quality->currentData().toInt());
  }
  // Output configuration: embedded data-URI images or sidecar PNG files.
  application::LottieAssetDelivery selected_delivery() const {
    return static_cast<application::LottieAssetDelivery>(delivery->currentData().toInt());
  }
  // 0 keeps the artboard's playback FPS.
  double selected_fps() const {return fps->currentData().toDouble();}
  bool fps_matches(const application::LottieCandidate& c) const {
    return c.fps==(selected_fps()>0?selected_fps():c.source_fps);
  }
  application::LottieRecipe selected_recipe() const {
    application::LottieRecipe value=draft;
    value.profile=target->currentData().toString().toStdString();value.quality=selected_quality();value.fps=selected_fps();
    value.delivery=selected_delivery();value.budget_bytes=std::size_t(budget->currentData().toULongLong());return value;
  }
  bool stale() const {
    return candidate && (!candidate_recipe.same_draft(selected_recipe()) || candidate->source_revision!=editor.session.document().mutation_revision() ||
        candidate->artboard!=editor.session.active_artboard_id() || session!=editor.session.document_session_generation() || candidate->quality!=selected_quality() || !fps_matches(*candidate) ||
        candidate->delivery!=selected_delivery());
  }
};
} // namespace vecto::ui::windows
