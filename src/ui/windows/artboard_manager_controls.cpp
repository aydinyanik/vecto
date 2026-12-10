#include "artboard_manager_controls.hpp"
#include "attribute_help.hpp"
#include "collapsible_attribute_section.hpp"
#include "slice001_controls.hpp"
#include "property_reset.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

ArtboardManagerControls::ArtboardManagerControls(core::EditorServices& editor, std::function<void()> changed,
                        std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("artboardLifecycleControls"));
  setAccessibleName(QStringLiteral("Selected artboard attributes"));
  auto* layout = new QGridLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(3);
  layout->setAlignment(Qt::AlignTop);
  title_ = new QLabel(this);
  title_->setObjectName(QStringLiteral("artboardName"));
  title_->setAccessibleName(QStringLiteral("Dimensions"));
  auto* presets = new QWidget(this);
  auto* preset_layout = new QHBoxLayout(presets); preset_layout->setContentsMargins(0,0,0,0);
  preset_ = new QComboBox(presets); preset_->setAccessibleName(QStringLiteral("Artboard preset"));
  preset_->setObjectName(QStringLiteral("artboardPreset"));
  auto* browse = new QPushButton(QStringLiteral("Presets…"),presets);
  browse->setObjectName(QStringLiteral("artboardPresetPicker"));
  preset_layout->addWidget(preset_,1); preset_layout->addWidget(browse);
  fields_ = new ArtboardSettingsFields([this](const core::ArtboardIntent& draft) {
    apply(editor_.artboards.apply_artboard_settings(draft));
  },true,this);
  document_profile_ = new DocumentProfileControl(editor_, [this](const core::ActionResult& result) { apply(result); }, this);
  fields_->addColorRow(QStringLiteral("Document"), document_profile_);
  document_cmyk_profile_ = new DocumentCmykProfileControl(editor_, [this](const core::ActionResult& result) { apply(result); }, this);
  fields_->addColorRow(QStringLiteral("Document CMYK"), document_cmyk_profile_);
  document_rendering_space_ = new DocumentRenderingSpaceControl(editor_, [this](const core::ActionResult& result) { apply(result); }, this);
  fields_->addColorRow(QStringLiteral("3D Rendering"), document_rendering_space_);
  connect(preset_,qOverload<int>(&QComboBox::activated),this,[this](int index) {
    const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id());
    const auto presets=all_artboard_presets();
    if(!board || index<=0 || std::size_t(index)>presets.size()) return;
    auto draft=*board; apply_artboard_preset(draft,presets[std::size_t(index-1)],true);
    apply(editor_.artboards.apply_artboard_settings(draft));
  });
  connect(browse,&QPushButton::clicked,this,[this] {
    const auto* board=editor_.session.document().find_artboard(editor_.session.active_artboard_id()); if(!board) return;
    ArtboardPresetDialog dialog(*board,[this](const core::ArtboardIntent& draft,core::ResizeAnchor anchor,bool scale) {
      const auto result=editor_.artboards.apply_artboard_settings(draft,anchor,scale); apply(result); return result.ok;
    },this); dialog.exec(); refresh();
  });
  auto* animation = category(QStringLiteral("Animation"));
  auto* background = category(QStringLiteral("Background"));
  background_=new ArtboardBackgroundControls(editor_,changed_,failed_,this);
  auto* seamless = category(QStringLiteral("Seamless"));
  seamless_ = new QComboBox(this);
  seamless_->setObjectName(QStringLiteral("ArtboardSeamless"));
  seamless_->setAccessibleName(QStringLiteral("Artboard seamless edges"));
  // Item order follows core::ArtboardSeamless.
  seamless_->addItems({QStringLiteral("Off"), QStringLiteral("Both"), QStringLiteral("Horizontal"),
                       QStringLiteral("Vertical")});
  bind_combo_default(seamless_, 0);
  bind_attribute_help(seamless_, QStringLiteral("artboard.seamless"));
  connect(seamless_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (index < 0) return;
    apply(editor_.artboards.set_artboard_seamless(editor_.session.active_artboard_id(),
                                                  static_cast<core::ArtboardSeamless>(index)));
  });
  start_ = frame(QStringLiteral("artboardPlaybackStart"),
                 QStringLiteral("Playback start frame"), QStringLiteral("Start"));
  end_ = frame(QStringLiteral("artboardPlaybackEnd"),
               QStringLiteral("Playback end frame"), QStringLiteral("End"));
  fps_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  fps_->setObjectName(QStringLiteral("artboardFps"));
  fps_->setAccessibleName(QStringLiteral("Artboard playback frames per second"));
  fps_->setRange(1.0, 240.0);
  fps_->setDecimals(3);
  fps_->setFieldLabel(QStringLiteral("FPS"));
  fps_->setDefaultValue(core::TimelineIntent{}.fps);
  shutter_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  shutter_->setObjectName(QStringLiteral("artboardShutterAngle"));
  shutter_->setAccessibleName(QStringLiteral("Motion blur shutter angle"));
  shutter_->setFieldLabel(QStringLiteral("Shutter angle (degrees)"));
  shutter_->setRange(0, 360);
  shutter_->setDecimals(2);
  shutter_->setSingleStep(1);
  shutter_->setScrubStep(1);
  shutter_->setDefaultValue(core::TimelineIntent{}.shutter_angle);
  shutter_->setEditingCanceledCallback([this] { refresh(); });
  connect(shutter_, &QDoubleSpinBox::editingFinished, this, [this] { set_timeline(); });
  // The frame range comes right after the size rows, ahead of Print settings.
  auto* timing = new QWidget(this);
  auto* timing_layout = new QGridLayout(timing);
  timing_layout->setContentsMargins(0, 6, 0, 0);
  timing_layout->setSpacing(3);
  timing_layout->addWidget(animation, 0, 0, 1, 2);
  timing_layout->addWidget(start_, 1, 0);
  timing_layout->addWidget(end_, 1, 1);
  timing_layout->addWidget(fps_, 2, 0, 1, 2);
  timing_layout->addWidget(shutter_, 3, 0, 1, 2);
  fields_->addAfterDimensions(timing);
  layout->addWidget(title_, 0, 0, 1, 2);
  layout->addWidget(presets, 1, 0, 1, 2);
  layout->addWidget(fields_, 2, 0, 1, 2);
  layout->addWidget(background, 3, 0, 1, 2);
  layout->addWidget(background_, 4, 0, 1, 2);
  layout->addWidget(seamless, 5, 0, 1, 2);
  layout->addWidget(seamless_, 6, 0, 1, 2);
  // Rarely used: folded until opened (the panel remembers the fold).
  auto* audio = new CollapsibleAttributeSection(QStringLiteral("Audio Output"), [this](QWidget* section) {
    audio_output_ = new ArtboardAudioOutputControls(editor_, changed_, failed_, section);
    return audio_output_;
  }, this);
  audio->setDefaultExpanded(false);
  layout->addWidget(audio, 7, 0, 1, 2);
  // The artboard grid (artboard_grid.hpp) is one document-wide setting.
  grid_columns_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  grid_columns_->setObjectName(QStringLiteral("ArtboardGridColumns"));
  grid_columns_->setAccessibleName(QStringLiteral("Artboards per grid row"));
  grid_columns_->setFieldLabel(QStringLiteral("Columns"));
  grid_columns_->setRange(1, core::kMaximumArtboardColumns);
  grid_columns_->setDecimals(0);
  grid_columns_->setSingleStep(1);
  grid_columns_->setScrubStep(1);
  grid_columns_->setDefaultValue(core::kDefaultArtboardColumns);
  grid_columns_->setEditingCanceledCallback([this] { refresh(); });
  bind_attribute_help(grid_columns_, grid_columns_->objectName());
  const auto commit_columns = [this] {
    const auto columns = static_cast<std::int32_t>(std::lround(grid_columns_->value()));
    if (columns == editor_.session.document().artboard_columns()) return;
    apply(editor_.artboards.set_artboard_columns(columns));
  };
  connect(grid_columns_, &QDoubleSpinBox::editingFinished, this, commit_columns);
  grid_columns_->setStepFinishedCallback(commit_columns);
  auto* grid = new CollapsibleAttributeSection(QStringLiteral("Grid"), grid_columns_, this);
  grid->setDefaultExpanded(false);
  layout->addWidget(grid, 8, 0, 1, 2);
  // Output and document color profiles have their own Color tab.
  color_page_ = new CollapsibleAttributePage(QStringLiteral("Color Profiles"), fields_->colorSection(), this);
  color_page_->setObjectName(QStringLiteral("ArtboardColorScroll"));
  color_page_->hide();
  physics_ = new ArtboardPhysicsControls(editor_, changed_, failed_, this);
  physics_page_ = new QScrollArea(this);
  physics_page_->setObjectName(QStringLiteral("ArtboardPhysicsScroll"));
  physics_page_->setFrameShape(QFrame::NoFrame);
  physics_page_->setWidgetResizable(true);
  physics_page_->setWidget(physics_);
  physics_page_->hide();
  connect(start_, &QDoubleSpinBox::editingFinished, this, [this] { set_range(); });
  connect(end_, &QDoubleSpinBox::editingFinished, this, [this] { set_range(); });
  connect(fps_, &QDoubleSpinBox::editingFinished, this, [this] { set_timeline(); });
}

ArtboardManagerControls::~ArtboardManagerControls() {
  // Child focus-out may emit editingFinished after our callbacks are destroyed.
  for (auto* field : findChildren<QDoubleSpinBox*>())
    disconnect(field, nullptr, this, nullptr);
}

QWidget* ArtboardManagerControls::physics_page() const { return physics_page_; }

QWidget* ArtboardManagerControls::color_page() const { return color_page_; }

void ArtboardManagerControls::refresh() {
  background_->refresh();
  physics_->refresh();
  audio_output_->refresh();
  const auto* board = editor_.session.document().find_artboard(editor_.session.active_artboard_id());
  if (board == nullptr) return;
  fields_->refresh(*board);
  {
    const QSignalBlocker block_seamless(seamless_);
    seamless_->setCurrentIndex(static_cast<int>(board->seamless));
    seamless_->setEnabled(!board->locks.contains(core::LockScope::full_branch) &&
                          !editor_.session.transaction_active() && !editor_.session.text_edit());
  }
  document_profile_->refresh();
  document_cmyk_profile_->refresh();
  document_rendering_space_->refresh();
  const QSignalBlocker block_preset(preset_);
  preset_->clear(); preset_->addItem(QStringLiteral("Custom size"));
  int match=0,index=0;
  for(const auto& preset:all_artboard_presets()) {
    preset_->addItem(preset.name); ++index;
    if(std::abs(preset.width-board->width)<1e-6 && std::abs(preset.height-board->height)<1e-6 &&
       preset_settings_match(preset.settings,board->settings)) match=index;
  }
  preset_->setCurrentIndex(match);
  {
    const QSignalBlocker block_columns(grid_columns_);
    grid_columns_->setValue(editor_.session.document().artboard_columns());
  }
  const QSignalBlocker block_fps(fps_);
  const QSignalBlocker block_shutter(shutter_);
  const QSignalBlocker block_start(start_);
  const QSignalBlocker block_end(end_);
  title_->setText(QStringLiteral("Dimensions"));
  const auto& timeline = editor_.timeline.active_timeline();
  start_->setValue(timeline.playback_start);
  end_->setValue(timeline.playback_end);
  fps_->setValue(timeline.fps);
  shutter_->setValue(timeline.shutter_angle);
}

QLabel* ArtboardManagerControls::category(QString text) {
  auto* label = new AttributeGroupTitle(text, this);
  label->setObjectName(QStringLiteral("artboardAttributeCategory"));
  return label;
}

vecto::ui::ScrubbableDoubleSpinBox* ArtboardManagerControls::frame(
    QString object_name, QString accessible_name, QString label) {
  auto* spin = new vecto::ui::ScrubbableDoubleSpinBox(this);
  spin->setObjectName(std::move(object_name));
  spin->setAccessibleName(std::move(accessible_name));
  spin->setRange(-1000000000.0, 1000000000.0);
  spin->setDecimals(0);
  spin->setSingleStep(1.0);
  spin->setScrubStep(1.0);
  spin->setDefaultValue(label == QStringLiteral("Start") ? 0.0 : 120.0);
  spin->setFieldLabel(std::move(label));
  return spin;
}

void ArtboardManagerControls::apply(const core::ActionResult& result) {
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    refresh();
    return;
  }
  changed_();
}

void ArtboardManagerControls::set_timeline() {
  const auto& timeline = editor_.timeline.active_timeline();
  const auto start = static_cast<std::int32_t>(std::llround(start_->value()));
  const auto end = static_cast<std::int32_t>(std::llround(end_->value()));
  if (timeline.fps == fps_->value() && timeline.playback_start == start &&
      timeline.playback_end == end && timeline.shutter_angle == shutter_->value()) return;
  apply(editor_.timeline.edit_timeline(fps_->value(), start, end, shutter_->value()));
}

void ArtboardManagerControls::set_range() { set_timeline(); }

}  // namespace vecto::ui::windows
