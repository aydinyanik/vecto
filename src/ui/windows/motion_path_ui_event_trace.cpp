#include "motion_path_ui_event_trace.hpp"

#include "vecto/core/interaction_trace.hpp"

#include <QPointer>

namespace vecto::ui::windows {

MotionPathUiStageScope::MotionPathUiStageScope(const char* name)
  : trace_(MotionPathUiEventTrace::active), name_(name),
      begin_ns_(trace_ ? application::MotionPathJobTrace::now_ns() : 0),
      begin_cpu_ns_(trace_ ? thread_cpu_ns() : -1) {}

MotionPathUiStageScope::~MotionPathUiStageScope() { finish(); }

void MotionPathUiStageScope::next(const char* name) { finish(); name_ = name; }

std::int64_t MotionPathUiStageScope::thread_cpu_ns() {
#ifdef __linux__
  timespec time{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0)
    return static_cast<std::int64_t>(time.tv_sec) * 1000000000 + time.tv_nsec;
#endif
  return -1;
}

void MotionPathUiStageScope::finish() {
  if (!trace_ || MotionPathUiEventTrace::active != trace_) return;
  const auto end_ns = application::MotionPathJobTrace::now_ns();
  const auto end_cpu_ns = thread_cpu_ns();
  const auto cpu_ns = begin_cpu_ns_ >= 0 && end_cpu_ns >= begin_cpu_ns_
      ? end_cpu_ns - begin_cpu_ns_ : -1;
  if (trace_->stages.size() == MotionPathUiEventTrace::capacity) trace_->stage_overflow = true;
  else trace_->stages.push_back({begin_ns_, end_ns, name_, cpu_ns});
  begin_ns_ = end_ns;
  begin_cpu_ns_ = end_cpu_ns;
}

bool MotionPathDiagnosticApplication::notify(QObject* receiver, QEvent* event) {
  auto* trace = MotionPathUiEventTrace::active;
  if (!trace && core::interaction_trace_enabled()) return traced_notify(receiver, event);
  if (!trace) return QApplication::notify(receiver, event);
  const auto begin = application::MotionPathJobTrace::now_ns();
  const int depth = depth_++;
  const int type = event->type();
  const auto* receiver_class = receiver->metaObject()->className();
  auto name = receiver->objectName();
  // Unnamed timers are attributed to their owner.
  if (name.isEmpty() && type == QEvent::Timer && receiver->parent())
    name = QStringLiteral("%1:%2").arg(QString::fromLatin1(receiver->parent()->metaObject()->className()),
        receiver->parent()->objectName());
  const bool result = QApplication::notify(receiver, event);
  --depth_;
  const auto end = application::MotionPathJobTrace::now_ns();
  // The fixture may end its observation inside a dispatched timer.
  if (MotionPathUiEventTrace::active == trace && end - begin >= 100000) {
    if (trace->events.size() == MotionPathUiEventTrace::capacity) trace->overflow = true;
    else trace->events.push_back({begin, end, type, depth, receiver_class, name});
  }
  return result;
}

// Interaction trace: every UI-thread event of 30 ms or more, nested ones with their depth, so a
// freeze names what the thread was doing (timer owner, widget painted, input handled).
bool MotionPathDiagnosticApplication::traced_notify(QObject* receiver, QEvent* event) {
  const double begin = core::interaction_trace_now();
  const int depth = depth_++;
  const int type = event->type();
  const QPointer<QObject> alive(receiver);
  QByteArray receiver_class = receiver->metaObject()->className();
  const QByteArray owner(receiver->parent() ? receiver->parent()->metaObject()->className() : "-");
  const bool result = QApplication::notify(receiver, event);
  --depth_;
  const double elapsed = core::interaction_trace_now() - begin;
  if (elapsed >= 30.0) {
    const QByteArray name = alive && !alive->objectName().isEmpty() ? alive->objectName().toUtf8() : QByteArray("-");
    core::interaction_trace("UI_STALL", "begin=%.2f ms=%.1f event=%d depth=%d receiver=%s parent=%s name=%s", begin,
        elapsed, type, depth, receiver_class.constData(), owner.constData(), name.constData());
  }
  return result;
}

std::unique_ptr<QApplication> motion_path_evidence_application(int& argc, char** argv) {
  for (int i = 1; i < argc; ++i)
    if (std::string_view(argv[i]) == "--motion-path-handle-ui-events" ||
        std::string_view(argv[i]) == "--motion-path-ui-events")
      return std::make_unique<MotionPathDiagnosticApplication>(argc, argv);
  if (core::interaction_trace_enabled()) return std::make_unique<MotionPathDiagnosticApplication>(argc, argv);
  return std::make_unique<QApplication>(argc, argv);
}

}  // namespace vecto::ui::windows
