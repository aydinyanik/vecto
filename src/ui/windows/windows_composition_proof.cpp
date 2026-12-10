#include "vecto/application/composition_proof.hpp"

#include "../../renderer/windows/windows_composition_presenter.hpp"

#include <windows.h>

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTimer>
#include <QtGui/QCloseEvent>
#include <QtGui/QFocusEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPaintEngine>
#include <QtGui/QResizeEvent>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>

namespace {

using vecto::application::CoordinateSpace;
using vecto::application::InputEvent;
using vecto::application::InputKind;
using vecto::application::PhysicalSize;
using vecto::renderer::PresenterMetrics;
using vecto::renderer::windows::WindowsCompositionPresenter;
using vecto::renderer::aggregate_presenter_metrics;

std::uint64_t next_hwnd_epoch() noexcept {
  static std::uint64_t epoch{};
  return ++epoch;
}

class CompositionCanvas final : public QWidget {
 public:
  explicit CompositionCanvas(std::function<void(QString)> report_error, QWidget* parent = nullptr)
      : QWidget(parent), report_error_(std::move(report_error)) {
    setObjectName(QStringLiteral("compositionCanvas"));
    setAccessibleName(QStringLiteral("Vecto immutable Skia proof canvas"));
    setAccessibleDescription(QStringLiteral(
        "Native DirectComposition canvas. Pointer and keyboard input are translated into "
        "framework-free Vecto events."));
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_NativeWindow, true);
    setAttribute(Qt::WA_PaintOnScreen, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setAutoFillBackground(false);
    resize_timer_.setSingleShot(true);
    resize_timer_.setInterval(18);
    connect(&resize_timer_, &QTimer::timeout, this, [this] { commit_pending_extent(); });
  }

  ~CompositionCanvas() override { (void)shutdown(); }

  QPaintEngine* paintEngine() const override { return nullptr; }

  [[nodiscard]] PresenterMetrics shutdown() noexcept {
    if (presenter_epoch_open_) {
      aggregate_presenter_metrics(lifetime_metrics_, presenter_.shutdown());
      presenter_epoch_open_ = false;
    }
    return lifetime_metrics_;
  }

  void simulate_safe_hresult_failure_for_proof() {
    presenter_.simulate_safe_hresult_failure_for_proof();
    report_failure();
  }

 protected:
  bool event(QEvent* event) override {
    if (event->type() == QEvent::WinIdChange && isVisible()) {
      QTimer::singleShot(0, this, [this] { recreate_presenter_for_current_hwnd(); });
    } else if (event->type() == QEvent::DevicePixelRatioChange) {
      schedule_physical_resize();
    }
    return QWidget::event(event);
  }

  void showEvent(QShowEvent* event) override {
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, [this] { recreate_presenter_for_current_hwnd(); });
  }

  void hideEvent(QHideEvent* event) override {
    presenter_.suspend_zero_extent();
    QWidget::hideEvent(event);
  }

  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    schedule_physical_resize();
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    accept_pointer(InputKind::pointer_move, event->position());
  }

  void mousePressEvent(QMouseEvent* event) override {
    setFocus(Qt::MouseFocusReason);
    accept_pointer(InputKind::pointer_press, event->position());
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    accept_pointer(InputKind::pointer_release, event->position());
  }

  void wheelEvent(QWheelEvent* event) override {
    const QPoint delta = event->angleDelta();
    input_.accept({.kind = InputKind::wheel,
                   .space = CoordinateSpace::logical_dip,
                   .x = event->position().x(),
                   .y = event->position().y(),
                   .delta_x = static_cast<double>(delta.x()),
                   .delta_y = static_cast<double>(delta.y()),
                   .modifiers = static_cast<std::uint32_t>(event->modifiers().toInt())});
    event->accept();
  }

  void keyPressEvent(QKeyEvent* event) override {
    accept_key(InputKind::key_press, event);
  }

  void keyReleaseEvent(QKeyEvent* event) override {
    accept_key(InputKind::key_release, event);
  }

  void focusInEvent(QFocusEvent* event) override {
    input_.accept({.kind = InputKind::focus_in});
    QWidget::focusInEvent(event);
  }

  void focusOutEvent(QFocusEvent* event) override {
    input_.accept({.kind = InputKind::focus_out});
    QWidget::focusOutEvent(event);
  }

 private:
  [[nodiscard]] PhysicalSize physical_extent() const noexcept {
    const double ratio = devicePixelRatioF();
    return {static_cast<std::uint32_t>(std::max(0.0, std::round(width() * ratio))),
            static_cast<std::uint32_t>(std::max(0.0, std::round(height() * ratio)))};
  }

  void recreate_presenter_for_current_hwnd() {
    if (terminal_failure_ || !isVisible() || physical_extent().empty()) {
      return;
    }
    (void)shutdown();
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    presenter_epoch_open_ = true;
    if (!presenter_.initialize(hwnd, physical_extent(), next_hwnd_epoch())) {
      report_failure();
    }
  }

  void schedule_physical_resize() {
    if (terminal_failure_) {
      return;
    }
    pending_extent_ = physical_extent();
    if (pending_extent_.empty() || !isVisible()) {
      resize_timer_.stop();
      presenter_.suspend_zero_extent();
      return;
    }
    if (presenter_.healthy() && !presenter_.preview_resize(pending_extent_)) {
      report_failure();
      return;
    }
    resize_timer_.start();
  }

  void commit_pending_extent() {
    if (terminal_failure_) {
      return;
    }
    if (!isVisible() || pending_extent_.empty()) {
      presenter_.suspend_zero_extent();
      return;
    }
    if (!presenter_.healthy()) {
      recreate_presenter_for_current_hwnd();
      return;
    }
    if (!presenter_.commit_resize(pending_extent_)) {
      report_failure();
    }
  }

  void report_failure() {
    terminal_failure_ = true;
    resize_timer_.stop();
    const QString detail = QString::fromStdString(presenter_.last_error());
    report_error_(detail.isEmpty() ? QStringLiteral("Unknown GPU composition failure") : detail);
  }

  void accept_pointer(InputKind kind, QPointF position) {
    input_.accept({.kind = kind,
                   .space = CoordinateSpace::logical_dip,
                   .x = position.x(),
                   .y = position.y()});
  }

  void accept_key(InputKind kind, QKeyEvent* event) {
    input_.accept({.kind = kind,
                   .space = CoordinateSpace::logical_dip,
                   .key = static_cast<std::uint32_t>(event->key()),
                   .modifiers = static_cast<std::uint32_t>(event->modifiers().toInt())});
    event->accept();
  }

  WindowsCompositionPresenter presenter_;
  vecto::application::ProofInputModel input_;
  QTimer resize_timer_;
  PhysicalSize pending_extent_{};
  std::function<void(QString)> report_error_;
  bool terminal_failure_{};
  bool presenter_epoch_open_{};
  PresenterMetrics lifetime_metrics_{};
};

class ProofWindow final : public QWidget {
 public:
  ProofWindow(QString metrics_path, int auto_recreate_count, int safe_failure_after_ms)
      : metrics_path_(std::move(metrics_path)) {
    setWindowTitle(QStringLiteral("Vecto — Windows native composition proof"));
    setAccessibleName(QStringLiteral("Vecto Windows native composition proof window"));
    resize(1180, 820);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    canvas_ = create_canvas();
    layout->addWidget(canvas_, 1);

    auto* controls = new QWidget(this);
    controls->setObjectName(QStringLiteral("proofControls"));
    controls->setStyleSheet(QStringLiteral("#proofControls { background: #20242b; color: white; }"));
    auto* control_layout = new QVBoxLayout(controls);
    recreate_ = new QPushButton(QStringLiteral("Recreate native canvas"), controls);
    recreate_->setAccessibleName(QStringLiteral("Recreate Vecto native composition canvas"));
    recreate_->setAccessibleDescription(QStringLiteral(
        "Destroys and recreates the native canvas HWND to verify epoch-safe presenter teardown."));
    status_ = new QLabel(QStringLiteral("GPU composition proof running"), controls);
    status_->setAccessibleName(QStringLiteral("Vecto renderer status"));
    status_->setAccessibleDescription(QStringLiteral("Current native composition renderer health"));
    status_->setTextInteractionFlags(Qt::TextSelectableByKeyboard);
    control_layout->addWidget(recreate_);
    control_layout->addWidget(status_);
    layout->addWidget(controls, 0);
    connect(recreate_, &QPushButton::clicked, this, [this] { recreate_canvas(); });
    if (auto_recreate_count > 0) {
      schedule_recreation(auto_recreate_count);
    }
    if (safe_failure_after_ms > 0) {
      QTimer::singleShot(safe_failure_after_ms, this,
                         [this] { canvas_->simulate_safe_hresult_failure_for_proof(); });
    }
  }

  ~ProofWindow() override { write_metrics(); }

 protected:
  void closeEvent(QCloseEvent* event) override {
    write_metrics();
    QWidget::closeEvent(event);
  }

 private:
  CompositionCanvas* create_canvas() {
    return new CompositionCanvas(
        [this](const QString& error) {
          status_->setText(QStringLiteral("GPU rendering stopped safely: %1").arg(error));
          status_->setAccessibleDescription(QStringLiteral(
              "The native GPU renderer stopped after a detected failure. Qt remains responsive. %1")
                                                .arg(error));
          status_->setFocus(Qt::OtherFocusReason);
        },
        this);
  }

  void recreate_canvas() {
    auto* layout = qobject_cast<QVBoxLayout*>(this->layout());
    const int canvas_index = layout->indexOf(canvas_);
    layout->removeWidget(canvas_);
    aggregate_presenter_metrics(lifetime_metrics_, canvas_->shutdown());
    if (WindowsCompositionPresenter::process_gpu_terminal()) {
      layout->insertWidget(canvas_index, canvas_, 1);
      recreate_->setEnabled(false);
      status_->setText(QStringLiteral(
          "GPU safety is terminal for this process; native-canvas recreation is refused"));
      return;
    }
    delete canvas_;
    canvas_ = create_canvas();
    layout->insertWidget(canvas_index, canvas_, 1);
    status_->setText(QStringLiteral("Native canvas recreated; new HWND epoch active"));
    canvas_->setFocus(Qt::OtherFocusReason);
  }

  void schedule_recreation(int remaining) {
    if (remaining <= 0) {
      return;
    }
    QTimer::singleShot(220, this, [this, remaining] {
      recreate_canvas();
      if (!WindowsCompositionPresenter::process_gpu_terminal()) {
        schedule_recreation(remaining - 1);
      }
    });
  }

  void write_metrics() {
    if (metrics_written_ || metrics_path_.isEmpty() || !canvas_) {
      return;
    }
    metrics_written_ = true;
    aggregate_presenter_metrics(lifetime_metrics_, canvas_->shutdown());
    const PresenterMetrics& metrics = lifetime_metrics_;
    QJsonObject object{{QStringLiteral("schema"), 1},
                       {QStringLiteral("adapter_luid"), QString::number(metrics.adapter_luid)},
                       {QStringLiteral("device_luid"), QString::number(metrics.device_luid)},
                       {QStringLiteral("same_adapter"), metrics.same_adapter},
                       {QStringLiteral("hwnd_epoch"), QString::number(metrics.hwnd_epoch)},
                       {QStringLiteral("generation"), QString::number(metrics.generation)},
                        {QStringLiteral("frames_presented"), QString::number(metrics.frames_presented)},
                        {QStringLiteral("resize_commits"), QString::number(metrics.resize_commits)},
                        {QStringLiteral("gpu_submissions"), QString::number(metrics.gpu_submissions)},
                        {QStringLiteral("fence_signals"), QString::number(metrics.fence_signals)},
                        {QStringLiteral("present_attempts"), QString::number(metrics.present_attempts)},
                        {QStringLiteral("content_set_attempts"), QString::number(metrics.content_set_attempts)},
                        {QStringLiteral("composition_commit_attempts"), QString::number(metrics.composition_commit_attempts)},
                        {QStringLiteral("generation_quarantines"), QString::number(metrics.generation_quarantines)},
                         {QStringLiteral("process_lifetime_quarantines"), QString::number(metrics.process_lifetime_quarantines)},
                         {QStringLiteral("shutdown_detach_attempts"), QString::number(metrics.shutdown_detach_attempts)},
                         {QStringLiteral("shutdown_detach_failures"), QString::number(metrics.shutdown_detach_failures)},
                         {QStringLiteral("shutdown_commit_attempts"), QString::number(metrics.shutdown_commit_attempts)},
                         {QStringLiteral("shutdown_commit_failures"), QString::number(metrics.shutdown_commit_failures)},
                        {QStringLiteral("adapters_enumerated"), QString::number(metrics.adapters_enumerated)},
                        {QStringLiteral("software_adapters_rejected"), QString::number(metrics.software_adapters_rejected)},
                        {QStringLiteral("outputs_examined"), QString::number(metrics.outputs_examined)},
                        {QStringLiteral("hwnd_epochs"), QString::number(metrics.hwnd_epochs)},
                        {QStringLiteral("active_generations"), static_cast<int>(metrics.active_generations)},
                        {QStringLiteral("staging_generations"), static_cast<int>(metrics.staging_generations)},
                        {QStringLiteral("retiring_generations"), static_cast<int>(metrics.retiring_generations)},
                        {QStringLiteral("peak_active_generations"), static_cast<int>(metrics.peak_active_generations)},
                        {QStringLiteral("peak_staging_generations"), static_cast<int>(metrics.peak_staging_generations)},
                        {QStringLiteral("peak_retiring_generations"), static_cast<int>(metrics.peak_retiring_generations)},
                        {QStringLiteral("peak_total_generations"), static_cast<int>(metrics.peak_total_generations)},
                        {QStringLiteral("swap_chain_buffer_count"), static_cast<int>(metrics.swap_chain_buffer_count)},
                         {QStringLiteral("rendering_stopped"), metrics.rendering_stopped},
                         {QStringLiteral("process_gpu_terminal"), metrics.process_gpu_terminal}};
    QFile file(metrics_path_);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    }
  }

  CompositionCanvas* canvas_{};
  QLabel* status_{};
  QPushButton* recreate_{};
  QString metrics_path_;
  bool metrics_written_{};
  PresenterMetrics lifetime_metrics_{};
};

}  // namespace

int main(int argc, char** argv) {
  QApplication application(argc, argv);
  application.setApplicationName(QStringLiteral("Vecto"));
  application.setApplicationDisplayName(QStringLiteral("Vecto"));
  application.setOrganizationName(QStringLiteral("Vecto"));
  QString metrics_path;
  int auto_recreate_count = 0;
  int safe_failure_after_ms = 0;
  const QStringList arguments = application.arguments();
  for (const QString& argument : arguments) {
    constexpr auto prefix = "--metrics-json=";
    if (argument.startsWith(QLatin1StringView(prefix))) {
      metrics_path = argument.mid(static_cast<int>(std::char_traits<char>::length(prefix)));
    } else if (argument.startsWith(QLatin1StringView("--auto-recreate-count="))) {
      auto_recreate_count = argument.mid(22).toInt();
    } else if (argument.startsWith(QLatin1StringView("--safe-failure-after-ms="))) {
      safe_failure_after_ms = argument.mid(24).toInt();
    }
  }
  ProofWindow window(metrics_path, auto_recreate_count, safe_failure_after_ms);
  window.show();
  return application.exec();
}
