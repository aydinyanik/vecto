#include "automation_lifecycle_smoke.hpp"
#include "automation_context_smoke.hpp"
#include "automation_controls_smoke.hpp"
#include "automation_performance_smoke.hpp"
#include "desktop_window.hpp"
#include "../desktop/automation_protocol.hpp"
#include "vecto/core/document_codec.hpp"

#include <QtCore/QCryptographicHash>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtWidgets/QTabBar>
#include <memory>
#include <optional>
#include <stdexcept>

namespace vecto_desktop {
namespace {
struct LifecycleState final {
  QDir directory;
  QElapsedTimer elapsed;
  std::optional<vecto::core::Document> saved;
  int phase{};
  // Committed API edits (Python/MCP routes) are coordinator progress too. Playback
  // frame changes are not, so a stalled driver during playback still times out.
  std::uint64_t history{};
  AutomationContextSmoke context;
  AutomationPerformanceSmoke performance;
};

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

void record(const QDir& directory, const QString& name, QJsonObject value) {
  QSaveFile file(directory.filePath(name + QStringLiteral(".json")));
  const auto bytes = QJsonDocument(value).toJson(QJsonDocument::Indented);
  require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(),
          "Cannot publish lifecycle evidence");
}

QJsonObject snapshot(VectoWindow& window) {
  const auto intent = vecto::core::DocumentCodec::encode(window.editor().session.document());
  auto result = automation::document(window.editor());
  result["intent_sha256"] = QString::fromLatin1(QCryptographicHash::hash(
      QByteArray::fromStdString(intent), QCryptographicHash::Sha256).toHex());
  result["primitive_count"] = static_cast<int>(window.editor().session.document().primitives().size());
  return result;
}
}  // namespace

void AutomationLifecycleSmoke::start(VectoWindow& window, const QString& directory) {
  auto state = std::make_shared<LifecycleState>();
  state->directory = QDir(directory);
  state->elapsed.start();
  // The window owns the timer; its callbacks and borrowed window reference retire together.
  auto* timer = new QTimer(&window);
  const auto fail = [state, timer](const std::exception& error) {
    timer->stop();
    std::fprintf(stderr, "Automation lifecycle: %s\n", error.what());
    try { record(state->directory, QStringLiteral("failure"), {{"message", QString::fromUtf8(error.what())}}); }
    catch (const std::exception&) {}
    QApplication::exit(1);
  };
  try {
    require(state->directory.exists(), "Lifecycle evidence directory must already exist");
    require(!window.editor_.session.dirty(), "Lifecycle harness must start with a clean document");
    auto ready = snapshot(window);
    ready["pid"] = static_cast<double>(QCoreApplication::applicationPid());
    ready["qt"] = QString::fromLatin1(qVersion());
    ready["platform"] = QGuiApplication::platformName();
    record(state->directory, QStringLiteral("ready"), ready);
  } catch (const std::exception& error) { fail(error); return; }

  QObject::connect(timer, &QTimer::timeout, &window, [state, timer, &window, fail] {
    try {
      if (const auto history = window.editor_.automation.state().history; history != state->history) {
        state->history = history;
        state->elapsed.restart();
      }
      require(state->elapsed.elapsed() < 180000, "Lifecycle coordinator timed out");
      if (state->performance.tick(window, state->directory)) state->elapsed.restart();
      state->context.tick(window, state->directory);
      if (QFileInfo::exists(state->directory.filePath("controls.request"))) {
        require(QFile::rename(state->directory.filePath("controls.request"),
                              state->directory.filePath("controls.running")), "Claim UI control scenario");
        record(state->directory, "controls", AutomationControlsSmoke::run(window, state->directory));
      }
      if (QFileInfo::exists(state->directory.filePath("material-tags.request"))) {
        require(QFile::rename(state->directory.filePath("material-tags.request"),
                              state->directory.filePath("material-tags.running")), "Claim Material tag UI scenario");
        record(state->directory, "material-tags", AutomationControlsSmoke::material_tags(window, state->directory));
      }
      if (QFileInfo::exists(state->directory.filePath("material-artwork.request"))) {
        require(QFile::rename(state->directory.filePath("material-artwork.request"),state->directory.filePath("material-artwork.running")),"Claim live artwork evidence");
        record(state->directory,"material-artwork",AutomationControlsSmoke::material_artwork(window,state->directory));
      }
      const auto requested = [&](const QString& name) {
        return QFileInfo::exists(state->directory.filePath(name + QStringLiteral(".request")));
      };
      const auto file = state->directory.filePath(QStringLiteral("animated-rectangle.vecto"));
      if (requested(QStringLiteral("exit"))) {
        require(!window.editor_.session.dirty(), "Lifecycle shutdown must not discard unsaved edits");
        timer->stop();
        record(state->directory, QStringLiteral("closing"), snapshot(window));
        window.close();
      } else if (state->phase == 0 && requested(QStringLiteral("save-new"))) {
        state->saved = window.editor_.session.document();
        const auto original = snapshot(window);
        // Supply only the destination; use the production desktop Save and New handlers.
        window.document_path_ = file;
        require(window.save_document(false), "Desktop Save failed");
        require(!window.editor_.session.dirty(), "Desktop Save did not mark the document clean");
        require(window.editor_.session.document() == *state->saved, "Saving changed authored intent");
        record(state->directory, QStringLiteral("saved"), original);
        window.request_new();
        require(window.editor_.session.document().id() != state->saved->id(), "Desktop New kept the old identity");
        require(window.editor_.session.document().primitives().empty(), "Desktop New retained source objects");
        record(state->directory, QStringLiteral("replaced"), snapshot(window));
        state->phase = 1;
      } else if (state->phase < 2 && requested(QStringLiteral("reopen"))) {
        require(!window.editor_.session.dirty(), "Desktop Open requires the clean replacement document");
        require(QFileInfo::exists(file), "Saved lifecycle fixture is missing");
        window.open_document(file);
        require(window.header_->project_tabs()->count() == 1,
                "Desktop Open retained the untouched replacement tab");
        require(window.document_path_ == file, "Desktop Open failed");
        require(!window.editor_.session.dirty(), "Desktop Open did not restore a clean document");
        if (state->saved)
          require(window.editor_.session.document() == *state->saved,
                  "Desktop save/reopen changed authored document, keys or color encoding");
        record(state->directory, QStringLiteral("reopened"), snapshot(window));
        state->phase = 2;
      }
    } catch (const std::exception& error) { fail(error); }
  });
  timer->start(10);
}
}  // namespace vecto_desktop
