#include "recording_panel.hpp"
#include "window_header.hpp"
#include "file_browser_dialog.hpp"
#include "recording_area_border.hpp"
#include "ui_theme.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "../linux/portal_screen_cast.hpp"
#include "../linux/portal_shortcut.hpp"
#include "../linux/recording_click_filter.hpp"
#include "../linux/recording_kwin_window.hpp"
#include "../numeric_field.hpp"
#include "../../application/recording_pipewire.hpp"
#include <QtCore/QJsonObject>
#include <QtWidgets/QSystemTrayIcon>
#include "vecto/application/recording.hpp"
#include "vecto/color/processor.hpp"
#include <QtCore/QTemporaryDir>
#include <QtCore/QDir>
#include <QtCore/QTimer>
#include <QtCore/QSignalBlocker>
#include <QtGui/QCloseEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include "product_dialog.hpp"
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSlider>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QVBoxLayout>
#include <chrono>
#include <algorithm>
#include <mutex>
#include <thread>
#include <future>

namespace vecto::ui::windows {
namespace {
using namespace application;
std::filesystem::path path_of(const QString& value) { return std::filesystem::path(value.toStdU16String()); }
QString qpath(const std::filesystem::path& value) {
  const auto text = value.u8string(); return QString::fromUtf8(reinterpret_cast<const char*>(text.data()), text.size());
}
class RecordingPanel final : public QWidget {
 public:
  RecordingPanel(QWidget* parent, std::function<void(const QString&)> import)
      : QWidget(parent, Qt::Tool | Qt::WindowStaysOnTopHint), import_(std::move(import)) {
    setObjectName("screenRecorder"); setWindowTitle("Vecto Recorder"); setAttribute(Qt::WA_DeleteOnClose);
    setPalette(product_palette()); setStyleSheet(product_theme());
    auto* layout = new QVBoxLayout(this);
    install_title_bar(*this, {}, true);
    auto* row = new QHBoxLayout; layout->addLayout(row);
    settings_ = new QGroupBox("Recording area"); auto* form = new QFormLayout(settings_); row->addWidget(settings_);
    sources_ = new QComboBox; sources_->setAccessibleName("Recording source — including Vecto");
    sources_->setMinimumContentsLength(28); sources_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    form->addRow("Source", sources_);
    auto* dimensions = new QHBoxLayout;
    for (auto*& field : area_) {
      field = new ui::ScrubbableDoubleSpinBox;
      field->setDecimals(0);
      field->setRange(0, 32768);
      dimensions->addWidget(field);
    }
    area_[0]->setAccessibleName(wayland_ ? "Region X in logical pixels" : "Region X in physical pixels");
    area_[1]->setAccessibleName(wayland_ ? "Region Y in logical pixels" : "Region Y in physical pixels");
    area_[2]->setAccessibleName("Recording width in pixels"); area_[3]->setAccessibleName("Recording height in pixels");
    area_[2]->setMinimum(1); area_[3]->setMinimum(1); form->addRow("X / Y / W / H", dimensions);
    area_[0]->setMinimum(-32768); area_[1]->setMinimum(-32768);
    area_[2]->setMaximum(4096); area_[3]->setMaximum(2160);
    resolution_ = new QComboBox; resolution_->setObjectName("recordingResolution");
    resolution_->setAccessibleName("Recording resolution in physical pixels");
    resolution_->addItem("Current size", QSize()); resolution_->addItem("Custom", QSize());
    for (const auto size : {QSize(1920,1080), QSize(1280,720), QSize(854,480), QSize(1024,768), QSize(640,480)})
      resolution_->addItem(QString("%1 × %2").arg(size.width()).arg(size.height()), size);
    form->addRow("Resolution", resolution_);
    auto* window_options = new QHBoxLayout;
    title_bar_ = new QCheckBox("Hide application title bar"); title_bar_->setObjectName("hideRecordingTitleBar");
    apply_size_ = new QPushButton("Apply to application"); apply_size_->setObjectName("applyRecordingSize");
    window_options->addWidget(title_bar_); window_options->addWidget(apply_size_); form->addRow(window_options);
    actual_ = new QLabel; actual_->setObjectName("recordingActualArea"); actual_->setWordWrap(true); form->addRow(actual_);
    auto* inputs = new QGroupBox("Recorded inputs"); auto* input_layout = new QVBoxLayout(inputs); row->addWidget(inputs);
    inputs_ = inputs;
    cursor_ = new QCheckBox("Include system cursor in video"); cursor_->setChecked(false); input_layout->addWidget(cursor_);
    auto* note = new QLabel("Raw pointer and button events recorded\nEditable cursor/click artwork after import");
    if (wayland_) note->setText("Editable cursor track with cursor metadata.\n"
        "Button events: clicks inside Vecto only.\n"
        "The desktop portal asks permission for the source and global stop shortcut.");
    note->setWordWrap(true);
    input_layout->addWidget(note);
    fps_ = new QComboBox; fps_->addItems({"15 fps", "30 fps", "60 fps"}); fps_->setCurrentIndex(1);
    fps_->setAccessibleName("Recording frame rate"); input_layout->addWidget(fps_);
    record_ = new QPushButton("●  Record"); record_->setObjectName("recordScreen"); record_->setMinimumSize(112, 86);
    row->addWidget(record_);
    status_ = new QLabel("Stop from any application: Ctrl+Shift+F12"); status_->setWordWrap(true); layout->addWidget(status_);
    status_->setObjectName("recordingPipelineStatus");
    review_ = new QWidget; auto* review_layout = new QVBoxLayout(review_); layout->addWidget(review_);
    preview_ = new QLabel; preview_->setAlignment(Qt::AlignCenter); preview_->setMinimumSize(400, 225);
    preview_->setAccessibleName("Raw recording preview"); review_layout->addWidget(preview_);
    seek_ = new QSlider(Qt::Horizontal); seek_->setRange(0, 1000); seek_->setAccessibleName("Review recording time");
    review_layout->addWidget(seek_);
    auto* actions = new QHBoxLayout; review_layout->addLayout(actions);
    save_ = new QPushButton("Save & Import"); discard_ = new QPushButton("Discard"); again_ = new QPushButton("Record Again");
    save_->setObjectName("saveRecording"); discard_->setObjectName("discardRecording"); again_->setObjectName("recordAgain");
    actions->addWidget(save_); actions->addWidget(discard_); actions->addWidget(again_); review_->hide();
    connect(record_, &QPushButton::clicked, this, [this] { if (state_ == State::recording || state_ == State::selecting) stop(); else start(); });
    connect(save_, &QPushButton::clicked, this, [this] { save(); });
    connect(discard_, &QPushButton::clicked, this, [this] { if (discard()) configure(); });
    connect(again_, &QPushButton::clicked, this, [this] { if (discard()) { configure(); start(); } });
    connect(sources_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
      if (index < 0 || std::size_t(index) >= targets_.size()) return;
      select_source();
    });
    connect(resolution_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
      if (updating_ || index == 1 || sources_->currentIndex() < 0) return;
      try {
        const auto geometry = screen()->geometry();
        const auto current = wayland_ ? CaptureArea{geometry.x(), geometry.y(), geometry.width(), geometry.height()} :
            window_ ? window_->area() : targets_.at(sources_->currentIndex()).area;
        const auto size = index == 0 ? QSize(current.width, current.height) : resolution_->itemData(index).toSize();
        updating_ = true; area_[2]->setValue(size.width()); area_[3]->setValue(size.height()); updating_ = false;
        apply_window(); refresh_area();
      } catch (const std::exception& error) { status_->setText(QString::fromUtf8(error.what())); }
    });
    connect(apply_size_, &QPushButton::clicked, this, [this] { apply_window(); });
    connect(title_bar_, &QCheckBox::toggled, this, [this] { if (!updating_) apply_window(); });
    for (auto* field : area_) {
      connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] {
        if (updating_) return;
        const QSignalBlocker block(resolution_); resolution_->setCurrentIndex(1); refresh_area();
      });
      connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (!updating_) apply_window(); });
    }
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); }); timer_.start(25);
    parent->installEventFilter(this);
    bind_attribute_help(sources_, "recorder.source");
    const char* area_help[] = {"recorder.x", "recorder.y", "recorder.width", "recorder.height"};
    for (unsigned i = 0; i < area_.size(); ++i) bind_attribute_help(area_[i], area_help[i]);
    bind_attribute_help(resolution_, "recorder.resolution");
    bind_attribute_help(title_bar_, "recorder.title_bar");
    bind_attribute_help(apply_size_, "recorder.apply_size");
    bind_attribute_help(cursor_, "recorder.cursor");
    bind_attribute_help(fps_, "recorder.fps");
    bind_attribute_help(record_, "recorder.record");
    bind_attribute_help(save_, "recorder.save");
    bind_attribute_help(discard_, "recorder.discard");
    bind_attribute_help(again_, "recorder.again");
    bind_attribute_help(seek_, "recorder.review");
    bind_attribute_help(status_, "recorder.pipeline");
    if (wayland_) {
      targets_ = {{0, "Window — choose in desktop portal", {}, {}},
                  {0, "Monitor — whole display", {}, {}},
                  {0, "Monitor — region (logical pixels)", {}, {}}};
      for (const auto& target : targets_) sources_->addItem(QString::fromStdString(target.name));
      if (KWinRecordingWindow::available()) {
        try { kwin_ = std::make_unique<KWinRecordingWindow>(parent); }
        catch (const std::exception& error) { status_->setText(QString::fromUtf8(error.what())); }
      }
      shortcut_ = std::make_unique<PortalShortcut>([this] { stop(); }, [this](QString message) {
        shortcut_status_ = message;
        status_->setText(message);
        if (pending_start_) {
          pending_start_ = false;
          state_ = State::configuring;
          if (shortcut_->can_start()) {
            start_portal();
          } else {
            configure();
            error_ = message.toStdString();
            show();
          }
          return;
        }
        if (state_ == State::configuring) record_->setEnabled(shortcut_->can_start());
        else if (!shortcut_->can_start()) stop();
      });
      shortcut_status_ = "Waiting for the desktop's global stop shortcut permission.";
      status_->setText(shortcut_status_);
      select_source();
      tray_ = new QSystemTrayIcon(parent->windowIcon(), this);
      tray_->setToolTip(attribute_tooltip("recorder.stop"));
      connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) stop();
      });
      return;
    }
    try {
      hotkey_ = std::make_unique<RecordingHotkey>();
      targets_ = recording_targets(excluded_windows());
      // No process-ID filter: the main Vecto window is an ordinary eligible target.
      for (const auto& target : targets_) sources_->addItem(QString::fromStdString(target.name));
      const auto own = std::ranges::find(targets_, static_cast<std::uint64_t>(parent->winId()), &CaptureTarget::window);
      if (own != targets_.end()) sources_->setCurrentIndex(int(own - targets_.begin()));
    } catch (const std::exception& error) { status_->setText(QString::fromUtf8(error.what())); record_->setEnabled(false); }
  }
  ~RecordingPanel() override {
    worker_.request_stop();
    if (worker_.joinable()) worker_.join();
  }
  QJsonObject command(const QString& action, const QJsonObject& params) {
    if (!wayland_ && action != "status") throw std::runtime_error("Portal recording requires a Wayland session");
    if (action == "start") {
      if (state_ != State::configuring) throw std::runtime_error("Finish or discard the current take first");
      if (!shortcut_ || (!shortcut_->can_start() && !shortcut_->pending()))
        throw std::runtime_error(shortcut_status_.toStdString());
      const auto fps = params.value("fps");
      const auto cursor = params.value("include_cursor");
      if (!fps.isDouble() || (fps.toDouble() != 15 && fps.toDouble() != 30 && fps.toDouble() != 60) || !cursor.isBool())
        throw std::runtime_error("Recording needs fps 15, 30 or 60 and a Boolean include_cursor");
      if ((params.contains("source_type") && !params.value("source_type").isString()) ||
          (params.contains("cursor_mode") && !params.value("cursor_mode").isString()))
        throw std::runtime_error("source_type and cursor_mode must be strings");
      const auto source = params.value("source_type").toString("window");
      if (source != "window" && source != "monitor")
        throw std::runtime_error("source_type must be window or monitor");
      const auto mode = params.value("cursor_mode").toString(cursor.toBool() ? "embedded" : "metadata");
      if ((mode != "metadata" && mode != "embedded") || (mode == "embedded") != cursor.toBool())
        throw std::runtime_error("cursor_mode must match include_cursor: metadata when false, embedded when true");
      const auto region = params.value("region");
      if (!region.isUndefined() && !region.isNull() && (!region.isObject() || source != "monitor"))
        throw std::runtime_error("region requires a monitor and logical x, y, width, height");
      sources_->setCurrentIndex(source == "window" ? 0 : region.isObject() ? 2 : 1);
      if (region.isObject()) {
        const char* keys[] = {"x", "y", "width", "height"};
        for (unsigned i = 0; i < 4; ++i) {
          const auto value = region.toObject().value(keys[i]);
          if (!value.isDouble() || value.toDouble() != value.toInt() ||
              value.toInt() < area_[i]->minimum() || value.toInt() > area_[i]->maximum())
            throw std::runtime_error("region fields must be integral logical pixels within the area limits");
          area_[i]->setValue(value.toInt());
        }
      }
      if (params.contains("window_size")) {
        const auto size = params.value("window_size").toObject();
        const auto w = size.value("width");
        const auto h = size.value("height");
        if (source != "window" || !kwin_ || !w.isDouble() || !h.isDouble() ||
            w.toDouble() != w.toInt() || h.toDouble() != h.toInt() ||
            w.toInt() < 1 || w.toInt() > 4096 || h.toInt() < 1 || h.toInt() > 2160)
          throw std::runtime_error("window_size requires KDE and client pixel width/height within 4096 × 2160");
        area_[2]->setValue(w.toInt());
        area_[3]->setValue(h.toInt());
        resolution_->setCurrentIndex(1);
      }
      if (params.contains("hide_title_bar")) {
        const auto hide = params.value("hide_title_bar");
        if (!hide.isBool() || (hide.toBool() && (source != "window" || !kwin_)))
          throw std::runtime_error("hide_title_bar requires a KDE window source");
        title_bar_->setChecked(hide.toBool());
      }
      fps_->setCurrentIndex(fps.toInt() == 15 ? 0 : fps.toInt() == 30 ? 1 : 2);
      cursor_->setChecked(cursor.toBool());
      if (shortcut_->pending()) {
        // API start can create this panel before the asynchronous shortcut
        // permission completes. Keep the validated fields and a cancellable
        // selection state, then use the same portal start as the Record button.
        pending_start_ = true;
        state_ = State::selecting;
        error_.clear();
        settings_->setEnabled(false);
        inputs_->setEnabled(false);
        record_->setText("Cancel sharing");
        border_.hide();
        hide();
      } else {
        start();
      }
    } else if (action == "stop") {
      if (state_ != State::selecting && state_ != State::recording)
        throw std::runtime_error("There is no active recording to stop");
      stop();
    } else if (action == "discard") {
      if (state_ != State::review) throw std::runtime_error("Stop recording before discarding the take");
      if (!discard()) throw std::runtime_error(status_->text().toStdString());
      configure();
    } else if (action == "save") {
      const auto destination = params.value("path").toString();
      if (!QDir::isAbsolutePath(destination) || !destination.endsWith(".vecto-take"))
        throw std::runtime_error("Save requires an absolute .vecto-take path");
      if (state_ != State::review || !preview_intent_.video_source)
        throw std::runtime_error("There is no finalized video to save");
      save_to(destination);
    } else if (action != "status") {
      throw std::runtime_error("Unknown recording action");
    }
    const char* names[] = {"configuring", "selecting", "recording", "finalizing", "review", "saving"};
    std::lock_guard lock(mutex_);
    return {{"state", names[static_cast<unsigned>(state_)]}, {"backend", wayland_ ? "portal-pipewire" : "x11"},
        {"pointer_samples", !wayland_ || !cursor_->isChecked()},
        {"button_events", true},
        {"button_scope", wayland_ ? "clicks inside Vecto" : "global"},
        {"global_shortcut", !wayland_ || (shortcut_ && shortcut_->bound())},
        {"start_ready", !wayland_ || (shortcut_ && shortcut_->can_start())},
        {"shortcut_status", shortcut_status_},
        {"missed_slots", static_cast<double>(result_.missed_frames)},
        {"width", int(result_.width)}, {"height", int(result_.height)},
        {"frames", static_cast<double>(result_.frames)}, {"seconds", result_.duration_seconds},
        {"pipeline", QJsonObject{{"encoder", QString::fromStdString(result_.encoder)},
            {"frames", QString::fromStdString(result_.frame_transport)},
            {"duplicated_frames", static_cast<double>(result_.duplicated_frames)},
            {"fallback_reason", QString::fromStdString(result_.fallback_reason)},
            {"bitrate", static_cast<double>(result_.bitrate)}}},
        {"recording_error", QString::fromStdString(error_)}};
  }
  void present() {
    // A menu invocation must not reveal an excluded recorder during root capture,
    // including the interval between requesting stop and the last encoded frame.
    if (wayland_ && (state_ == State::selecting || state_ == State::recording)) {
      stop();
      return;
    }
    if (state_ == State::recording || state_ == State::finalizing) return;
    show(); raise();
  }
 protected:
  void showEvent(QShowEvent* event) override {
    QWidget::showEvent(event);
    // Drop stop presses queued while idle so they cannot end the next recording.
    if (!timer_.isActive()) { if (hotkey_) (void)hotkey_->activated(); timer_.start(25); }
  }
  void closeEvent(QCloseEvent* event) override {
    if (busy()) { if (state_ == State::recording || state_ == State::selecting) stop(); event->ignore(); return; }
    if (temporary_ && !confirm_action(this, "Discard recording?", "Discard this unsaved take?", "Discard",
        ProductDialog::ButtonRole::destructive)) { event->ignore(); return; }
    if (temporary_ && !discard()) { event->ignore(); return; }
    if (!restore_window()) { event->ignore(); return; }
    border_.hide();
    event->accept();
  }
  bool eventFilter(QObject* object, QEvent* event) override {
    if (object == parentWidget() && event->type() == QEvent::Close && (busy() || temporary_)) {
      if (state_ == State::recording || state_ == State::selecting) stop(); present();
      status_->setText("Finish or discard the recording before closing Vecto."); event->ignore(); return true;
    }
    return QWidget::eventFilter(object, event);
  }
 private:
  enum class State { configuring, selecting, recording, finalizing, review, saving };
  bool busy() const { return state_ == State::selecting || state_ == State::recording || state_ == State::finalizing || state_ == State::saving; }
  std::vector<std::uint64_t> excluded_windows() {
    return {static_cast<std::uint64_t>(winId()), static_cast<std::uint64_t>(border_.winId())};
  }
  bool restore_window() {
    try {
      if (kwin_) kwin_->restore();
      if (window_) window_->restore();
      window_.reset();
      return true;
    }
    catch (const std::exception& error) { status_->setText(QString::fromUtf8(error.what())); return false; }
  }
  void select_source() {
    if (wayland_) {
      const bool region = sources_->currentIndex() == 2;
      const auto bounds = screen()->geometry();
      updating_ = true;
      const int values[] = {bounds.x(), bounds.y(), bounds.width(), bounds.height()};
      for (unsigned i = 0; i < 4; ++i) {
        area_[i]->setEnabled(region || (i >= 2 && sources_->currentIndex() == 0 && bool(kwin_)));
        area_[i]->setValue(values[i]);
      }
      resolution_->setEnabled(region || (sources_->currentIndex() == 0 && bool(kwin_)));
      title_bar_->setEnabled(sources_->currentIndex() == 0 && bool(kwin_));
      apply_size_->setEnabled(sources_->currentIndex() == 0 && bool(kwin_));
      resolution_->setCurrentIndex(0);
      updating_ = false;
      actual_->setText(region ? "Region uses compositor logical pixels; the portal stream supplies the pixel scale. Border hidden while recording." :
          (kwin_ ? "Choose the window once in the portal. Size and decoration changes apply after matching its authorized stream to KWin." :
          "Window controls require KDE KWin scripting; this compositor has no supported window-management adapter."));
      record_->setEnabled(shortcut_ && shortcut_->can_start());
      refresh_area();
      return;
    }
    if (!restore_window()) { record_->setEnabled(false); return; }
    const auto& selected = targets_.at(sources_->currentIndex());
    try {
      if (selected.window) window_ = std::make_unique<RecordingWindow>(selected.window);
      const auto a = window_ ? window_->area() : selected.area;
      updating_ = true;
      const int values[] = {a.x, a.y, a.width, a.height};
      for (unsigned i = 0; i < 4; ++i) { area_[i]->setValue(values[i]); area_[i]->setEnabled(i >= 2 || !selected.window); }
      resolution_->setCurrentIndex(0); title_bar_->setChecked(false);
      title_bar_->setEnabled(window_ && window_->can_hide_title_bar()); apply_size_->setEnabled(bool(window_));
      title_bar_->setToolTip(title_bar_->isEnabled() ? "Temporarily remove native decorations; restored after recording" :
          "Native title-bar hiding is unavailable for desktop regions and client-drawn title bars");
      updating_ = false; record_->setEnabled(bool(hotkey_)); refresh_area();
    } catch (const std::exception& error) { status_->setText(QString::fromUtf8(error.what())); record_->setEnabled(false); border_.hide(); }
  }
  bool apply_window() {
    if (wayland_) {
      if (kwin_ && sources_->currentIndex() == 0)
        status_->setText("Window settings ready. Record selects and verifies the shared KWin window before applying them.");
      return true;
    }
    if (state_ != State::configuring || !window_) return true;
    try {
      window_->configure(qRound(area_[2]->value()), qRound(area_[3]->value()), title_bar_->isChecked());
      status_->setText("Application size applied · Original window restored after recording · Stop: Ctrl+Shift+F12");
      record_->setEnabled(bool(hotkey_)); refresh_area(); return true;
    } catch (const std::exception& error) {
      status_->setText(QString::fromUtf8(error.what())); record_->setEnabled(false); refresh_area(); return false;
    }
  }
  void refresh_area() {
    if (wayland_) {
      const CaptureArea area{qRound(area_[0]->value()), qRound(area_[1]->value()),
          qRound(area_[2]->value()), qRound(area_[3]->value())};
      border_.sync_logical(QRect(area.x, area.y, area.width, area.height),
          sources_->currentIndex() == 2 && state_ == State::configuring && isVisible());
      return;
    }
    if (sources_->currentIndex() < 0) return;
    try {
      const auto a = window_ ? window_->area() : CaptureArea{qRound(area_[0]->value()), qRound(area_[1]->value()), qRound(area_[2]->value()), qRound(area_[3]->value())};
      if (window_) {
        updating_ = true; area_[0]->setValue(a.x); area_[1]->setValue(a.y); updating_ = false;
      }
      actual_->setText(QString("%1: %2 × %3 physical pixels at %4, %5%6")
          .arg(window_ ? "Actual client" : "Recording area").arg(a.width).arg(a.height).arg(a.x).arg(a.y)
          .arg(window_ ? "\nWindow capture excludes the title bar; follows the selected application." :
              "\nBorder hidden during desktop capture to keep it out of the video."));
      border_.sync(a, screen(), (state_ == State::configuring && isVisible()) || (state_ == State::recording && bool(window_)));
      if (state_ == State::recording && window_) { target_.area = a; place_outside_capture(); }
    } catch (const std::exception& error) {
      border_.hide(); if (state_ == State::recording) stop();
      if (state_ == State::configuring) record_->setEnabled(false);
      status_->setText(QString::fromUtf8(error.what()));
    }
  }
  void configure() {
    state_ = State::configuring; review_->hide(); settings_->setEnabled(true); inputs_->setEnabled(true);
    record_->setText("●  Record"); record_->setEnabled(wayland_ || bool(hotkey_)); adjustSize();
    status_->setText(wayland_ ? shortcut_status_ : "Stop from any application: Ctrl+Shift+F12");
    select_source();
  }
  void start_portal() {
    portal_.reset();
    temporary_ = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/vecto-recording-XXXXXX");
    if (!temporary_->isValid()) {
      temporary_.reset();
      error_ = "Cannot create a temporary recording";
      status_->setText(QString::fromStdString(error_));
      return;
    }
    video_path_ = path_of(temporary_->filePath("video.webm"));
    state_ = State::selecting;
    settings_->setEnabled(false);
    inputs_->setEnabled(false);
    record_->setText("Cancel sharing");
    baked_cursor_ = cursor_->isChecked();
    error_.clear();
    result_ = {};
    preview_intent_ = {};
    seek_->setValue(0);
    border_.hide();
    hide(); // Never offer the recorder itself as a visible portal window.
    const auto fps = std::array<unsigned, 3>{15, 30, 60}.at(fps_->currentIndex());
    const bool configure_window = sources_->currentIndex() == 0 && kwin_ &&
        (resolution_->currentIndex() != 0 || title_bar_->isChecked());
    const int window_width = resolution_->currentIndex() == 0 ? 0 : qRound(area_[2]->value());
    const int window_height = resolution_->currentIndex() == 0 ? 0 : qRound(area_[3]->value());
    const bool hide_title = title_bar_->isChecked();
    portal_ = std::make_unique<PortalScreenCast>(baked_cursor_,
        [this, fps, configure_window, window_width, window_height, hide_title](int fd, std::uint32_t node, std::string serial, PortalCaptureOptions options) {
      options.fps = fps;
      if (sources_->currentIndex() == 2) {
        options.logical_region = CaptureArea{qRound(area_[0]->value()), qRound(area_[1]->value()),
            qRound(area_[2]->value()), qRound(area_[3]->value())};
      }
      {
        options.input = std::make_shared<PortalRecordingInput>();
        click_filter_ = std::make_unique<RecordingClickFilter>(options.input);
      }
      state_ = State::recording;
      record_->setText("■  Stop");
      if (QSystemTrayIcon::isSystemTrayAvailable()) tray_->show();
      worker_ = std::jthread([this, fps, fd, node, options, configure_window, window_width, window_height, hide_title, serial = std::move(serial)](std::stop_token token) {
        try {
          auto capture = open_pipewire_capture(fd, node, serial, token, options);
          if (configure_window) {
            (void)capture->grab();
            const auto name = QString::fromStdString(capture->source_name());
            auto completed = std::make_shared<std::promise<void>>();
            auto completion = completed->get_future();
            const auto before_change = std::chrono::steady_clock::now();
            QMetaObject::invokeMethod(this, [this, completed, name, window_width, window_height, hide_title] {
              try {
                if (state_ != State::recording) throw std::runtime_error("Recording cancelled");
                kwin_->configure(name, window_width, window_height, hide_title);
                completed->set_value();
              } catch (...) { completed->set_exception(std::current_exception()); }
            }, Qt::QueuedConnection);
            while (completion.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready) {
              if (token.stop_requested()) throw std::runtime_error("Recording cancelled");
            }
            completion.get();
            capture->refresh_after(before_change);
          }
          auto result = record_video(*capture, fps, video_path_, token, [this](const auto& progress) {
            std::lock_guard lock(mutex_);
            result_ = progress;
          });
          auto preview = open_recorded_video(video_path_);
          std::lock_guard lock(mutex_);
          result_ = result;
          preview_intent_ = std::move(preview);
        } catch (const std::exception& error) {
          std::lock_guard lock(mutex_);
          error_ = error.what();
        }
        done_ = true;
      });
    }, [this](QString message) {
      // Keep the callback's portal object alive until it returns.
      QTimer::singleShot(0, this, [this, message] {
        portal_.reset();
        if (discard()) configure();
        error_ = message.toStdString();
        status_->setText(message);
        show();
      });
    }, [this] { stop(); }, sources_->currentIndex() == 0 ? 2u : 1u);
  }
  void start() {
    if (wayland_) {
      if (state_ == State::configuring && shortcut_ && shortcut_->can_start()) start_portal();
      return;
    }
    if (state_ != State::configuring || !hotkey_ || sources_->currentIndex() < 0) return;
    if (!apply_window()) return;
    target_ = targets_.at(sources_->currentIndex());
    // The input-transparent border's native bounds enclose the whole target.
    // Only the recorder itself excludes pointer events inside its bounds.
    target_.excluded_windows = {std::uint64_t(winId())};
    target_.area = {qRound(area_[0]->value()), qRound(area_[1]->value()), qRound(area_[2]->value()), qRound(area_[3]->value())};
    temporary_ = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/vecto-recording-XXXXXX");
    if (!temporary_->isValid()) { temporary_.reset(); status_->setText("Cannot create a temporary recording"); return; }
    video_path_ = path_of(temporary_->filePath("video.webm"));
    state_ = State::recording; settings_->setEnabled(false); inputs_->setEnabled(false);
    record_->setText("■  Stop"); error_.clear(); result_ = {}; preview_intent_ = {}; seek_->setValue(0);
    const auto fps = std::array<unsigned, 3>{15, 30, 60}.at(fps_->currentIndex());
    baked_cursor_ = cursor_->isChecked();
    refresh_area();
    place_outside_capture();
    // Let the compositor retire hidden/moved recorder surfaces before sampling.
    QTimer::singleShot(150, this, [this, fps] {
      if (state_ != State::recording) { state_ = State::review; show_review(); return; }
      worker_ = std::jthread([this, fps, target = target_](std::stop_token token) {
        try {
          auto result = record_video(target, baked_cursor_, fps, video_path_, token, [this](const auto& progress) {
            std::lock_guard lock(mutex_); result_ = progress;
          });
          auto preview = open_recorded_video(video_path_);
          std::lock_guard lock(mutex_); result_ = result; preview_intent_ = std::move(preview);
        } catch (const std::exception& error) { std::lock_guard lock(mutex_); error_ = error.what(); }
        done_ = true;
      });
    });
  }
  void place_outside_capture() {
    // X11 root capture has no window-exclusion API. Keep the recorder hidden
    // rather than rely on logical-pixel placement or an unverified shadow extent.
    if (!target_.window) { border_.hide(); hide(); return; }
    adjustSize();
    const auto* screen = this->screen(); const double ratio = screen->devicePixelRatio();
    const auto area = target_.area;
    const QRect capture(qRound(area.x / ratio), qRound(area.y / ratio), qRound(area.width / ratio), qRound(area.height / ratio));
    const auto available = screen->availableGeometry();
    move(capture.right() - width() + 1, capture.bottom() + 32);
    if (!available.contains(frameGeometry())) move(capture.right() - width() + 1, capture.top() - height() - 48);
    if (!available.contains(frameGeometry()) || frameGeometry().adjusted(-24, -24, 24, 24).intersects(capture))
      hide(); // Fullscreen/root capture: no recorder pixels or shadows enter the take.
    else if (!isVisible()) { setAttribute(Qt::WA_ShowWithoutActivating); show(); }
  }
  void stop() {
    if (state_ == State::selecting) {
      pending_start_ = false;
      portal_.reset();
      if (discard()) configure();
      show();
      return;
    }
    if (state_ != State::recording) return;
    state_ = State::finalizing; record_->setEnabled(false); worker_.request_stop();
    status_->setText("Finalizing temporary take…");
  }
  QString pipeline_text() const {
    auto text = QString::fromStdString(result_.frame_transport + " · " + result_.encoder);
    if (result_.bitrate) text += QString(" · %1 Mbit/s").arg(result_.bitrate / 1000000., 0, 'f', 1);
    if (!result_.fallback_reason.empty()) text += "\n" + QString::fromStdString(result_.fallback_reason);
    return text;
  }
  void show_review() {
    border_.hide();
    portal_.reset();
    click_filter_.reset();
    if (tray_) tray_->hide();
    if (!restore_window()) error_ += (error_.empty() ? "" : "\n") + status_->text().toStdString();
    state_ = State::review; record_->setEnabled(false); review_->show();
    save_->setEnabled(bool(preview_intent_.video_source)); seek_->setEnabled(bool(preview_intent_.video_source));
    discard_->setEnabled(true); again_->setEnabled(true);
    status_->setText(error_.empty() ? QString("Review unsaved take · %1 s · %2 frames · %3 missed slots")
        .arg(result_.duration_seconds, 0, 'f', 1).arg(result_.frames).arg(result_.missed_frames) + "\n" + pipeline_text() : QString::fromStdString(error_));
    if (!preview_intent_.video_source) preview_->setText("No finalized video — discard or record again");
    adjustSize(); move(screen()->availableGeometry().center() - rect().center()); show(); raise();
  }
  void poll() {
    // Hidden and idle: no hotkey, worker or preview to service until showEvent resumes.
    if (!busy() && !isVisible()) { timer_.stop(); return; }
    if (hotkey_ && hotkey_->activated()) stop();
    if (++area_poll_ == 8) { area_poll_ = 0; if (state_ == State::configuring || state_ == State::recording) refresh_area(); }
    if (done_.exchange(false)) {
      worker_.join();
      if (state_ == State::saving && !published_.empty()) {
        const auto path = qpath(published_); published_.clear();
        if (discard()) configure(); else show_review();
        import_(path); return;
      }
      show_review();
    }
    if (state_ == State::recording) {
      std::lock_guard lock(mutex_);
      status_->setText(QString("Recording · %1 s · %2 missed slots · ")
          .arg(result_.duration_seconds, 0, 'f', 1).arg(result_.missed_frames) +
          (wayland_ ? shortcut_status_ : QString("Stop: Ctrl+Shift+F12")) + "\n" + pipeline_text());
    }
    if (state_ == State::review && preview_intent_.video_source) {
      const double seconds = preview_intent_.video->duration_seconds * seek_->value() / 1000.;
      const auto pixels = preview_intent_.video_source->frame(seconds, false);
      if (!pixels || pixels == shown_) return;
      shown_ = pixels;
      const auto size = QSize(pixels->width, pixels->height).scaled(640, 360, Qt::KeepAspectRatio);
      std::vector<color::Pixel> rgb(std::size_t(size.width()) * size.height());
      for (int y = 0; y < size.height(); ++y) for (int x = 0; x < size.width(); ++x)
        rgb[std::size_t(y) * size.width() + x] = core::image_pixel(*pixels, std::size_t(y) * pixels->height / size.height() * pixels->width + std::size_t(x) * pixels->width / size.width());
      color::Processor(color::Direction::working_to_srgb).apply(rgb);
      QImage image(size, QImage::Format_RGBA8888);
      for (int y = 0; y < size.height(); ++y) for (int x = 0; x < size.width(); ++x) for (int c = 0; c < 4; ++c)
        image.scanLine(y)[x*4+c] = static_cast<unsigned char>(std::clamp(rgb[std::size_t(y)*size.width()+x][c], 0.f, 1.f) * 255.f);
      preview_->setPixmap(QPixmap::fromImage(image));
    }
  }
  bool discard() {
    preview_intent_ = {}; shown_.reset(); preview_->clear();
    if (temporary_ && !temporary_->remove()) { status_->setText("Cannot remove the temporary take; retry Discard"); return false; }
    temporary_.reset(); return true;
  }
  void save() {
    if (state_ != State::review || !preview_intent_.video_source) return;
    auto path = run_file_browser(this, {.mode = FileBrowserMode::save, .title = QStringLiteral("Save recording take"),
        .filters = QStringLiteral("Vecto recording (*.vecto-take)"), .suggested_name = QStringLiteral("Recording.vecto-take")});
    if (path.isEmpty()) return;
    if (!path.endsWith(".vecto-take", Qt::CaseInsensitive)) path += ".vecto-take";
    save_to(path);
  }
  void save_to(const QString& path) {
    state_ = State::saving; save_->setEnabled(false); discard_->setEnabled(false); again_->setEnabled(false);
    status_->setText("Saving take…"); error_.clear();
    worker_ = std::jthread([this, destination = path_of(path)](std::stop_token token) {
      try { published_ = publish_recording(video_path_, destination, result_, baked_cursor_, token); }
      catch (const std::exception& error) {
        std::lock_guard lock(mutex_);
        error_ = error.what();
      }
      done_ = true;
    });
  }
  const bool wayland_{QGuiApplication::platformName().startsWith("wayland") ||
      qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland"};
  std::unique_ptr<PortalScreenCast> portal_;
  std::unique_ptr<PortalShortcut> shortcut_;
  std::unique_ptr<KWinRecordingWindow> kwin_;
  std::unique_ptr<RecordingClickFilter> click_filter_;
  QString shortcut_status_{"Waiting for global shortcut permission"};
  QSystemTrayIcon* tray_{};
  std::function<void(const QString&)> import_;
  State state_{State::configuring};
  QGroupBox* settings_{};
  QWidget *inputs_{}, *review_{};
  QComboBox *sources_{}, *fps_{}, *resolution_{};
  std::array<ui::ScrubbableDoubleSpinBox*, 4> area_{};
  QCheckBox *cursor_{}, *title_bar_{};
  QPushButton* apply_size_{};
  QLabel* actual_{};
  bool updating_{};
  unsigned area_poll_{};
  RecordingAreaBorder border_;
  std::unique_ptr<RecordingWindow> window_;
  QPushButton *record_{}, *save_{}, *discard_{}, *again_{};
  QLabel *status_{}, *preview_{};
  QSlider* seek_{};
  QTimer timer_;
  std::unique_ptr<RecordingHotkey> hotkey_;
  std::vector<CaptureTarget> targets_;
  CaptureTarget target_;
  std::unique_ptr<QTemporaryDir> temporary_;
  std::filesystem::path video_path_, published_;
  bool baked_cursor_{};
  bool pending_start_{};
  core::ImageIntent preview_intent_;
  std::shared_ptr<const core::ImagePixels> shown_;
  RecordingResult result_;
  std::string error_;
  std::mutex mutex_;
  std::atomic<bool> done_{};
  std::jthread worker_;
};
} // namespace
void install_recording_actions(QMenu* menu, QWidget* owner, std::function<void(const QString&)> import) {
  auto* record = menu->addAction("Record Screen…"); record->setObjectName("RecordScreen");
  QObject::connect(record, &QAction::triggered, owner, [owner, import] {
    if (auto* existing = owner->findChild<QWidget*>("screenRecorder", Qt::FindDirectChildrenOnly)) {
      static_cast<RecordingPanel*>(existing)->present(); return;
    }
    auto* panel = new RecordingPanel(owner, import); panel->show();
  });
  auto* place = menu->addAction("Place Recorded Video…"); place->setObjectName("PlaceRecordedVideo");
  QObject::connect(place, &QAction::triggered, owner, [owner, import] {
    const auto path = run_file_browser(owner, {.mode = FileBrowserMode::open, .title = QStringLiteral("Place recorded video"),
        .filters = QStringLiteral("Recorded video (*.webm)")});
    if (!path.isEmpty()) import(path);
  });
}
QJsonObject recording_command(QWidget* owner, const QString& action, const QJsonObject& params) {
  if (!owner) throw std::runtime_error("No desktop window for recording");
  auto* panel = owner->findChild<QWidget*>("screenRecorder", Qt::FindDirectChildrenOnly);
  if (!panel && action == "status") return {{"state", "idle"}};
  if (!panel && action == "start") {
    for (auto* candidate : owner->findChildren<QAction*>()) {
      if (candidate->objectName() == "RecordScreen") {
        candidate->trigger();
        break;
      }
    }
    panel = owner->findChild<QWidget*>("screenRecorder", Qt::FindDirectChildrenOnly);
  }
  if (!panel) throw std::runtime_error("Open the screen recorder before this operation");
  return static_cast<RecordingPanel*>(panel)->command(action, params);
}
} // namespace vecto::ui::windows
