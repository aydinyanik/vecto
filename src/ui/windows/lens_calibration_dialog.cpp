#include "lens_calibration_dialog.hpp"
#include "attribute_tooltips.hpp"
#include "calibration_clip_opener.hpp"
#include "file_browser_dialog.hpp"
#include "lens_calibration_map.hpp"
#include "lens_presets.hpp"
#include "menu_button.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/video_intent.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QResizeEvent>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QSizeGrip>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <system_error>

namespace vecto::ui::windows {
namespace {
// The standard printed patterns per kind: columns, rows, spacing (mm).
constexpr std::array<std::array<double, 3>, 3> kTargetDefaults{{{9, 6, 25}, {7, 6, 20}, {4, 11, 20}}};
QString role_text(core::CalibrationFrameRole role, core::CalibrationFrameUse use) {
  if (use == core::CalibrationFrameUse::include && role != core::CalibrationFrameRole::calibrate) return QStringLiteral("Not used (limit 60)");
  QString text = role == core::CalibrationFrameRole::calibrate ? QStringLiteral("Calibration")
               : role == core::CalibrationFrameRole::held_out ? QStringLiteral("Held out") : QStringLiteral("Not used");
  if (use != core::CalibrationFrameUse::automatic) text += QStringLiteral(" (set)");
  return text;
}
ui::NumericField* number(QWidget* parent, const QString& label, const QString& name, double value, double minimum, double maximum,
                         int decimals, double step, const QString& suffix = {}) {
  auto* field = ui::make_numeric_field(label, value, {.object_name = name, .accessible_name = label, .minimum = minimum, .maximum = maximum,
      .decimals = decimals, .step = step, .keyboard_tracking = false, .suffix = suffix}, parent);
  field->setToolTip(attribute_tooltip(name));
  field->editor()->setValue(value);
  return field;
}
bool same_detection(const core::CalibrationTarget& a, const core::CalibrationTarget& b) {
  return a.kind == b.kind && a.columns == b.columns && a.rows == b.rows;
}
// A weak pointer that was given a source (expired or not), unlike a default-constructed one.
bool has_owner(const std::weak_ptr<core::VideoFrameSource>& source) {
  const std::weak_ptr<core::VideoFrameSource> none;
  return source.owner_before(none) || none.owner_before(source);
}
std::string file_key(const std::filesystem::path& file) {
  std::error_code error;
  const auto size = std::filesystem::file_size(file, error);
  const auto time = std::filesystem::last_write_time(file, error).time_since_epoch().count();
  return "file:" + std::filesystem::absolute(file, error).string() + ':' + std::to_string(size) + ':' + std::to_string(time);
}
} // namespace

LensCalibrationDialog::LensCalibrationDialog(QWidget* parent, core::EditorServices& editor, core::Uuid tracker, std::function<void()> changed)
    : ProductDialog(parent, QStringLiteral("Lens Calibration"),
          QStringLiteral("Film a printed checkerboard or circle grid with this footage's camera and lens, moving and tilting it over the whole "
                         "frame and into its corners. Detect it, calibrate, then apply the measured lens to the footage."),
          DialogTone::question, u"scan"),
      editor_(editor), tracker_(tracker), changed_(std::move(changed)) {
  setObjectName(QStringLiteral("tracking.calibration"));
  setModal(false);
  setAttribute(Qt::WA_DeleteOnClose);
  // Resizable, the body scrolling on short screens (review m8): not the shared dialog's fixed size.
  layout()->setSizeConstraint(QLayout::SetDefaultConstraint);
  body_ = new QWidget;
  body_->setObjectName(QStringLiteral("tracking.calibration.body"));
  auto* column = new QVBoxLayout(body_); column->setContentsMargins(0, 0, 4, 0); column->setSpacing(8);
  auto* grid = new QGridLayout; grid->setContentsMargins(0, 0, 0, 0); grid->setHorizontalSpacing(8); grid->setVerticalSpacing(6);
  const auto label = [&](const QString& text, int row) { grid->addWidget(new QLabel(text, body_), row, 0); };
  label(QStringLiteral("Clip"), 0);
  clip_ = new QComboBox(body_); clip_->setObjectName(QStringLiteral("tracking.calibration.clip"));
  clip_->setToolTip(attribute_tooltip(clip_->objectName())); clip_->setAccessibleName(QStringLiteral("Calibration clip"));
  grid->addWidget(clip_, 0, 1, 1, 4);
  label(QStringLiteral("Target"), 1);
  kind_ = new QComboBox(body_); kind_->setObjectName(QStringLiteral("tracking.calibration.target"));
  for (const auto& t : core::kCalibrationTargetLabels) kind_->addItem(QString::fromUtf8(t.data(), qsizetype(t.size())));
  kind_->setToolTip(attribute_tooltip(kind_->objectName())); kind_->setAccessibleName(QStringLiteral("Calibration target"));
  grid->addWidget(kind_, 1, 1);
  columns_ = number(body_, QStringLiteral("Columns"), QStringLiteral("tracking.calibration.columns"), 9, core::kCalibrationGridMin,
                    core::kCalibrationGridMax, 0, 1);
  rows_ = number(body_, QStringLiteral("Rows"), QStringLiteral("tracking.calibration.rows"), 6, core::kCalibrationGridMin, core::kCalibrationGridMax, 0, 1);
  spacing_ = number(body_, QStringLiteral("Spacing"), QStringLiteral("tracking.calibration.spacing"), 25, core::kCalibrationSpacingMin,
                    core::kCalibrationSpacingMax, 1, .5, QStringLiteral(" mm"));
  grid->addWidget(columns_, 1, 2); grid->addWidget(rows_, 1, 3); grid->addWidget(spacing_, 1, 4);
  label(QStringLiteral("Lens Model"), 2);
  model_ = new QComboBox(body_); model_->setObjectName(QStringLiteral("tracking.calibration.model"));
  for (const auto& m : core::kLensModelLabels) model_->addItem(QString::fromUtf8(m.data(), qsizetype(m.size())));
  model_->setToolTip(attribute_tooltip(model_->objectName())); model_->setAccessibleName(QStringLiteral("Calibration lens model"));
  if (const auto* intent = editor_.session.document().motion_tracking.find(tracker_); intent && intent->lens.known)
    model_->setCurrentIndex(int(intent->lens.model));
  grid->addWidget(model_, 2, 1);
  locks_ = new MenuButton(body_); locks_->setObjectName(QStringLiteral("tracking.calibration.locks"));
  locks_->setToolTip(attribute_tooltip(locks_->objectName())); locks_->setAccessibleName(QStringLiteral("Locked lens terms"));
  locks_->setPopupMode(QToolButton::InstantPopup);
  auto* lock_menu = new QMenu(locks_);
  for (const auto* name : {"Principal Point", "K2", "K3", "P1, P2"}) {
    auto* action = lock_menu->addAction(QString::fromLatin1(name));
    action->setCheckable(true);
    connect(action, &QAction::toggled, this, [this] {
      QStringList on;
      for (auto* a : locks_->menu()->actions()) if (a->isChecked()) on << a->text();
      locks_->setText(on.isEmpty() ? QStringLiteral("Lock: None (automatic)") : QStringLiteral("Lock: ") + on.join(QStringLiteral(", ")));
      refresh_frames(); refresh_result(); save_settings();
    });
  }
  locks_->setMenu(lock_menu);
  locks_->setText(QStringLiteral("Lock: None (automatic)"));
  grid->addWidget(locks_, 2, 2, 1, 3);
  column->addLayout(grid);
  // Detection.
  auto* detect_row = new QHBoxLayout; detect_row->setSpacing(8);
  detect_ = new QPushButton(QStringLiteral("Detect Target"), body_); detect_->setObjectName(QStringLiteral("tracking.calibration.detect"));
  detect_->setToolTip(attribute_tooltip(detect_->objectName()));
  progress_ = new QProgressBar(body_); progress_->setObjectName(QStringLiteral("tracking.calibration.progress"));
  progress_->setRange(0, 1000); progress_->setValue(0); progress_->setTextVisible(false);
  detect_row->addWidget(detect_); detect_row->addWidget(progress_, 1);
  column->addLayout(detect_row);
  // The status wraps to as many lines as it needs (review m1).
  status_ = new QLabel(body_); status_->setObjectName(QStringLiteral("tracking.calibration.status"));
  status_->setWordWrap(true); status_->setMinimumWidth(560);
  status_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  column->addWidget(status_);
  // Map and frames.
  auto* panes = new QHBoxLayout; panes->setSpacing(10);
  auto* left = new QVBoxLayout; left->setSpacing(4);
  view_ = new QComboBox(body_); view_->setObjectName(QStringLiteral("tracking.calibration.view"));
  view_->addItems({QStringLiteral("Coverage"), QStringLiteral("Residuals")});
  view_->setToolTip(attribute_tooltip(view_->objectName())); view_->setAccessibleName(QStringLiteral("Calibration map"));
  map_ = new LensCalibrationMap(body_);
  map_->setToolTip(attribute_tooltip(map_->objectName()));
  left->addWidget(view_); left->addWidget(map_); left->addStretch(1);
  panes->addLayout(left);
  auto* right = new QVBoxLayout; right->setSpacing(4);
  frames_ = new QTreeWidget(body_); frames_->setObjectName(QStringLiteral("tracking.calibration.frames"));
  frames_->setToolTip(attribute_tooltip(frames_->objectName()));
  frames_->setHeaderLabels({QStringLiteral("Frame"), QStringLiteral("Use"), QStringLiteral("Error")});
  frames_->setRootIsDecorated(false); frames_->setUniformRowHeights(true);
  frames_->setContextMenuPolicy(Qt::CustomContextMenu);
  frames_->setMinimumSize(270, 240);
  frames_->header()->setStretchLastSection(false);
  frames_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  frames_->setColumnWidth(1, 124); frames_->setColumnWidth(2, 62);
  automatic_ = new QPushButton(QStringLiteral("Automatic Selection"), body_);
  automatic_->setObjectName(QStringLiteral("tracking.calibration.auto-select"));
  automatic_->setToolTip(attribute_tooltip(automatic_->objectName()));
  calibrate_ = new QPushButton(QStringLiteral("Calibrate"), body_); calibrate_->setObjectName(QStringLiteral("tracking.calibration.run"));
  calibrate_->setToolTip(attribute_tooltip(calibrate_->objectName()));
  auto* frame_actions = new QHBoxLayout; frame_actions->setSpacing(8);
  frame_actions->addWidget(automatic_); frame_actions->addStretch(1); frame_actions->addWidget(calibrate_);
  right->addWidget(frames_, 1); right->addLayout(frame_actions);
  panes->addLayout(right, 1);
  column->addLayout(panes, 1);
  result_text_ = new QLabel(body_); result_text_->setObjectName(QStringLiteral("tracking.calibration.result"));
  result_text_->setWordWrap(true); result_text_->setMinimumHeight(96);
  result_text_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  result_text_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  column->addWidget(result_text_);
  scroll_ = new QScrollArea(this);
  scroll_->setObjectName(QStringLiteral("tracking.calibration.scroll"));
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setWidgetResizable(true);
  scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll_->setWidget(body_);
  // The dialog's own surface shows through (every theme).
  scroll_->setAutoFillBackground(false); scroll_->viewport()->setAutoFillBackground(false); body_->setAutoFillBackground(false);
  add_body(scroll_);
  // Actions: Save Preset and Apply keep the dialog open on a refusal.
  save_ = add_button(QStringLiteral("Save Preset…"), QDialog::Accepted, ButtonRole::secondary);
  save_->setObjectName(QStringLiteral("tracking.calibration.save-preset")); save_->setToolTip(attribute_tooltip(save_->objectName()));
  disconnect(save_, &QPushButton::clicked, this, nullptr);
  connect(save_, &QPushButton::clicked, this, [this] {
    if (result_current() && scan_)
      if (save_lens_preset(this, result_->lens, scan_->width, scan_->height, [this](QString message) { set_status(message); }))
        set_status(QStringLiteral("The lens is saved as a preset (Tracker tab › Lens › Lens Presets)."));
  });
  add_cancel_button(QStringLiteral("Close"));
  apply_ = add_button(QStringLiteral("Apply to Footage"), QDialog::Accepted, ButtonRole::primary);
  apply_->setObjectName(QStringLiteral("tracking.calibration.apply")); apply_->setToolTip(attribute_tooltip(apply_->objectName()));
  disconnect(apply_, &QPushButton::clicked, this, nullptr);
  connect(apply_, &QPushButton::clicked, this, [this] { apply(); });
  // No default button (review M2): Enter in the frame list or after a scrub field never starts anything.
  // QDialog would otherwise make the first auto-default button (Detect Target) the default when shown.
  set_default_button(nullptr);
  for (auto* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
  grip_ = new QSizeGrip(this);
  grip_->setObjectName(QStringLiteral("tracking.calibration.grip"));
  timer_ = new QTimer(this); timer_->setInterval(40);
  connect(timer_, &QTimer::timeout, this, [this] { poll(); });
  watch_ = new QTimer(this); watch_->setInterval(250);
  connect(watch_, &QTimer::timeout, this, [this] { watch(); });
  connect(clip_, &QComboBox::activated, this, [this](int index) { clip_chosen(index); });
  connect(kind_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (index < 0) return;
    // Typed values stay: only fields still at the previous kind's defaults follow the new kind (review m13).
    const auto& previous = kTargetDefaults[std::size_t(last_kind_)];
    const auto& next = kTargetDefaults[std::size_t(index)];
    const std::array<ui::NumericField*, 3> fields{columns_, rows_, spacing_};
    for (std::size_t i = 0; i < fields.size(); ++i) {
      if (fields[i]->editor()->value() != previous[i]) continue;
      const QSignalBlocker blocker(fields[i]->editor());
      fields[i]->editor()->setValue(next[i]);
    }
    last_kind_ = index;
    target_changed(true);
  });
  for (auto* field : {columns_, rows_})
    connect(field->editor(), qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { target_changed(true); });
  connect(spacing_->editor(), qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { target_changed(false); });
  connect(model_, &QComboBox::currentIndexChanged, this, [this] { refresh_frames(); refresh_result(); save_settings(); });
  connect(view_, &QComboBox::currentIndexChanged, this, [this](int index) {
    map_->set_view(index == 1 ? LensCalibrationMap::View::residuals : LensCalibrationMap::View::coverage);
  });
  connect(detect_, &QPushButton::clicked, this, [this] { start_scan(); });
  connect(calibrate_, &QPushButton::clicked, this, [this] { start_fit(); });
  connect(automatic_, &QPushButton::clicked, this, [this] {
    if (fit_job_) return;
    std::ranges::fill(uses_, core::CalibrationFrameUse::automatic);
    reselect();
  });
  connect(frames_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column_index) {
    if (column_index != 1) return;
    const auto i = std::size_t(frames_->indexOfTopLevelItem(item));
    if (i >= uses_.size()) return;
    const bool used = item->checkState(1) == Qt::Checked;
    if (used == (roles_[i] != core::CalibrationFrameRole::unused)) return;
    if (!set_use(i, used ? core::CalibrationFrameUse::include : core::CalibrationFrameUse::exclude)) refresh_frames();
  });
  connect(frames_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
    const int i = item ? frames_->indexOfTopLevelItem(item) : -1;
    map_->set_highlight(i >= 0 ? std::optional<std::size_t>(std::size_t(i)) : std::nullopt);
  });
  connect(frames_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& at) { frame_menu(at); });
  session_generation_ = editor_.session.document_session_generation();
  history_revision_ = editor_.session.history_revision();
  populate_clips();
  restore_settings();
  set_status(core::lens_calibrator_available() ? QStringLiteral("Choose the clip and its target, then Detect Target.")
                                               : QStringLiteral("Lens calibration is unavailable in this build (the optional analysis libraries are missing)."));
  restore_work();
  refresh_frames();
  refresh_result();
  refresh_inputs();
}
LensCalibrationDialog::~LensCalibrationDialog() {
  // Nothing is lost by closing (review M2): a running scan stops and keeps its frames for the session.
  if (scan_job_) scan_job_->stop();
  save_work();
  save_settings();
}

void LensCalibrationDialog::fit_to_screen(bool grow_only) {
  // Polished and laid out (first show, or a longer result): the whole body when the screen has room, else as much
  // as fits (the body scrolls), kept on the screen.
  const auto* screen = this->screen() ? this->screen() : QGuiApplication::primaryScreen();
  const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
  scroll_->setMinimumWidth(body_->sizeHint().width() + scroll_->verticalScrollBar()->sizeHint().width());
  layout()->activate();
  const int width = std::max(this->width(), minimumSizeHint().width());
  const int viewport = width - (this->width() - scroll_->viewport()->width());
  const int content = body_->hasHeightForWidth() ? body_->heightForWidth(viewport) : body_->sizeHint().height();
  const int chrome = height() - scroll_->viewport()->height();
  const int height = std::min(available.height() - 32, chrome + content + 2);
  if (grow_only && height <= this->height()) return;
  if (!grow_only) setMinimumHeight(std::min(height, chrome + 260));
  resize(width, height);
  const QRect frame = geometry();
  move(std::clamp(frame.x(), available.left(), std::max(available.left(), available.right() - frame.width())),
       std::clamp(frame.y(), available.top(), std::max(available.top(), available.bottom() - frame.height())));
}
void LensCalibrationDialog::showEvent(QShowEvent* event) {
  ProductDialog::showEvent(event);
  if (!fitted_to_screen_) { fitted_to_screen_ = true; fit_to_screen(); }
  watch();
  watch_->start();
}
void LensCalibrationDialog::resizeEvent(QResizeEvent* event) {
  ProductDialog::resizeEvent(event);
  grip_->move(width() - grip_->sizeHint().width() - 6, height() - grip_->sizeHint().height() - 6);
  grip_->raise();
}

void LensCalibrationDialog::populate_clips() {
  const QSignalBlocker blocker(clip_);
  const auto selected = clip_key();
  // Clips given directly and chosen files stay; the document's footage is listed afresh (review m5).
  std::vector<ClipEntry> direct, files;
  for (auto& entry : clips_) {
    if (entry.direct) direct.push_back(std::move(entry));
    else if (!entry.file.empty()) files.push_back(std::move(entry));
  }
  clips_ = std::move(direct);
  const auto& document = editor_.session.document();
  const auto footage = [&]() -> core::Uuid {
    const auto* tracker = document.motion_tracking.find(tracker_);
    return tracker ? document.motion_tracking.footage(tracker->owner) : core::Uuid{};
  }();
  int preferred = -1;
  for (const auto& image : document.raster.images()) {
    if (!image.video || !image.video_source || !(image.video->frames_per_second > 0)) continue;
    // Another clip than the tracker's footage is the likely calibration clip.
    if (preferred < 0 && image.id != footage) preferred = int(clips_.size());
    clips_.push_back({"image:" + image.id.text(), std::string(document.name_of(image.id)), image.id, {}, {}, false});
  }
  for (auto& entry : files) clips_.push_back(std::move(entry));
  if (calibration_clip_opener()) clips_.push_back({{}, "Choose File…", {}, {}, {}, true});
  // Unchanged entries keep the combo as it is (most document edits do not touch the footage).
  bool same = clip_->count() == int(clips_.size());
  for (std::size_t i = 0; same && i < clips_.size(); ++i) same = clip_->itemText(int(i)) == QString::fromStdString(clips_[i].name);
  if (same && !selected.empty()) return;
  clip_->clear();
  for (const auto& entry : clips_) clip_->addItem(QString::fromStdString(entry.name));
  const bool any = std::ranges::any_of(clips_, [](const ClipEntry& entry) { return !entry.chooser; });
  if (clips_.empty()) clip_->addItem(QStringLiteral("No footage — place the calibration clip in the document"));
  int index = std::max(0, preferred);
  if (!selected.empty())
    if (const auto it = std::ranges::find(clips_, selected, &ClipEntry::key); it != clips_.end()) index = int(it - clips_.begin());
  if (!any && calibration_clip_opener()) index = 0;
  last_clip_ = index;
  clip_->setCurrentIndex(index);
}
void LensCalibrationDialog::set_clip(core::LensCalibrationClip clip) {
  const QSignalBlocker blocker(clip_);
  ClipEntry entry{"clip:" + clip.name, clip.name, {}, {}, std::move(clip), false};
  clip_->insertItem(0, QString::fromStdString(entry.name));
  clips_.insert(clips_.begin(), std::move(entry));
  clip_->setCurrentIndex(0); clip_->setEnabled(true);
  last_clip_ = 0;
  target_changed(true);
}
std::string LensCalibrationDialog::clip_key() const {
  const int index = clip_ ? clip_->currentIndex() : -1;
  return index >= 0 && std::size_t(index) < clips_.size() && !clips_[std::size_t(index)].chooser ? clips_[std::size_t(index)].key : std::string{};
}
std::shared_ptr<core::VideoFrameSource> LensCalibrationDialog::clip_source(const ClipEntry& entry) const {
  if (entry.direct) return entry.direct->source;
  if (entry.image.empty()) return {};
  const auto* image = editor_.session.document().raster.find_image(entry.image);
  return image && image->video ? image->video_source : nullptr;
}
void LensCalibrationDialog::clip_chosen(int index) {
  if (index < 0 || std::size_t(index) >= clips_.size()) return;
  if (clips_[std::size_t(index)].chooser) {
    const auto path = run_file_browser(this, {.mode = FileBrowserMode::open, .title = QStringLiteral("Choose the Calibration Clip"),
                                              .filters = QStringLiteral("Video (*.mp4 *.mov *.m4v *.mkv *.webm *.avi *.mxf);;All files (*)")});
    if (path.isEmpty()) { const QSignalBlocker blocker(clip_); clip_->setCurrentIndex(last_clip_); return; }
    const std::filesystem::path file(path.toStdU16String());
    ClipEntry entry{file_key(file), file.filename().string(), {}, file, {}, false};
    const QSignalBlocker blocker(clip_);
    if (const auto it = std::ranges::find(clips_, entry.key, &ClipEntry::key); it != clips_.end()) index = int(it - clips_.begin());
    else {
      index = clip_->count() - 1;
      clip_->insertItem(index, QString::fromStdU16String(file.filename().u16string()));
      clips_.insert(clips_.begin() + index, std::move(entry));
    }
    clip_->setCurrentIndex(index);
  }
  if (index != last_clip_) { last_clip_ = index; target_changed(true); }
}
core::CalibrationTarget LensCalibrationDialog::target() const {
  core::CalibrationTarget t;
  t.kind = static_cast<core::CalibrationTargetKind>(std::max(0, kind_->currentIndex()));
  t.columns = std::uint32_t(std::lround(columns_->editor()->value()));
  t.rows = std::uint32_t(std::lround(rows_->editor()->value()));
  t.spacing = spacing_->editor()->value();
  return t;
}
core::CalibrationLocks LensCalibrationDialog::locks() const {
  const auto actions = locks_->menu()->actions();
  return {actions[0]->isChecked(), actions[1]->isChecked(), actions[2]->isChecked(), actions[3]->isChecked()};
}
core::LensModelKind LensCalibrationDialog::model() const { return static_cast<core::LensModelKind>(std::max(0, model_->currentIndex())); }
CalibrationFitInputs LensCalibrationDialog::current_inputs() const { return {scan_, roles_, model(), locks()}; }
bool LensCalibrationDialog::result_current() const { return result_ && result_inputs_.matches(current_inputs()); }

void LensCalibrationDialog::target_changed(bool detection) {
  if (!detection) {
    // The lens does not depend on the spacing: the detections and the calibration stay (review M2).
    if (scan_ || scan_job_)
      set_status(QStringLiteral("The spacing only scales the reported target distances: the detections and the calibration are kept."));
    save_settings();
    return;
  }
  const auto key = clip_key();
  const auto now = target();
  if (key == work_clip_ && same_detection(now, work_target_)) return;
  const bool had = scan_ || scan_job_;
  // Detections belong to one clip and target: the current work is set aside for the session (a running
  // scan stops and keeps its frames there), and the work for the new choice, if any, comes back.
  if (scan_job_) scan_job_->stop();
  save_work();
  clear_work();
  work_clip_ = key; work_target_ = now;
  restore_work();
  if (!scan_ && !scan_job_ && had)
    set_status(QStringLiteral("The clip or target changed: Detect Target again. The previous detections are kept for this session "
                              "(choose that clip and target again to restore them)."));
  refresh_frames(); refresh_result(); refresh_inputs();
  save_settings();
}
void LensCalibrationDialog::clear_work() {
  scan_job_.reset(); fit_job_.reset(); stopping_ = false;
  scan_.reset(); result_.reset(); result_inputs_ = {}; uses_.clear(); roles_.clear(); scan_status_.clear();
  map_->set_scan({}, {}); map_->set_result({}); view_->setCurrentIndex(0); // a new scan is looked at by its coverage
  progress_->setValue(0); detect_->setText(QStringLiteral("Detect Target")); calibrate_->setText(QStringLiteral("Calibrate"));
  timer_->stop();
}
void LensCalibrationDialog::save_work() {
  if (work_clip_.empty() || (!scan_ && !scan_job_)) return;
  CalibrationWork work{scan_, uses_, result_, result_inputs_, scan_status_.toStdString(), scan_job_, {}};
  if (const auto it = std::ranges::find(clips_, work_clip_, &ClipEntry::key); it != clips_.end())
    if (const auto source = clip_source(*it)) work.source = source;
  LensCalibrationSession::instance().put(work_clip_, work_target_, std::move(work));
}
void LensCalibrationDialog::restore_work() {
  auto& session = LensCalibrationSession::instance();
  auto* work = work_clip_.empty() ? nullptr : session.find(work_clip_, work_target_);
  if (!work) return;
  // A replaced clip (another source under the same footage) is another clip.
  const auto it = std::ranges::find(clips_, work_clip_, &ClipEntry::key);
  if (has_owner(work->source) && (it == clips_.end() || work->source.lock() != clip_source(*it))) { session.erase(work_clip_, work_target_); return; }
  scan_job_ = work->job;
  scan_ = work->scan; uses_ = work->uses; result_ = work->result; result_inputs_ = work->result_inputs;
  scan_status_ = QString::fromStdString(work->status);
  if (scan_job_) {
    // A scan stopped when its dialog closed: it finishes in the background and keeps what it examined.
    stopping_ = true;
    detect_->setText(QStringLiteral("Stopping…"));
    set_status(QStringLiteral("Finishing the scan that was stopped when the dialog closed…"));
    timer_->start();
  }
  if (scan_) {
    uses_.resize(scan_->detections.size(), core::CalibrationFrameUse::automatic);
    roles_ = core::select_calibration_frames(*scan_, uses_);
    map_->set_scan(scan_, roles_);
    map_->set_result(result_);
    if (result_) view_->setCurrentIndex(1);
    set_status(QStringLiteral("Restored from this session: ") + scan_status_);
  }
}
void LensCalibrationDialog::save_settings() const {
  LensCalibrationSession::instance().put_settings(tracker_, {clip_key(), target(), model(), locks()});
}
void LensCalibrationDialog::restore_settings() {
  if (const auto* settings = LensCalibrationSession::instance().settings(tracker_)) {
    const QSignalBlocker clip_blocker(clip_), kind_blocker(kind_), model_blocker(model_);
    auto it = std::ranges::find(clips_, settings->clip, &ClipEntry::key);
    if (it == clips_.end() && settings->clip.rfind("file:", 0) == 0 && calibration_clip_opener()) {
      // A chosen file comes back when it is still there, unchanged.
      const auto path_end = settings->clip.rfind(':', settings->clip.rfind(':') - 1);
      const std::filesystem::path file(settings->clip.substr(5, path_end - 5));
      if (file_key(file) == settings->clip) {
        const int at = int(clips_.size()) - 1;
        clips_.insert(clips_.begin() + at, {settings->clip, file.filename().string(), {}, file, {}, false});
        clip_->insertItem(at, QString::fromStdU16String(file.filename().u16string()));
        it = clips_.begin() + at;
      }
    }
    if (it != clips_.end()) { last_clip_ = int(it - clips_.begin()); clip_->setCurrentIndex(last_clip_); }
    kind_->setCurrentIndex(int(settings->target.kind));
    for (auto* field : {columns_, rows_, spacing_}) field->editor()->blockSignals(true);
    columns_->editor()->setValue(settings->target.columns); rows_->editor()->setValue(settings->target.rows);
    spacing_->editor()->setValue(settings->target.spacing);
    for (auto* field : {columns_, rows_, spacing_}) field->editor()->blockSignals(false);
    model_->setCurrentIndex(int(settings->model));
    const auto actions = locks_->menu()->actions();
    const std::array<bool, 4> on{settings->locks.principal_point, settings->locks.k2, settings->locks.k3, settings->locks.tangential};
    for (std::size_t i = 0; i < on.size(); ++i) actions[qsizetype(i)]->setChecked(on[i]);
  }
  last_kind_ = std::max(0, kind_->currentIndex());
  work_clip_ = clip_key(); work_target_ = target();
}
void LensCalibrationDialog::set_status(const QString& text) { status_->setText(text); }

void LensCalibrationDialog::start_scan() {
  if (scan_job_) {
    // Stop keeps the frames examined so far (review M3): the job publishes them when it ends.
    if (!stopping_) { scan_job_->stop(); stopping_ = true; detect_->setText(QStringLiteral("Stopping…")); refresh_inputs(); }
    return;
  }
  if (fit_job_) return;
  const auto index = std::size_t(std::max(0, clip_->currentIndex()));
  if (index >= clips_.size() || clips_[index].chooser) { set_status(QStringLiteral("Place the calibration clip in the document or choose its file.")); return; }
  const auto& entry = clips_[index];
  core::LensCalibrationScanRequest request;
  request.target = target();
  if (!entry.file.empty()) {
    request.open = [opener = calibration_clip_opener(), file = entry.file](std::stop_token stop) { return opener(file, stop); };
  } else if (entry.direct) {
    request.clip = *entry.direct;
  } else {
    const auto* image = editor_.session.document().raster.find_image(entry.image);
    if (!image || !image->video || !image->video_source) { set_status(QStringLiteral("The calibration clip is no longer in the document.")); return; }
    request.clip = {image->video_source, image->video->frames_per_second, image->video->source_in, core::video_source_out(*image->video), entry.name};
  }
  std::shared_ptr<core::LensCalibrationScanJob> job;
  try {
    job = std::make_shared<core::LensCalibrationScanJob>(std::move(request));
  } catch (const std::exception& error) { set_status(QString::fromUtf8(error.what())); return; }
  // A new scan of this clip and target replaces the previous one (Detect Target was asked for).
  clear_work();
  work_clip_ = entry.key; work_target_ = target();
  LensCalibrationSession::instance().erase(work_clip_, work_target_);
  scan_job_ = std::move(job);
  refresh_frames(); refresh_result(); refresh_inputs();
  detect_->setText(QStringLiteral("Stop"));
  set_status(QStringLiteral("Opening the clip…"));
  timer_->start();
}
void LensCalibrationDialog::start_fit() {
  if (!scan_ || fit_job_ || scan_job_) return;
  auto inputs = current_inputs();
  try {
    auto problem = core::lens_calibration_problem(*scan_, roles_, inputs.model, inputs.locks);
    problem.target.spacing = target().spacing; // the current spacing (it scales the reported distances only)
    fit_job_ = std::make_unique<core::LensCalibrationFitJob>(std::move(problem));
  } catch (const std::exception& error) { set_status(QString::fromUtf8(error.what())); return; }
  // Its inputs are locked while it runs (review M1); the result records them as well.
  fit_inputs_ = std::move(inputs);
  calibrate_->setText(QStringLiteral("Calibrating…"));
  refresh_frames(); refresh_inputs();
  timer_->start();
}
void LensCalibrationDialog::scan_finished(const core::LensCalibrationScanSnapshot& s) {
  if (!s.error.empty()) { set_status(QString::fromUtf8(s.error.c_str())); return; }
  if (!s.scan || (s.stopped && s.scan->detections.empty())) {
    set_status(s.scan ? QStringLiteral("Stopped after %1 of %2 frames: the whole target was not found in any.").arg(s.examined).arg(s.total)
                      : QStringLiteral("Stopped: nothing was examined."));
    return;
  }
  scan_ = s.scan;
  uses_.assign(scan_->detections.size(), core::CalibrationFrameUse::automatic);
  result_.reset(); result_inputs_ = {};
  view_->setCurrentIndex(0);
  QString text = s.stopped ? QStringLiteral("Stopped after %1 of %2 frames: the whole target in %3").arg(scan_->examined).arg(s.total)
                                 .arg(scan_->detections.size())
                           : QStringLiteral("The whole target is in %1 of %2 frames examined").arg(scan_->detections.size()).arg(scan_->examined);
  QStringList rejected;
  if (scan_->blurred) rejected << QStringLiteral("%1 too blurred").arg(scan_->blurred);
  if (scan_->inconsistent) rejected << QStringLiteral("%1 with an implausible point order").arg(scan_->inconsistent);
  if (scan_->not_found) rejected << QStringLiteral("%1 without the whole target").arg(scan_->not_found);
  if (!rejected.isEmpty()) text += QStringLiteral(" (") + rejected.join(QStringLiteral(", ")) + QStringLiteral(")");
  text += QStringLiteral(" · %1 s · peak memory about %2 MB").arg(s.seconds, 0, 'f', 1).arg(double(s.peak_bytes) / 1e6, 0, 'f', 0);
  if (scan_->detections.size() < core::kCalibrationMinFrames) text += QStringLiteral(". Calibration needs at least four such frames.");
  else if (s.stopped) text += QStringLiteral(". Calibrate uses these frames; Detect Target scans the whole clip again.");
  scan_status_ = text;
  reselect();
  set_status(text);
}
void LensCalibrationDialog::poll() {
  if (scan_job_) {
    const auto s = scan_job_->snapshot();
    progress_->setValue(int(std::lround(1000 * s.fraction)));
    if (!s.finished) {
      if (s.total && !stopping_)
        set_status(QStringLiteral("Detecting: %1 of %2 frames · the whole target in %3").arg(s.examined).arg(s.total).arg(s.found));
    } else {
      scan_job_.reset(); stopping_ = false;
      detect_->setText(QStringLiteral("Detect Target"));
      scan_finished(s);
      refresh_frames(); refresh_result(); refresh_inputs();
      save_work();
    }
  }
  if (fit_job_) {
    const auto s = fit_job_->snapshot();
    if (s.finished) {
      fit_job_.reset();
      calibrate_->setText(QStringLiteral("Calibrate"));
      if (!s.error.empty()) set_status(QString::fromUtf8(s.error.c_str()));
      if (s.result) {
        result_ = s.result; result_inputs_ = std::move(fit_inputs_);
        map_->set_result(result_);
        view_->setCurrentIndex(1);
      }
      fit_inputs_ = {};
      refresh_frames(); refresh_result(); refresh_inputs();
      if (s.result && !result_current())
        set_status(QStringLiteral("The calibration finished after its frames or settings changed: it is stale and cannot be applied. "
                                  "Calibrate again."));
      save_work();
    }
  }
  if (!scan_job_ && !fit_job_) timer_->stop();
}
void LensCalibrationDialog::watch() {
  // The document was closed or another one opened: its tracker is gone with it (review m5).
  if (!editor_.session.document_open() || editor_.session.document_session_generation() != session_generation_) { close(); return; }
  const bool missing = !editor_.session.document().motion_tracking.find(tracker_);
  if (missing != tracker_missing_) {
    tracker_missing_ = missing;
    set_status(missing ? QStringLiteral("This Motion Tracker was deleted: Apply to Footage is unavailable (undo the deletion to apply).")
                       : QStringLiteral("The Motion Tracker is back: Apply to Footage is available again."));
    refresh_result();
  }
  if (const auto revision = editor_.session.history_revision(); revision != history_revision_) {
    history_revision_ = revision;
    // Footage placed, removed or replaced since: the clip list follows; a scan of a removed or replaced
    // clip is set aside (the session keeps it for the clip it came from).
    const auto before = work_clip_;
    populate_clips();
    const auto it = std::ranges::find(clips_, before, &ClipEntry::key);
    const auto* work = before.empty() ? nullptr : LensCalibrationSession::instance().find(before, work_target_);
    const bool replaced = it != clips_.end() && work && has_owner(work->source) && work->source.lock() != clip_source(*it);
    if (!before.empty() && (scan_ || scan_job_) && (it == clips_.end() || replaced)) {
      if (replaced) {
        // Detections of the footage that was replaced: not this clip's (dropped from the session too).
        if (scan_job_) scan_job_->stop();
        LensCalibrationSession::instance().erase(before, work_target_);
        clear_work();
        refresh_frames(); refresh_result(); refresh_inputs();
      } else {
        target_changed(true); // set aside for the session: undoing the removal brings it back
      }
      set_status(QStringLiteral("The calibration clip was removed or replaced in the document: choose the clip and Detect Target again."));
    }
  }
}
void LensCalibrationDialog::reselect() {
  if (!scan_) return;
  roles_ = core::select_calibration_frames(*scan_, uses_);
  map_->set_scan(scan_, roles_);
  map_->set_result(result_);
  refresh_frames(); refresh_result();
  save_work();
}
bool LensCalibrationDialog::set_use(std::size_t i, core::CalibrationFrameUse use) {
  if (fit_job_ || i >= uses_.size()) return false;
  if (use == core::CalibrationFrameUse::include && uses_[i] != use &&
      std::size_t(std::ranges::count(uses_, core::CalibrationFrameUse::include)) >= core::kCalibrationMaxFrames) {
    set_status(QStringLiteral("At most 60 frames can be forced into the calibration: untick or exclude another one first."));
    return false;
  }
  uses_[i] = use;
  reselect();
  return true;
}
void LensCalibrationDialog::refresh_frames() {
  const QSignalBlocker blocker(frames_);
  const int current = frames_->indexOfTopLevelItem(frames_->currentItem());
  const std::size_t count = scan_ ? scan_->detections.size() : 0;
  while (std::size_t(frames_->topLevelItemCount()) > count) delete frames_->takeTopLevelItem(frames_->topLevelItemCount() - 1);
  while (std::size_t(frames_->topLevelItemCount()) < count) new QTreeWidgetItem(frames_);
  const bool current_result = result_current();
  for (std::size_t i = 0; i < count; ++i) {
    auto* item = frames_->topLevelItem(int(i));
    // The frame choices are a fit's inputs: not editable while it runs (review M1).
    item->setFlags(fit_job_ ? item->flags() & ~Qt::ItemIsUserCheckable : item->flags() | Qt::ItemIsUserCheckable);
    const auto& d = scan_->detections[i];
    item->setText(0, QStringLiteral("Frame %1").arg(d.frame));
    const auto role = i < roles_.size() ? roles_[i] : core::CalibrationFrameRole::unused;
    item->setCheckState(1, role == core::CalibrationFrameRole::unused ? Qt::Unchecked : Qt::Checked);
    item->setText(1, role_text(role, i < uses_.size() ? uses_[i] : core::CalibrationFrameUse::automatic));
    QString error;
    if (current_result)
      if (const auto fit = std::ranges::find(result_->frames, d.frame, &core::CalibrationFrameFit::frame); fit != result_->frames.end())
        error = QStringLiteral("%1 px").arg(fit->rms, 0, 'f', 2);
    item->setText(2, error);
  }
  if (current >= 0 && current < frames_->topLevelItemCount()) frames_->setCurrentItem(frames_->topLevelItem(current));
  refresh_inputs();
}
void LensCalibrationDialog::refresh_inputs() {
  const bool available = core::lens_calibrator_available(), fitting = fit_job_ != nullptr;
  // A fit's inputs (frame choices, lens model, locks) and the target stay as they are while it runs (review M1).
  for (QWidget* widget : std::initializer_list<QWidget*>{kind_, columns_, rows_, model_, locks_}) widget->setEnabled(!fitting);
  clip_->setEnabled(!fitting && !clips_.empty());
  detect_->setEnabled(available && !fitting && !stopping_);
  const auto calibrating = std::size_t(std::ranges::count(roles_, core::CalibrationFrameRole::calibrate));
  calibrate_->setEnabled(scan_ && !fitting && !scan_job_ && calibrating >= core::kCalibrationMinFrames);
  automatic_->setEnabled(scan_ && !fitting && std::ranges::any_of(uses_, [](auto use) { return use != core::CalibrationFrameUse::automatic; }));
}
void LensCalibrationDialog::refresh_result() {
  QString text;
  const bool current = result_current();
  if (result_) {
    text = QString::fromUtf8(core::calibration_result_text(*result_).c_str());
    if (!current) text = QStringLiteral("The frames or settings changed since: Calibrate again.\n") + text;
  } else if (scan_) {
    const auto calibrating = std::ranges::count(roles_, core::CalibrationFrameRole::calibrate);
    const auto held = std::ranges::count(roles_, core::CalibrationFrameRole::held_out);
    text = QStringLiteral("%1 calibration frames and %2 held-out frames selected. Calibrate measures the lens.").arg(calibrating).arg(held);
  }
  // A new result text (a calibration, its caveats) grows the dialog to show it whole where the screen has room.
  const bool grown = result_text_->text() != text;
  result_text_->setText(text);
  if (grown && fitted_to_screen_ && isVisible()) fit_to_screen(true);
  const bool usable = current && result_->outcome == core::CalibrationOutcome::calibrated && scan_;
  apply_->setEnabled(usable && !tracker_missing_);
  save_->setEnabled(usable);
  // A disabled Apply keeps its primary role: the shared dialog sheet draws any disabled primary button as disabled.
}
void LensCalibrationDialog::frame_menu(const QPoint& at) {
  auto* item = frames_->itemAt(at);
  if (!item || fit_job_) return;
  const auto i = std::size_t(frames_->indexOfTopLevelItem(item));
  if (i >= uses_.size()) return;
  QMenu menu(this);
  const auto add = [&](const QString& text, core::CalibrationFrameUse use) {
    auto* action = menu.addAction(text);
    action->setCheckable(true); action->setChecked(uses_[i] == use);
    connect(action, &QAction::triggered, this, [this, i, use] { set_use(i, use); });
  };
  add(QStringLiteral("Automatic"), core::CalibrationFrameUse::automatic);
  add(QStringLiteral("Use for Calibration"), core::CalibrationFrameUse::include);
  add(QStringLiteral("Hold Out"), core::CalibrationFrameUse::hold_out);
  add(QStringLiteral("Exclude"), core::CalibrationFrameUse::exclude);
  menu.exec(frames_->viewport()->mapToGlobal(at));
}
bool LensCalibrationDialog::apply() {
  if (!result_current() || tracker_missing_ || !scan_ || result_->outcome != core::CalibrationOutcome::calibrated) return false;
  const auto* intent = editor_.session.document().motion_tracking.find(tracker_);
  if (!intent) { tracker_missing_ = true; refresh_result(); return false; }
  const double width = intent->source.width, height = intent->source.height;
  const auto applied = editor_.tracking.apply_measured_lens(tracker_, result_->lens, scan_->width, scan_->height, "Apply Lens Calibration");
  if (!applied.ok) { set_status(QString::fromUtf8(applied.message.c_str())); return false; }
  QString text = QStringLiteral("Applied: the footage's Known lens is the calibrated lens (one undo step). Solve the camera again to use it.");
  if (width != scan_->width || height != scan_->height) {
    // Rescaled: say so, and what it assumes (review m6).
    text = QStringLiteral("Applied, scaled from %1 × %2 to %3 × %4 (× %5, one undo step). This assumes the footage is a uniform resize of "
                          "the calibration clip's frame (the same sensor area, no crop); if the camera crops in the footage's mode, film the "
                          "target in that mode. Solve the camera again to use it.")
               .arg(scan_->width).arg(scan_->height).arg(width, 0, 'f', 0).arg(height, 0, 'f', 0)
               .arg(std::sqrt(width * height / (double(scan_->width) * scan_->height)), 0, 'g', 4);
  }
  editor_.tracking.status("Lens calibration applied to the footage (Known lens); Solve again to use it");
  set_status(text);
  if (changed_) changed_();
  return true;
}

LensCalibrationDialog* open_lens_calibration(QWidget* parent, core::EditorServices& editor, core::Uuid tracker, std::function<void()> changed) {
  const auto key = QString::fromStdString(tracker.text());
  for (auto* child : parent->findChildren<QDialog*>(QStringLiteral("tracking.calibration"), Qt::FindDirectChildrenOnly))
    if (auto* existing = dynamic_cast<LensCalibrationDialog*>(child); existing && existing->property("tracker").toString() == key) {
      existing->show(); existing->raise(); existing->activateWindow();
      return existing;
    }
  auto* dialog = new LensCalibrationDialog(parent, editor, tracker, std::move(changed));
  dialog->setProperty("tracker", key);
  dialog->show();
  return dialog;
}
} // namespace vecto::ui::windows
