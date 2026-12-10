#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document_intents.hpp"
#include <QtWidgets/QDialog>
#include <memory>
#include <functional>

class QVBoxLayout;
namespace vecto::application { struct OutputBatch; struct OutputJobSummary; struct OutputFrameRange; }
namespace vecto::ui::windows {
class OutputPanel final : public QDialog {
 public:
  explicit OutputPanel(core::EditorServices&, QWidget* parent = nullptr, std::function<void()> changed = {});
  ~OutputPanel() override;
  void reject() override;
  void request_render(bool queue_only);
  // Queues a prepared handoff batch (Stage 12d layer sequences and cel images) and starts
  // the queue when it is idle. Throws when the queue is full.
  void enqueue_handoff(std::shared_ptr<application::OutputBatch> job);
 protected:
  void showEvent(QShowEvent*) override;
 private:
  struct State;
  struct Target {
    core::ArtboardIntent board;
    core::Uuid setting;
    std::string name;
    core::RenderRequestSettings request;
  };
  std::unique_ptr<State> state_;
  void submit_preview();
  void submit_output(bool queue_only);
  void setup_request(QVBoxLayout* frame_rows, QVBoxLayout* destination_rows, QVBoxLayout* path_rows);
  void refresh_request();
  // The path field shows folder/filename.extension; `force` replaces text being typed.
  void refresh_output_path(bool force);
  void edit_output_path(const QString& text);
  void choose_output_extension(const QString& extension);
  // False when the user declines replacing existing image-sequence files.
  bool confirm_sequence_overwrite(const application::OutputBatch&);
  void set_request(const core::RenderRequestSettings&);
  // The Channels picker follows the target artboard's Material (procedural-materials.md 11).
  void refresh_channels();
  void request_changed();
  void setup_render_settings(QVBoxLayout* rows, QVBoxLayout* footer);
  void setup_artboard_settings(QVBoxLayout* rows, QVBoxLayout* timeline_rows, QVBoxLayout* color_rows);
  void refresh_render_settings();
  void load_render_setting(const core::ArtboardIntent&, const core::Uuid&);
  void refresh_artboard_settings();
  void edit_render_setting(int action);
  void setup_presets();
  void rebuild_presets();
  void refresh_preset_selection();
  void use_preset(int index);
  void save_preset_as();
  void manage_presets();
  void choose_output_folder();
  std::vector<Target> output_targets() const;
  application::OutputFrameRange output_range(const Target&) const;
  void start_output(std::shared_ptr<application::OutputBatch>, bool preview_only);
  void setup_queue(QWidget*, QVBoxLayout*);
  QWidget* setup_queue_button();
  void set_queue_scope(int artboards, int settings);
  void refresh_queue();
  void setup_artboards(QWidget*, QVBoxLayout*);
  void refresh_artboards();
  std::vector<core::Uuid> checked_artboards() const;
  void setup_job_details(QWidget*, QVBoxLayout*);
  void refresh_job_details();
  void remember_job(application::OutputJobSummary);
  void view_job(const application::OutputJobSummary&);
  void dispatch_queue();
  void enqueue_output(std::shared_ptr<application::OutputBatch>);
  void poll();
  void summarize();
  void set_draft(core::RasterExportPreset);
  void apply_settings();
  void apply_settings_to_artboards();
  void navigate_settings_history(bool redo, QWidget* focus = nullptr);
};
} // namespace vecto::ui::windows
