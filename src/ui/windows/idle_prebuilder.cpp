#include "idle_prebuilder.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <cstdio>
#include <typeinfo>

namespace vecto::ui::windows {
namespace {
// Recent input postpones prebuilding: a unit never runs inside a gesture or burst of typing.
constexpr qint64 kQuietMilliseconds = 500;
}  // namespace

IdlePrebuilder& IdlePrebuilder::shared() {
  static QPointer<IdlePrebuilder> prebuilder;
  if (!prebuilder) prebuilder = new IdlePrebuilder;
  return *prebuilder;
}

IdlePrebuilder::IdlePrebuilder() : QObject(QCoreApplication::instance()) {
  since_input_.start();
  // A real timer, not a posted call: a zero-interval QTimer fires at most once
  // per event-loop pass, so input and paints run between units. (A 0 ms
  // singleShot is a posted event, and chained posts run back to back.)
  runner_.setSingleShot(true);
  connect(&runner_, &QTimer::timeout, this, [this] { run_next(); });
  if (auto* application = QCoreApplication::instance()) application->installEventFilter(this);
}

void IdlePrebuilder::enqueue(QObject* owner, std::function<void()> unit) {
  units_.push_back({owner, std::move(unit)});
  schedule();
}

void IdlePrebuilder::start() {
  started_ = true;
  schedule();
  // VECTO_IDLE_TRACE also reports every UI-thread stall over two 120 Hz frames,
  // including deferred work that runs outside prebuilder units.
  if (!qEnvironmentVariableIsSet("VECTO_IDLE_TRACE")) return;
  auto* monitor = new QTimer(this);
  QElapsedTimer since;
  since.start();
  connect(monitor, &QTimer::timeout, this, [since]() mutable {
    if (const auto gap = since.nsecsElapsed() / 1e6; gap > 16.0) std::fprintf(stderr, "stall %.1f ms\n", gap);
    since.restart();
  });
  monitor->start(1);
}

bool IdlePrebuilder::eventFilter(QObject*, QEvent* event) {
  switch (event->type()) {
    case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease: case QEvent::MouseMove:
    case QEvent::KeyPress: case QEvent::KeyRelease: case QEvent::Wheel:
    case QEvent::TabletPress: case QEvent::TabletMove: case QEvent::TabletRelease:
    case QEvent::TouchBegin: case QEvent::TouchUpdate: case QEvent::TouchEnd:
      since_input_.restart();
      break;
    default:
      break;
  }
  return false;
}

void IdlePrebuilder::schedule() {
  if (!started_ || runner_.isActive() || units_.empty()) return;
  const auto quiet = since_input_.elapsed();
  runner_.start(quiet >= kQuietMilliseconds ? 0 : int(kQuietMilliseconds - quiet));
}

void IdlePrebuilder::run_next() {
  if (since_input_.elapsed() < kQuietMilliseconds) return schedule();
  while (!units_.empty()) {
    auto unit = std::move(units_.front());
    units_.pop_front();
    if (!unit.owner) continue;
    // VECTO_IDLE_TRACE prints unit durations and widget counts: each unit should stay well inside one frame.
    static const bool trace = qEnvironmentVariableIsSet("VECTO_IDLE_TRACE");
    const auto widgets_before = trace ? QApplication::allWidgets().size() : 0;
    QElapsedTimer elapsed;
    elapsed.start();
    unit.run();
    // Widgets built under a polished parent post polish requests for the next
    // event-loop pass; run them here so a unit's cost stays inside the unit.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::PolishRequest);
    if (trace) {
      const QObject* owner = unit.owner;
      std::fprintf(stderr, "idle unit %.2f ms, %lld widgets, %zu left (%s)\n", elapsed.nsecsElapsed() / 1e6,
                   static_cast<long long>(QApplication::allWidgets().size() - widgets_before), units_.size(),
                   owner ? typeid(*owner).name() : "deleted");
    }
    break;
  }
  schedule();
}

void StagedBuild::prebuild(QWidget* owner) {
  for (std::size_t stage = 0; stage < stages_.size(); ++stage)
    IdlePrebuilder::shared().enqueue(owner, [this, owner] {
      if (owner->isVisible()) return finish();
      next();
    });
}

void StagedBuild::finish() {
  while (!stages_.empty()) next();
}

void StagedBuild::next() {
  if (stages_.empty()) return;
  auto stage = std::move(stages_.front());
  stages_.pop_front();
  stage();
}

}  // namespace vecto::ui::windows
