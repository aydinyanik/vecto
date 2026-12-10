#pragma once
#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <deque>
#include <functional>

namespace vecto::ui::windows {

// Constructs deferred UI (inspector pages, effect controls, dialogs) on the UI
// thread after the first presented frame, one unit per event-loop turn and only
// while the user is not interacting, so surfaces are ready before first use
// without delaying startup or input. Surfaces still build on demand if opened
// before their unit runs.
class IdlePrebuilder final : public QObject {
 public:
  static IdlePrebuilder& shared();
  // Runs `unit` later unless `owner` is destroyed first.
  void enqueue(QObject* owner, std::function<void()> unit);
  // Begins running queued units; the application calls this at its first frame.
  void start();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  IdlePrebuilder();
  void schedule();
  void run_next();

  struct Unit {
    QPointer<QObject> owner;
    std::function<void()> run;
  };
  std::deque<Unit> units_;
  QElapsedTimer since_input_;
  QTimer runner_;
  bool started_{};
};

// Widget construction split into ordered stages after the constructor. The idle
// prebuilder runs one stage per unit; finish() builds the rest when the surface
// is first needed, and a stage reached while the owner is shown finishes all of
// them, so a partly built surface never appears.
class StagedBuild {
 public:
  void add(std::function<void()> stage) { stages_.push_back(std::move(stage)); }
  // Queues one idle unit per pending stage, owned by `owner`.
  void prebuild(QWidget* owner);
  void finish();
  // Builds the next pending stage, if any.
  void next();
  bool pending() const { return !stages_.empty(); }
  std::size_t size() const { return stages_.size(); }

 private:
  std::deque<std::function<void()>> stages_;
};

}  // namespace vecto::ui::windows
