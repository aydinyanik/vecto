struct OutputPanel::State final {
  explicit State(core::EditorServices& e) : editor(e) {
    worker=std::jthread([this](std::stop_token stop) {
      renderer::OutputRenderer output;
      for (;;) {
        std::function<void(renderer::OutputRenderer&)> task;
        {
          std::unique_lock lock(mutex);
          if (!wake.wait(lock,stop,[this]{return bool(pending);})) return;
          task=std::exchange(pending,{});
        }
        task(output);
        task={}; // Retire captures before UI admission/dispatch of another job.
        worker_idle.store(true);
      }
    });
  }
  core::EditorServices& editor;
  ScrubbableDoubleSpinBox *scale{}, *width{}, *height{}, *jpeg_quality{}, *png_compression{}, *exr_dwa_level{};
  ScrubbableDoubleSpinBox* svg_raster_scale{};
  QComboBox *sizing{}, *format{}, *precision{}, *exr_compression{}, *bit_depth{};
  QFormLayout* format_fields{};
  std::unique_ptr<OutputAv1Controls> av1;
  std::unique_ptr<OutputFfmpegControls> ffmpeg;
  std::unique_ptr<OutputPdfControls> pdf;
  std::unique_ptr<OutputPixelArtControls> pixel_art;
  QComboBox *range_mode{}, *collision{};
  QCheckBox* otio_sidecar{};
  ScrubbableDoubleSpinBox *range_start{}, *range_end{}, *range_step{};
  // One destination path (folder, filename pattern and extension) above the tabs.
  QLineEdit* output_path{};
  QComboBox* output_extension{};
  bool path_invalid{};  // the typed path names no format or holds an unknown token
  OutputChannelPicker* channels{};  // Material artboards only (procedural-materials.md 11)
  QLabel* channels_label{};
  QLabel *range_summary{}, *range_fps{};
  QListWidget* artboards{};
  QTreeWidget* render_settings{};
  int artboard_scope{}, setting_scope{};
  QActionGroup *artboard_modes{}, *queue_modes{};
  QToolButton* queue_mode_button{};
  std::vector<QPushButton*> setting_actions;
  ArtboardSettingsFields* artboard_fields{};
  QTabWidget* settings_tabs{};
  QComboBox *size_preset{}, *background_mode{};
  CompactAppearanceColorControl* background_color{};
  core::Color color_before;
  ScrubbableDoubleSpinBox *timeline_start{}, *timeline_end{}, *timeline_fps{}, *timeline_shutter{};
  QComboBox* preset_choice{};
  QPushButton *save_preset{}, *manage_preset{};
  std::vector<NamedOutputPreset> named_presets;
  QComboBox* preview_artboard{};
  QLabel *artboard_count{}, *frame_info{}, *color_info{}, *destination_info{};
  std::uint64_t artboard_session{};
  core::RasterExportPreset draft{}, committed{};
  core::ArtboardRenderValues values, values_baseline;
  core::RenderRequestSettings request, request_baseline;
  core::Uuid target, setting;
  std::uint64_t session{};
  std::function<void()> changed;
  [[nodiscard]] core::RasterExportPreset preset() const { return draft; }
  [[nodiscard]] core::ArtboardRenderValues render_values() const {
    auto result=values; result.output_preset=draft; return result;
  }
  [[nodiscard]] bool dirty() const { return render_values()!=values_baseline || request!=request_baseline; }
  QLabel *status{}, *preset_state{};
  OutputProgressBar* progress{};
  OutputPreview* preview{};
  QPushButton *render{}, *cancel{}, *undo{}, *redo{}, *draft_preview{}, *batch{}, *retry{}, *discard{}, *apply_many{};
  std::shared_ptr<application::OutputBatch> retained, active;
  std::deque<std::shared_ptr<application::OutputBatch>> waiting;
  QListWidget* queue_list{};
  QLabel *queue_summary{}, *queue_notice{};
  QPushButton *pause_queue{}, *remove_waiting{}, *clear_waiting{};
  bool queue_paused{}, submitting{};
  QComboBox* recent_results{};
  QPushButton *waiting_details{}, *current_details{}, *open_output_folder{}, *result_details{}, *clear_results{};
  QPushButton* open_output_pdf{};  // Opens completed PDFs in the installed reader.
  OutputJobDetails* details{};
  std::deque<application::OutputJobSummary> recent_jobs;
  std::optional<application::OutputJobSummary> current_progress;
  std::atomic<bool> worker_idle{true};
  std::atomic<unsigned> board_complete{}, board_total{};
  QTimer* timer{};
  struct Completion {
    QString message; QImage preview; bool available{}, file_published{}, successful{};
    std::optional<application::OutputJobSummary> job_summary;
  };
  std::mutex mutex;
  std::condition_variable_any wake;
  std::function<void(renderer::OutputRenderer&)> pending;
  std::stop_source job_stop;
  std::optional<Completion> completion;
  std::optional<application::OutputJobSummary> pending_progress; // Protected by mutex.
  std::atomic<int> stage{};
  std::atomic<std::uint64_t> rows_complete{};
  std::atomic<std::uint64_t> rows_total{};
  std::atomic<unsigned> traced_samples{}, traced_target{}; // Path tracing 3D (stage 6).
  bool busy{}, cancelling{};
  // Last member: join before mutex/result destruction.
  std::jthread worker;
};
