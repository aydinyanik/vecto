#pragma once

#include "../../application/motion_path_job_trace.hpp"
#include <QtCore/QEvent>
#include <QtWidgets/QApplication>
#include <memory>
#include <string_view>
#include <vector>
#ifdef __linux__
#include <time.h>
#endif

namespace vecto::ui::windows {

// Opt-in fixture attribution only. Keep nested durations separate: a top-level
// UpdateRequest includes child Paint events and must not be added to them.
struct MotionPathUiEventTrace final {
  struct Event {
    std::int64_t begin_ns{}, end_ns{};
    int type{}, depth{};
    const char* receiver_class{};
    QString receiver_name;
  };
  struct Stage {
    std::int64_t begin_ns{}, end_ns{};
    const char* name{};
    std::int64_t thread_cpu_ns{-1};
  };
  static constexpr std::size_t capacity = 8192;
  std::vector<Event> events;
  std::vector<Stage> stages;
  bool overflow{}, stage_overflow{};
  inline static thread_local MotionPathUiEventTrace* active{};
};

// Shares the event clock and opt-in lifetime. Stage boundaries stay in memory;
// JSON conversion happens after the gesture. No clock reads when tracing is off.
// A layer_render span includes the nested paint_curves stages: do not add them.
class MotionPathUiStageScope final {
 public:
  explicit MotionPathUiStageScope(const char* name);
  ~MotionPathUiStageScope();
  MotionPathUiStageScope(const MotionPathUiStageScope&) = delete;
  MotionPathUiStageScope& operator=(const MotionPathUiStageScope&) = delete;
  void next(const char* name);
 private:
  static std::int64_t thread_cpu_ns();
  void finish();
  MotionPathUiEventTrace* trace_{};
  const char* name_{};
  std::int64_t begin_ns_{}, begin_cpu_ns_{-1};
};

class MotionPathDiagnosticApplication final : public QApplication {
 public:
  using QApplication::QApplication;
  bool notify(QObject* receiver, QEvent* event) override;
 private:
  bool traced_notify(QObject* receiver, QEvent* event);
  int depth_{};
};

std::unique_ptr<QApplication> motion_path_evidence_application(int& argc, char** argv);

}  // namespace vecto::ui::windows
