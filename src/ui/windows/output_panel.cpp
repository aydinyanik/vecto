#include "hotkey_preferences.hpp"
#include "hotkey_context_menu.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "drawing_flip.hpp"
#include "output_panel.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "history_shortcuts.hpp"
#include "vecto/application/svg_export.hpp"
#include "output_preview.hpp"
#include "output_job_details.hpp"
#include "output_batch_selection.hpp"
#include "../desktop/output_naming.hpp"
#include "output_pdf_job.hpp"
#include "output_named_presets.hpp"
#include "output_av1_controls.hpp"
#include "output_ffmpeg_controls.hpp"
#include "output_pdf_controls.hpp"
#include "output_pixel_art_controls.hpp"
#include "output_channel_picker.hpp"
#include "output_progress_bar.hpp"
#include "product_dialog.hpp"
#include "artboard_settings_fields.hpp"
#include "artboard_presets.hpp"
#include "compact_appearance_color_control.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/application/output_encoding.hpp"
#include "vecto/application/output_video.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "ui_theme.hpp"
#include "ui_icons.hpp"
#include "window_header.hpp"
#include "property_layout.hpp"
#include "collapsible_attribute_section.hpp"
#include "vecto/application/image_sequence.hpp"
#include "vecto/application/output.hpp"
#include "../../application/output_capture.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/image_io/image_io.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/playback_cache.hpp"
#include "playback_output_frames.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../../renderer/skia_output.hpp"
#include "../../renderer/output_runner.hpp"
#include "../../renderer/output_path_tracer.hpp"
#include "../../renderer/skia_appearance_probe.hpp"
#include <QtCore/QTimer>
#include <QtCore/QSignalBlocker>
#include <QtCore/QScopedValueRollback>
#include <QtCore/QSet>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtGui/QImage>
#include <QtGui/QPixmap>
#include <QtGui/QActionGroup>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QTabWidget>
#include "file_browser_dialog.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QLineEdit>
#include "product_dialog.hpp"
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QMenu>
#include <QtWidgets/QWidgetAction>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>
#include <deque>
#include <utility>
#include <limits>

namespace vecto::ui::windows {
#include "collapsible_attribute_page.inc"
#include "output_panel_state.inc"
#include "output_panel_sidebar.inc"
#include "output_panel_render_settings.inc"
#include "output_panel_artboard_settings.inc"
// Window managers can reject minimize/maximize for dialog-class windows.
OutputPanel::OutputPanel(core::EditorServices& editor, QWidget* parent, std::function<void()> changed)
    : QDialog(parent, Qt::Window | Qt::WindowMinMaxButtonsHint),
      state_(std::make_unique<State>(editor)) {
  state_->changed=std::move(changed);
  setObjectName("OutputPanel"); setWindowTitle(QStringLiteral("Vecto — Render Settings"));
  setPalette(product_palette());
  setStyleSheet(product_theme()+render_settings_theme()+neutral_theme_style(QStringLiteral(
      "QDialog#OutputPanel,QSplitter#OutputColumns,QSplitter#OutputColumns::handle{background:#111417;border:0;}"
      "QFrame[outputPane='true']{background:#1D2024;border:0;border-radius:4px;}"
      "QLabel#OutputWindowTitle{background:transparent;color:#BEBFC3;font-weight:600;}"
      "QLabel#OutputDestinationInfo{background:transparent;border:0;padding:9px;}"
      "QListWidget#OutputArtboards,QListWidget#OutputPresets,QListWidget#OutputWaitingJobs{background:#1D2024;border:0;outline:0;}"
      "QListWidget#OutputArtboards::item,QListWidget#OutputPresets::item{padding:12px 6px;border-radius:5px;}"
      "QListWidget::item:selected{background:#493729;color:#EEEEEE;}"
      "QListWidget::item:hover{background:#1F2326;}"
      "QFrame#OutputQueueControl{background:#191A18;border:1px solid #3A3A3A;border-radius:4px;}"
      "QPushButton#SubmitOutputBatch{border:0;border-radius:3px 0 0 3px;}"
      "QToolButton#OutputQueueMode{border:0;border-left:1px solid #3A3A3A;border-radius:0 3px 3px 0;}"
      "QPushButton#SubmitOutputBatch:focus,QToolButton#OutputQueueMode:focus{background:#493729;}"
      "QMenu#OutputQueueModes::item,QMenu#OutputQueueModes::item:selected{background:transparent;padding:0;margin:0;}"
      "QLabel[queueScopeHeader='true']{color:#BEBEBE;font-weight:600;padding:3px 6px 7px 6px;}"
      "QToolButton[queueScopeChoice='true']{background:transparent;border:1px solid transparent;padding:5px 9px;text-align:left;}"
      "QToolButton[queueScopeChoice='true']:hover,QToolButton[queueScopeChoice='true']:focus{background:#30322E;border-color:#62655F;}"
      "QToolButton[queueScopeChoice='true']:checked{background:#493729;border-color:#E48A3A;}"
      "QPushButton#SubmitOutput{background:#FFA333;color:#171815;font-weight:600;padding:7px 24px;}"
      "QPushButton#SubmitOutput:hover{background:#FFB554;}"
      "QPushButton#SubmitOutput:focus{background:#FFC16C;}"
      "QPushButton#SubmitOutput:disabled{background:#51412E;color:#9A9184;}")));
  // Keep one output worker/context per application window across panel dismissal.
  // The parent owns teardown; cancelling a job does not destroy the GPU worker.
  setModal(false); resize(1440,900); setMinimumSize(1040,640);
  auto& s = *state_;
#include "output_panel_layout.inc"
#include "output_panel_center.inc"
  s.preset_state = new QLabel(content); s.preset_state->setObjectName("OutputPresetState");
  s.preset_state->setWordWrap(true); preset_bar->addWidget(s.preset_state,1);
  auto* preset_buttons = new QHBoxLayout;
  s.undo = new QPushButton(QStringLiteral("Undo"),content); s.undo->setObjectName("UndoRenderSettings");
  s.redo = new QPushButton(QStringLiteral("Redo"),content); s.redo->setObjectName("RedoRenderSettings");
  for(auto* button:{s.undo,s.redo}) { button->setAutoDefault(false); preset_buttons->addWidget(button); }
  s.undo->setToolTip(QStringLiteral("Undo Render Settings only (Ctrl+Z)"));
  s.redo->setToolTip(QStringLiteral("Redo Render Settings only (Ctrl+Shift+Z)"));
  preset_bar->addLayout(preset_buttons);
  s.apply_many=new QPushButton(QStringLiteral("Apply Output Options to Artboards…"),content);
  s.apply_many->setObjectName("ApplyOutputSettingsToArtboards"); s.apply_many->setAutoDefault(false);
  s.apply_many->setToolTip(QStringLiteral("Replace chosen artboards' complete output presets with this draft in one undoable change; queued jobs stay unchanged"));
  center_rows->addWidget(s.apply_many);
  connect(s.apply_many,&QPushButton::clicked,this,[this]{apply_settings_to_artboards();});
  rows=section(right_rows,QStringLiteral("Output preview"));
  auto* preview_rows=rows;
  s.preview_artboard=new QComboBox(content); s.preview_artboard->setObjectName("OutputPreviewArtboard");
  s.preview_artboard->setAccessibleName(QStringLiteral("Preview and edit artboard")); rows->addWidget(s.preview_artboard);
  connect(s.preview_artboard,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int row){
    if(row>=0) state_->artboards->setCurrentRow(row);
  });
  s.preview = new OutputPreview(content);
  s.preview->setObjectName("OutputPreview"); rows->addWidget(s.preview);
  s.preview->setMinimumHeight(180); s.preview->setMaximumHeight(240);
  s.status = new QLabel(this); s.status->setObjectName("OutputStatus"); s.status->setWordWrap(true);
  s.status->setText(QStringLiteral("Output ready"));
  s.progress=new OutputProgressBar(this); s.progress->hide();
  rows=section(right_rows,QStringLiteral("Render queue"));
  auto* recovery = new QHBoxLayout;
  s.retry=new QPushButton(QStringLiteral("Retry Captured Batch"),content);
  s.discard=new QPushButton(QStringLiteral("Discard Retry Snapshot"),content);
  s.retry->setObjectName("RetryOutputBatch"); s.discard->setObjectName("DiscardOutputBatch");
  s.retry->setToolTip(QStringLiteral("Retry unfinished files from the original captured artwork, not the current document"));
  s.discard->setToolTip(QStringLiteral("Release captured artwork and resources; completed output and reports stay on disk"));
  for(auto* button:{s.retry,s.discard}) { button->setAutoDefault(false); button->hide(); recovery->addWidget(button); }
  rows->addLayout(recovery);
  connect(s.retry,&QPushButton::clicked,this,[this]{
    if(!state_->busy && state_->retained) start_output(state_->retained,false);
  });
  connect(s.discard,&QPushButton::clicked,this,[this]{
    if(state_->busy) return;
    state_->retained.reset(); state_->retry->hide(); state_->discard->hide();
    state_->status->setText(QStringLiteral("Retry snapshot released — completed files retained"));
    refresh_queue();
  });
  setup_queue(content,rows);
  right_rows->addStretch();
  auto* footer = new QFrame(this); footer->setObjectName("OutputFooter"); footer->setProperty("outputPane",true);
  auto* buttons = new QHBoxLayout(footer); buttons->setContentsMargins(12,8,12,8);
  auto* queue_button=setup_queue_button();
  s.render = new QPushButton(QStringLiteral("Render PNG…"),this); s.render->setObjectName("SubmitOutput");
  s.draft_preview = new QPushButton(QStringLiteral("Draft Preview"),this); s.draft_preview->setObjectName("PreviewOutput");
  s.draft_preview->setAutoDefault(false);
  s.draft_preview->setToolTip(QStringLiteral("Inspect a captured draft at up to 512 × 320 pixels; writes no file"));
  s.cancel = new QPushButton(QStringLiteral("Close"),this); s.cancel->setObjectName("CancelOutput");
  // Enter commits the focused numeric edit; it must not open a destination chooser.
  s.render->setAutoDefault(false); s.cancel->setAutoDefault(false);
  preview_rows->addWidget(s.draft_preview);
  buttons->addWidget(s.status,1); buttons->addWidget(s.progress,1);
  buttons->addWidget(s.cancel); buttons->addWidget(queue_button); buttons->addWidget(s.render);
  layout->addWidget(footer);
  for(auto* field:{s.scale,s.width,s.height,s.jpeg_quality,s.png_compression,s.exr_dwa_level,s.svg_raster_scale}) {
    connect(field,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,field](double value) {
      auto& state=*state_;
      if(field==state.scale) state.draft.scale=value/100;
      else if(field==state.jpeg_quality) state.draft.jpeg_quality=static_cast<std::uint32_t>(std::lround(value));
      else if(field==state.png_compression) state.draft.png_compression_level=static_cast<std::uint32_t>(std::lround(value));
      else if(field==state.exr_dwa_level) state.draft.exr_dwa_compression_level=value;
      else if(field==state.svg_raster_scale) state.draft.svg_raster_scale=value;
      else state.draft.exact_pixels=static_cast<std::uint32_t>(std::lround(value));
      state.draft=core::canonical_output_preset(state.draft); summarize();
    });
    connect(field,&QDoubleSpinBox::editingFinished,this,[this]{apply_settings();});
    field->setEditingCanceledCallback([this]{set_draft(state_->committed); summarize();});
  }
  connect(s.sizing,qOverload<int>(&QComboBox::currentIndexChanged),this,[this] {
    auto& state=*state_;
    auto* input=state.sizing->currentIndex()==0 ? state.scale : state.sizing->currentIndex()==1 ? state.width : state.height;
    if(!input->specialValueText().isEmpty()) {
      // No resolved companion exists after an invalid request; seed from native size.
      const QSignalBlocker block(input); input->setSpecialValueText({}); input->setValue(input->defaultValue());
    }
    state.draft.sizing=static_cast<core::OutputSizing>(state.sizing->currentIndex());
    state.draft.scale=state.scale->value()/100;
    state.draft.exact_pixels=static_cast<std::uint32_t>(std::lround(input->value()));
    state.draft=core::canonical_output_preset(state.draft); state.committed=state.draft;
    apply_settings();
  });
  connect(s.format,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index) {
    state_->draft=state_->ffmpeg->selected(index,state_->draft);
    state_->ffmpeg->set_value(state_->draft); apply_settings();
  });
  connect(s.precision,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index) {
    state_->draft.exr_full_float=index==1; apply_settings();
  });
  connect(s.bit_depth,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index) {
    state_->draft.bit_depth=index==1?16:8; apply_settings();
  });
  connect(s.exr_compression,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index) {
    state_->draft.exr_compression=static_cast<core::ExrCompression>(index);
    apply_settings();
  });
  connect(s.draft_preview,&QPushButton::clicked,this,[this]{submit_preview();});
  connect(s.undo,&QPushButton::clicked,this,[this]{navigate_settings_history(false);});
  connect(s.redo,&QPushButton::clicked,this,[this]{navigate_settings_history(true);});
  new HistoryShortcutFilter(this,[this](bool redo,QWidget* focus){navigate_settings_history(redo,focus);});
  s.cancel->setToolTip(QStringLiteral("Settings apply automatically; Escape cancels active output first"));
  connect(s.render,&QPushButton::clicked,this,[this]{submit_output(false);});
  connect(s.cancel,&QPushButton::clicked,this,[this]{reject();});
  s.timer = new QTimer(this); s.timer->setInterval(40);
  connect(s.timer,&QTimer::timeout,this,[this]{poll();}); s.timer->start();
  for (const bool queue : {false, true}) {
    auto* action = new QAction(this);
    action->setText(queue ? QStringLiteral("Add to Render Queue") : QStringLiteral("Render"));
    action->setObjectName(queue ? QStringLiteral("AddToRenderQueue") : QStringLiteral("StartRender"));
    action->setToolTip(attribute_tooltip(action->objectName()));
    auto* button = queue ? s.batch : s.render;
    const auto id = action->objectName();
    button->setProperty("hotkeyId", id);
    bind_attribute_help(button, id);
    install_hotkey_context(button, [id] { return id; });
    hotkeys().observe(button, [button, id] {
      button->setToolTip(attribute_tooltip(id) + QStringLiteral(" · ") + hotkeys().binding(id).text());
    });
    addAction(action);
    hotkeys().bind_action(action, QStringLiteral("Render"));
    connect(action, &QAction::triggered, this, [this, queue] {
      if (!DrawingFlip::typing(QApplication::focusWidget())) request_render(queue);
    });
  }
  setup_presets(); summarize(); refresh_queue();
}
void OutputPanel::request_render(bool queue_only) { submit_output(queue_only); }

OutputPanel::~OutputPanel() {
  state_->background_color->cancelEditing();
  // Deliver focused-field completion before QWidget teardown outlives State.
  hide();
  state_->job_stop.request_stop(); state_->worker.request_stop();
}
void OutputPanel::summarize() {
  auto& s = *state_; refresh_artboards(); refresh_queue();
  const bool history_ready=s.editor.session.document_open() && !s.busy && !s.editor.session.transaction_active() && !s.editor.session.text_edit();
  s.undo->setEnabled(history_ready && s.editor.artboards.render_settings_undo_size()!=0);
  s.redo->setEnabled(history_ready && s.editor.artboards.render_settings_redo_size()!=0);
  if (s.busy) { refresh_request(); return; }
  const auto derived = [](ScrubbableDoubleSpinBox* field, double value) {
    const QSignalBlocker block(field); field->setSpecialValueText({}); field->setValue(value);
  };
  const auto fail=[&](const QString& message) {
    // A failed request must not advertise stale companion dimensions as its result.
    for(auto* field : {s.scale,s.width,s.height}) if(!field->isEnabled()) {
      const QSignalBlocker block(field); field->setSpecialValueText(QStringLiteral("—")); field->setValue(field->minimum());
    }
    s.frame_info->setText(message); s.render->setEnabled(false); s.draft_preview->setEnabled(false);
    // A valid preset may fit other targets even when the current board's size or
    // background is incompatible. The replacement checklist preflights those IDs.
    const auto* owner=s.editor.session.document().find_artboard(s.target);
    s.apply_many->setEnabled(s.editor.session.document_open() && owner &&
        s.session==s.editor.session.document_session_generation() && core::valid_output_preset(s.draft) &&
        !s.editor.session.transaction_active() && !s.editor.session.text_edit());
    if(!s.editor.session.document_open() || !s.editor.session.document().find_artboard(s.editor.session.active_artboard_id())) {
      // A closed document has no target; retire any open background picker/sampler draft.
      s.background_color->cancelEditing();
      refresh_render_settings();
      s.preset_state->setText(QStringLiteral("No open document"));
    }
  };
  const auto* owner = s.editor.session.document().find_artboard(s.editor.session.active_artboard_id());
  // The no-document state is the common idle case; report it without throwing.
  if (!s.editor.session.document_open() || !owner) { fail(QStringLiteral("No open artboard")); refresh_request(); return; }
  try {
    const bool switched=s.target!=owner->id || s.session!=s.editor.session.document_session_generation();
    const auto* entry=core::find_render_setting(*owner,s.setting);
    const bool external=entry && (core::render_setting_values(*owner,*entry)!=s.values_baseline || entry->request!=s.request_baseline);
    if(switched || !entry || external) {
      load_render_setting(*owner,switched?core::active_render_setting(*owner)->id:s.setting);
      entry=core::find_render_setting(*owner,s.setting);
    }
    refresh_render_settings();
    auto configured=*owner; core::set_artboard_render_values(configured,s.render_values()); const auto* board=&configured;
    s.preset_state->setText(QStringLiteral("%1 · %2").arg(QString::fromStdString(entry->name),
            entry->inactive?QStringLiteral("Inactive — editing only"):QStringLiteral("Active on artboard")));
    s.jpeg_quality->setVisible(s.draft.format==core::OutputFormat::jpeg);
    s.png_compression->setVisible(s.draft.format==core::OutputFormat::png || s.draft.format==core::OutputFormat::svg);
    s.png_compression->setFieldLabel(s.draft.format==core::OutputFormat::svg ? QStringLiteral("Image compression") : QStringLiteral("Compression"));
    s.svg_raster_scale->setVisible(s.draft.format==core::OutputFormat::svg);
    // ICC-005: a CMYK artboard output profile selects CMYK TIFF (8 or 16-bit).
    const core::OutputColorProfile board_profile(board->settings.output_icc);
    const bool cmyk=board_profile.cmyk();
    s.format_fields->setRowVisible(s.bit_depth,s.draft.format==core::OutputFormat::png || (cmyk && s.draft.format==core::OutputFormat::tiff));
    s.format_fields->setRowVisible(s.precision,s.draft.format==core::OutputFormat::exr);
    s.format_fields->setRowVisible(s.exr_compression,s.draft.format==core::OutputFormat::exr);
    s.exr_dwa_level->setVisible(s.draft.format==core::OutputFormat::exr &&
        (s.draft.exr_compression==core::ExrCompression::dwaa || s.draft.exr_compression==core::ExrCompression::dwab));
    s.av1->setVisible(s.draft.format==core::OutputFormat::av1);
    s.render->setText(QStringLiteral("Render"));
    const auto mode = s.sizing->currentIndex();
    s.scale->setEnabled(mode==0); s.width->setEnabled(mode==1); s.height->setEnabled(mode==2);
    s.width->setDefaultValue(std::ceil(board->width)); s.height->setDefaultValue(std::ceil(board->height));
    const auto size = application::resolve_output_size(s.editor.session.document(),*board,s.preset());
    s.frame_info->setText(QStringLiteral("Artboard bounds · %1 × %2 px · Aspect ratio locked")
        .arg(board->width).arg(board->height));
    s.color_info->setText(s.draft.format==core::OutputFormat::exr ?
        QStringLiteral("Linear sRGB · Straight alpha\nBackground and transparency use Artboard Settings.") :
        s.draft.format==core::OutputFormat::svg ? QStringLiteral("sRGB · Editable paths and gradients · Outlined text\nOnly unsupported paints/effects are rasterized. Images are embedded.") :
        s.draft.format==core::OutputFormat::pdf ? QStringLiteral("Vector PDF · Outlined text · Trim/Bleed boxes from Artboard Settings\n"
            "CMYK modes keep CMYK numbers, inks and overprint; output condition: artboard CMYK profile, else document CMYK profile.") :
        s.draft.format==core::OutputFormat::png ? QStringLiteral("sRGB · Straight alpha\nBackground and transparency use Artboard Settings.") :
        s.draft.format==core::OutputFormat::tiff && cmyk ? QStringLiteral("CMYK TIFF · %1 · Relative colorimetric + BPC · Uncompressed\n"
            "Converts the RGB composition; no native CMYK or spot separations. Transparency is flattened onto white paper.")
            .arg(QString::fromStdString(board->settings.output_icc->description)) :
        s.draft.format==core::OutputFormat::tiff ? QStringLiteral("Artboard output profile · Embedded ICC · Straight alpha · Deflate\nBackground and transparency use Artboard Settings.") :
        core::video_output_format(s.draft.format) ? QStringLiteral("Video · sRGB SDR · Opaque frames\nA transparent artboard renders over the canvas transparency background. Editorial audio uses Opus in MP4 or 24-bit PCM in MOV.") :
        QStringLiteral("sRGB · Opaque RGB · 4:4:4\nRequires an opaque artboard background."));
    // Sizing fields describe the rendered grid; Upscale enlarges it afterwards.
    const auto rendered_width=size.width/size.upscale, rendered_height=size.height/size.upscale;
    s.pixel_art->set_value(s.draft,rendered_width,rendered_height);
    if(mode!=0) derived(s.scale,size.scale/size.upscale*100);
    if(mode!=1) derived(s.width,rendered_width);
    if(mode!=2) derived(s.height,rendered_height);
    s.apply_many->setEnabled(!s.editor.session.transaction_active() && !s.editor.session.text_edit());
    application::validate_output_preset(s.draft,core::artboard_background(*board));
    if(cmyk) application::validate_output_profile(s.draft,board_profile);
    const bool ready=!s.editor.session.transaction_active() && !s.editor.session.text_edit();
    s.render->setEnabled(ready && s.waiting.empty()); s.draft_preview->setEnabled(ready && s.waiting.empty());
  } catch (const std::exception& e) { fail(QString::fromUtf8(e.what())); }
  refresh_request();
}
void OutputPanel::set_draft(core::RasterExportPreset preset) {
  auto& s=*state_;
  s.draft=core::canonical_output_preset(preset); s.committed=s.draft;
  const QSignalBlocker mode(s.sizing), scale(s.scale), width(s.width), height(s.height),
      format(s.format), quality(s.jpeg_quality), png(s.png_compression), precision(s.precision),
      compression(s.exr_compression), dwa(s.exr_dwa_level), svg(s.svg_raster_scale), depth(s.bit_depth);
  s.sizing->setCurrentIndex(static_cast<int>(s.draft.sizing));
  s.ffmpeg->set_value(s.draft);
  s.pdf->set_value(s.draft);
  s.pixel_art->set_value(s.draft, 0, 0);
  s.jpeg_quality->setValue(s.draft.jpeg_quality); s.png_compression->setValue(s.draft.png_compression_level);
  s.precision->setCurrentIndex(s.draft.exr_full_float?1:0);
  s.bit_depth->setCurrentIndex(s.draft.bit_depth==16?1:0);
  s.exr_compression->setCurrentIndex(static_cast<int>(s.draft.exr_compression));
  s.exr_dwa_level->setValue(s.draft.exr_dwa_compression_level);
  s.svg_raster_scale->setValue(s.draft.svg_raster_scale);
  s.av1->set_value(s.draft.av1);
  for(auto* field:{s.scale,s.width,s.height}) field->setSpecialValueText({});
  s.scale->setValue(s.draft.scale*100);
  s.width->setValue(s.draft.exact_pixels); s.height->setValue(s.draft.exact_pixels);
}
#include "output_panel_settings_history.inc"
void OutputPanel::apply_settings_to_artboards() {
  auto& s=*state_; if(s.busy || s.submitting) return;
  const QScopedValueRollback submitting(s.submitting,true);
  summarize();
  if(!s.apply_many->isEnabled()) return;
  const auto preset=s.draft;
  const auto session=s.editor.session.document_session_generation();
  struct ReviewedBoard {
    core::Uuid id;
    core::RasterExportPreset preset;
    double width{},height{};
    core::Color background;
  };
  std::vector<ReviewedBoard> before;
  for(const auto& board:s.editor.session.document().artboards())
    before.push_back({board.id,board.output_preset,board.width,board.height,core::artboard_background(board)});
  try {
    const auto chosen=choose_output_artboards(this,s.editor.session.document(),s.editor.timeline.current_frame(),{},false,preset);
    if(!chosen) return;
    if(!s.editor.session.document_open() || session!=s.editor.session.document_session_generation())
      throw std::runtime_error("Document changed — review target artboards again");
    for(const auto& id:chosen->artboards) {
      const auto* board=s.editor.session.document().find_artboard(id);
      const auto old=std::ranges::find(before,id,&ReviewedBoard::id);
      if(!board || old==before.end() || board->output_preset!=old->preset || board->width!=old->width ||
          board->height!=old->height || core::artboard_background(*board)!=old->background)
        throw std::runtime_error("A target's settings or dimensions changed — review the preset replacement again");
      (void)application::resolve_output_size(s.editor.session.document(),*board,preset);
      application::validate_output_preset(preset,core::artboard_background(*board));
    }
    const auto revision=s.editor.session.document().output_settings_revision();
    std::vector<core::ArtboardIntent> configured;
    for(const auto& id:chosen->artboards) {
      configured.push_back(*s.editor.session.document().find_artboard(id)); configured.back().output_preset=preset;
    }
    const auto result=s.editor.artboards.apply_render_settings(configured);
    s.status->setText(QString::fromStdString(result.message));
    if(result.ok) {
      const auto* owner=s.editor.session.document().find_artboard(s.target);
      if(owner && core::active_render_setting(*owner)->id==s.setting && std::ranges::find(chosen->artboards,s.target)!=chosen->artboards.end()) {
        s.values_baseline.output_preset=preset; set_draft(preset);
      }
      if(s.changed && revision!=s.editor.session.document().output_settings_revision()) s.changed();
    }
  } catch(const std::exception& error) { s.status->setText(QString::fromUtf8(error.what())); }
  summarize();
}
void OutputPanel::start_output(std::shared_ptr<application::OutputBatch> job, bool preview_only) {
    auto& s=*state_; if(s.busy || !job || job->files.empty()) return;
    // PASS-002: an export is final, so frames a render has not delivered yet are stated first.
    if(!preview_only) {
      const auto missing=application::image_sequence_export_warnings(s.editor.session.document());
      if(!missing.empty()) {
        QStringList lines;
        for(const auto& line:missing) lines<<QString::fromStdString(line);
        if(!confirm_action(this,QStringLiteral("Export with missing frames?"),lines.join('\n'),QStringLiteral("Export"))) return;
      }
    }
    s.active=job;
    s.current_progress=job->tracked?std::optional{job->summary("Preparing")}:std::nullopt;
    if(job->tracked) s.retained=job;
    s.worker_idle.store(false);
    s.retry->setEnabled(false); s.discard->setEnabled(false);
    s.board_complete=job->processed(); s.board_total=static_cast<unsigned>(job->files.size());
    s.busy=true; s.cancelling=false; s.stage=1; s.rows_complete=0; s.rows_total=job->files.front().snapshot.size.height;
    s.status->hide(); s.progress->setValue(std::min(990,int(1000*s.board_complete.load()/s.board_total.load())));
    s.progress->setToolTip(QStringLiteral("Preparing captured output"));
    s.progress->setAccessibleDescription(s.progress->toolTip()); s.progress->show();
    s.settings_tabs->setEnabled(false); refresh_render_settings();
    s.preview->setMessage(QStringLiteral("Rendering captured revision %1").arg(job->files.front().snapshot.source_revision));
    s.render->setEnabled(false); s.scale->setEnabled(false);
    s.sizing->setEnabled(false); s.width->setEnabled(false); s.height->setEnabled(false);
    s.undo->setEnabled(false); s.apply_many->setEnabled(false); s.redo->setEnabled(false); s.draft_preview->setEnabled(false);
    s.format->setEnabled(false); s.precision->setEnabled(false); s.jpeg_quality->setEnabled(false); s.bit_depth->setEnabled(false);
    s.png_compression->setEnabled(false); s.exr_compression->setEnabled(false); s.exr_dwa_level->setEnabled(false);
    s.svg_raster_scale->setEnabled(false);
    s.av1->setEnabled(false);
    s.ffmpeg->setEnabled(false);
    s.pdf->setEnabled(false);
    s.pixel_art->setEnabled(false);
    s.cancel->setText(QStringLiteral("Cancel"));
    // Only the owned worker accesses adapters. No callbacks capture the live editor.
    s.job_stop=std::stop_source{};
    {
    std::lock_guard lock(s.mutex);
    s.pending_progress.reset();
    s.pending = [&s,job=std::move(job),preview_only,stop=s.job_stop.get_token()](renderer::OutputRenderer& output) mutable {
      State::Completion completed;
      renderer::OutputRunCallbacks callbacks;
      callbacks.cached_frame=cached_output_frame;
      callbacks.progress=[&](const renderer::OutputRunProgress& progress) {
        s.stage=static_cast<int>(progress.phase);
        s.rows_complete=progress.rows_complete; s.rows_total=progress.rows_total;
        s.traced_samples=progress.traced_samples; s.traced_target=progress.traced_target;
        s.board_complete=progress.completed;
      };
      callbacks.summary=[&](application::OutputJobSummary summary) {
        std::lock_guard lock(s.mutex); s.pending_progress=std::move(summary);
      };
      auto result=renderer::run_output_batch(*job,output,stop,{preview_only,true},callbacks);
      completed.file_published=result.file_published;
      completed.successful=result.state==renderer::OutputRunState::completed;
      completed.available=result.preview.has_value();
      std::string preview_error;
      if(result.preview) {
        try {
        const int pw=static_cast<int>(result.preview->width),ph=static_cast<int>(result.preview->height);
        auto thumbnail=std::move(result.preview->rgba);
        color::Processor conversion(color::Direction::working_to_srgb); conversion.apply(thumbnail,true);
        completed.preview=QImage(pw,ph,QImage::Format_RGBA8888);
        for(int y=0;y<ph;++y) for(int x=0;x<pw;++x) {
          const auto& p=thumbnail[y*pw+x]; auto* q=completed.preview.scanLine(y)+x*4;
          for(int c=0;c<4;++c) q[c]=static_cast<uchar>(std::lround(std::clamp(c==3?p[3]:(p[3]>0?p[c]/p[3]:0),0.F,1.F)*255));
        }
        } catch(const std::exception& error) {
          completed.preview={}; completed.available=false; preview_error=error.what();
          if(preview_only) { completed.successful=false; result.diagnostic=preview_error; }
        }
      }
      if(result.last_frame) {
        const auto& frame=*result.last_frame;
        completed.message=QStringLiteral("Completed · revision %1 · %2 × %3 px\n%4\nRender %5 ms · readback %6 ms · encode %7 ms · verify %8 ms\nPreview fit · sRGB SDR (HDR clipped for inspection)")
            .arg(frame.source_revision).arg(frame.size.width).arg(frame.size.height)
            .arg(preview_only ? QStringLiteral("Draft preview — no file written") : QString::fromStdWString(frame.destination.wstring()))
            .arg(frame.render_ms,0,'f',1).arg(frame.readback_ms,0,'f',1).arg(frame.encode_ms,0,'f',1).arg(frame.verify_ms,0,'f',1);
        if(frame.svg) completed.message=QStringLiteral("Completed · SVG frame %1 · %2 × %3\n%4\n%5 vector paths · %6 embedded images · %7 bitmap fills · %8 rasterized scopes\nScene preview · sRGB SDR")
            .arg(frame.frame).arg(frame.size.width).arg(frame.size.height).arg(QString::fromStdWString(frame.destination.wstring()))
            .arg(frame.svg->vector_paths).arg(frame.svg->embedded_images).arg(frame.svg->rasterized_fills).arg(frame.svg->rasterized_scopes);
        if(frame.pdf) completed.message=pdf_completion_message(*frame.pdf,frame.frame);
        if(!frame.trace_summary.empty()) completed.message+=QStringLiteral("\n3D · ")+QString::fromStdString(frame.trace_summary);
        if(frame.svg_3d_cards)
          completed.message+=QStringLiteral("\n3D objects exported as flat cards: path tracing needs a raster format");
      }
      if(!completed.successful) {
        completed.message=(result.state==renderer::OutputRunState::cancelled?QStringLiteral("Cancelled"):
            QString::fromStdString(result.diagnostic))+
            QStringLiteral("\n%1 newly completed · %2 skipped · %3 total; completed files retained.\n%4")
                .arg(job->completed()).arg(job->skipped()).arg(s.board_total.load())
                .arg(QString::fromStdWString(result.failed_destination.wstring()));
      }
      if(!preview_only && !job->sidecars.empty()) {
        for(const auto& sidecar:job->sidecars) completed.message+=QStringLiteral("\nOTIO · %1 · %2%3")
            .arg(QString::fromStdString(sidecar.result.state),QString::fromStdWString(sidecar.result.destination.wstring()),
                sidecar.result.diagnostic.empty()?QString{}:QStringLiteral("\n")+QString::fromStdString(sidecar.result.diagnostic));
      }
      for(const auto& error:result.report_errors)
        completed.message+=QStringLiteral("\nManifest unavailable: ")+QString::fromStdString(error);
      if(!preview_error.empty()) completed.message+=QStringLiteral("\nPreview unavailable: ")+QString::fromStdString(preview_error);
      if(job->tracked) completed.message=QStringLiteral("Batch · %1 newly completed · %2 skipped · %3 total\n")
          .arg(job->completed()).arg(job->skipped()).arg(s.board_total.load())+completed.message;
      if(!job->last_report.empty()) completed.message+=QStringLiteral("\nManifest: ")+
          QString::fromStdWString(job->last_report.wstring());
      if(job->tracked) completed.job_summary=job->summary(completed.successful?"Completed":stop.stop_requested()?"Cancelled":"Failed",completed.message.toStdString());
      std::lock_guard lock(s.mutex); s.completion=std::move(completed);
    };
    }
    s.wake.notify_one(); refresh_queue();
}
#include "output_panel_queue.inc"
#include "output_panel_job_details.inc"
void OutputPanel::poll() {
  auto& s=*state_;
  if(!s.busy) s.ffmpeg->poll();
  s.status->setVisible(!s.busy && !s.status->text().isEmpty());
  if(!s.busy && !s.status->text().isEmpty()) s.progress->hide();
  if(!s.busy) {
    // Hidden and idle: only waiting jobs need the poll; showEvent resumes it.
    if(!isVisible()) { dispatch_queue(); if(!s.busy) s.timer->stop(); return; }
    summarize(); dispatch_queue(); return;
  }
  refresh_queue();
  std::optional<State::Completion> result;
  {
    std::lock_guard lock(s.mutex);
    if(s.pending_progress) {
      s.current_progress=std::move(s.pending_progress); s.pending_progress.reset();
    }
    if(s.worker_idle.load()) result=std::exchange(s.completion,std::nullopt);
  }
  refresh_job_details();
  if(!result) {
    static const char* stages[]{"Preparing","Evaluating snapshot","Rendering / encoding","Encoding Draft","Publishing","Verifying encoded output","Path tracing 3D"};
    const auto stage=std::clamp(s.stage.load(),0,6);
    auto text=QStringLiteral("%1 / %2 %3 processed · ").arg(s.board_complete.load()).arg(s.board_total.load())
        .arg(s.active && s.active->sequence && !core::single_file_sequence(s.active->files.front().snapshot.preset)?
            QStringLiteral("frames"):QStringLiteral("outputs"))+
        QString::fromLatin1(stages[stage]);
    if(stage==2 && s.rows_complete.load()) text+=QStringLiteral(" · %1 / %2 rows").arg(s.rows_complete.load()).arg(s.rows_total.load());
    if(stage==6 && s.traced_target.load()) text+=QStringLiteral(" · %1 / %2 samples").arg(s.traced_samples.load()).arg(s.traced_target.load());
    s.status->setText(s.cancelling?QStringLiteral("Cancelling…"):text);
    const auto processed=s.board_complete.load();
    // Path tracing dominates a traced still: its samples fill most of the file's share.
    const bool video=s.active && core::single_file_sequence(s.active->files.front().snapshot.preset);
    const double partial=stage==6 && !video ? .9*s.traced_samples.load()/std::max(1u,s.traced_target.load()) :
        std::min(1.,double(s.rows_complete.load())/double(std::max<std::uint64_t>(1,s.rows_total.load())));
    // Rows measure submitted work, not encoder flushing/verification/publication.
    // Reserve 100% for a successfully finished job and keep batch progress monotonic.
    const int value=std::clamp(int(1000*(processed+partial)/std::max(1u,s.board_total.load())),0,990);
    s.progress->setValue(std::max(s.progress->value(),value));
    s.progress->setToolTip(s.status->text()); s.progress->setAccessibleDescription(s.status->text());
    return;
  }
  // A Draft has no file-publication boundary: accept it only here, after
  // checking UI cancellation. Final files already published remain completed.
  if(s.cancelling && !s.retained && !result->file_published && s.board_complete.load()==0) {
    result->available=false; result->successful=false; result->message=QStringLiteral("Cancelled — no incomplete output published");
  }
  if(result->job_summary) {
    s.current_progress=*result->job_summary; remember_job(std::move(*result->job_summary));
  }
  s.busy=false; s.active.reset(); s.status->setText(result->successful?QString{}:result->message);
  s.status->setVisible(!s.status->text().isEmpty());
  s.progress->setVisible(result->successful);
  if(result->successful) {
    s.progress->setValue(1000); s.progress->setToolTip(QStringLiteral("Completed"));
    s.progress->setAccessibleDescription(QStringLiteral("Completed"));
  }
  if(s.cancelling || !result->successful) s.queue_paused=true;
  if(s.retained && s.retained->processed()==s.retained->files.size()) s.retained.reset();
  const bool retryable=bool(s.retained);
  s.retry->setVisible(retryable); s.discard->setVisible(retryable);
  s.retry->setEnabled(retryable); s.discard->setEnabled(retryable);
  if(retryable) s.status->setText(s.status->text()+QStringLiteral("\nOriginal captured batch retained for retry"));
  if(result->available) {
    s.preview->setImage(std::move(result->preview));
  }
  else {
    s.preview->setMessage(result->file_published?QStringLiteral("Export completed"):result->successful?QStringLiteral("No new output — existing files skipped"):QStringLiteral("No completed output"));
  }
  s.format->setEnabled(true); s.precision->setEnabled(true); s.jpeg_quality->setEnabled(true); s.bit_depth->setEnabled(true);
  s.png_compression->setEnabled(true); s.exr_compression->setEnabled(true); s.exr_dwa_level->setEnabled(true);
  s.svg_raster_scale->setEnabled(true);
  s.av1->setEnabled(true);
  s.ffmpeg->setEnabled(true);
  s.pdf->setEnabled(true);
  s.pixel_art->setEnabled(true);
  s.sizing->setEnabled(true); s.settings_tabs->setEnabled(true); s.cancel->setText(QStringLiteral("Close")); summarize();
  dispatch_queue();
}
#include "output_panel_request.inc"
#include "output_panel_presets.inc"
void OutputPanel::showEvent(QShowEvent* event) {
  QDialog::showEvent(event);
  if(!state_->timer->isActive()) { summarize(); state_->timer->start(); }
}
void OutputPanel::reject() {
  if(state_->busy) {
    state_->queue_paused=true;state_->cancelling=true;state_->job_stop.request_stop();
    state_->status->setText(QStringLiteral("Cancelling…"));
    state_->cancel->setText(QStringLiteral("Cancelling…"));
    state_->progress->setToolTip(state_->status->text());
    state_->progress->setAccessibleDescription(state_->status->text()); return;
  }
  state_->background_color->cancelEditing();
  detail::finish_field_menu_edit(detail::field_menu_editor(QApplication::focusWidget()));
  apply_settings();
  QDialog::reject();
}
} // namespace vecto::ui::windows
