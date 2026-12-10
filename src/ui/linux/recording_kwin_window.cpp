#include "recording_kwin_window.hpp"
#include "../windows/window_header.hpp"
#include <QtWidgets/QLayout>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonArray>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryFile>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtDBus/QDBusConnectionInterface>
#include <QtDBus/QDBusInterface>
#include <QtDBus/QDBusReply>
#include <stdexcept>
#include <cerrno>
#include <csignal>
#include <limits>

namespace vecto::ui::windows {
namespace {
QString quote(const QString& value) {
  return QString::fromUtf8(QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}
QString object(const QJsonObject& value) {
  return QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact));
}
const QString snapshot = R"JS(
function rect(r) { return {x:r.x, y:r.y, width:r.width, height:r.height}; }
function state(w) {
  return {uuid:String(w.internalId), pid:w.pid, caption:w.caption,
          frame:rect(w.frameGeometry), client:rect(w.clientGeometry),
          noBorder:w.noBorder, fullScreen:w.fullScreen, maximized:w.maximizeMode,
          scale:w.output.scale};
}
function find(id) {
  var windows = workspace.windowList();
  for (var i = 0; i < windows.length; ++i)
    if (String(windows[i].internalId) === id) return windows[i];
  throw new Error("The selected KWin window has closed");
}
function same(a,b) {
  return Math.abs(a.x-b.x)<0.1 && Math.abs(a.y-b.y)<0.1 &&
         Math.abs(a.width-b.width)<0.1 && Math.abs(a.height-b.height)<0.1;
}
)JS";
}

bool KWinRecordingWindow::available() {
  return qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("KDE", Qt::CaseInsensitive);
}
KWinRecordingWindow::KWinRecordingWindow(QWidget* owner) : bus_(QDBusConnection::sessionBus()), owner_(owner) {
  callback_path_ = "/org/vecto/recording/" + QUuid::createUuid().toString(QUuid::Id128);
  if (!bus_.registerObject(callback_path_, this, QDBusConnection::ExportScriptableSlots))
    throw std::runtime_error("Cannot receive KWin recording window responses");
  const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  QDir().mkpath(directory);
  journal_path_ = directory + "/recording-window-restore.json";
  QFile saved(journal_path_);
  if (saved.exists()) {
    if (!saved.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read KWin recording restoration journal");
    journal_ = QJsonDocument::fromJson(saved.readAll()).object();
    saved.close();
    if (journal_.isEmpty()) throw std::runtime_error("Invalid KWin recording restoration journal");
    const auto recorder = journal_.value("recorder_pid").toInteger();
    if (recorder <= 0 || recorder > std::numeric_limits<int>::max() ||
        kill(static_cast<int>(recorder), 0) == 0 || errno != ESRCH)
      throw std::runtime_error("Another recorder owns the KWin window restoration journal");
    restore();
  }
}
KWinRecordingWindow::~KWinRecordingWindow() {
  try { restore(); } catch (...) { /* Durable journal retries at the next recorder open. */ }
  bus_.unregisterObject(callback_path_);
}
void KWinRecordingWindow::Report(const QString& json) {
  if (!calledFromDBus()) return;
  const QDBusReply<QString> owner = bus_.interface()->serviceOwner("org.kde.KWin");
  if (!owner.isValid() || message().service() != owner.value()) return;
  response_ = QJsonDocument::fromJson(json.toUtf8()).object();
  received_ = true;
}
QJsonObject KWinRecordingWindow::run(const QString& body) {
  QTemporaryFile script(QDir::tempPath() + "/vecto-recording-XXXXXX.js");
  if (!script.open()) throw std::runtime_error("Cannot create the KWin recording script");
  const auto report = "callDBus(" + quote(bus_.baseService()) + ',' + quote(callback_path_) +
      ",\"org.vecto.RecordingWindow\",\"Report\",JSON.stringify(result));";
  const auto text = snapshot + "\nvar result; try { result=(function(){\n" + body +
      "\n})(); } catch(e) { result={error:String(e)}; }\n" + report;
  if (script.write(text.toUtf8()) < 0 || !script.flush()) throw std::runtime_error("Cannot write the KWin recording script");
  const auto plugin = "vecto-recording-" + QUuid::createUuid().toString(QUuid::Id128);
  QDBusInterface scripting("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", bus_);
  const QDBusReply<int> loaded = scripting.call("loadScript", script.fileName(), plugin);
  if (!loaded.isValid() || loaded.value() < 0) throw std::runtime_error("KWin refused the recording script");
  QDBusInterface runner("org.kde.KWin", "/Scripting/Script" + QString::number(loaded.value()),
      "org.kde.kwin.Script", bus_);
  received_ = false;
  response_ = {};
  runner.call(QDBus::NoBlock, "run");
  QElapsedTimer elapsed;
  elapsed.start();
  while (!received_ && elapsed.elapsed() < 3000) {
    QEventLoop loop;
    QTimer::singleShot(10, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
  }
  scripting.call("unloadScript", plugin);
  if (!received_) throw std::runtime_error("KWin window script timed out");
  if (response_.contains("error")) throw std::runtime_error(response_.value("error").toString().toStdString());
  return response_;
}
void KWinRecordingWindow::save_journal() {
  QSaveFile file(journal_path_);
  if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(journal_).toJson()) < 0 || !file.commit())
    throw std::runtime_error("Cannot save KWin window restoration journal");
}
void KWinRecordingWindow::configure(const QString& name, int width, int height, bool hide) {
  if (!name.startsWith("kwin-screencast-")) throw std::runtime_error("The shared stream is not a KWin window stream");
  restore();
  // Selection is made only once, in the portal. KWin names the authorized node
  // from desktopFileName. Require uniqueness before touching any window.
  const auto before = run("var matches=[], windows=workspace.windowList(); for(var i=0;i<windows.length;++i) { var w=windows[i]; "
      "if(!w.deleted && w.normalWindow && 'kwin-screencast-'+w.desktopFileName === " + quote(name) + ") matches.push(w); }\n"
      "if(matches.length !== 1) throw new Error('KDE 6.3 exposes only an application identity for the shared window; "
      "window sizing requires exactly one open window of that application');\n"
      "if(!matches[0].resizeable) throw new Error('The selected application refuses resizing');\n"
      "return state(matches[0]);");
  if (!width) width = qRound(before.value("client").toObject().value("width").toDouble() * before.value("scale").toDouble());
  if (!height) height = qRound(before.value("client").toObject().value("height").toDouble() * before.value("scale").toDouble());
  journal_ = {{"before", before}, {"applied", before}, {"configuring", true},
      {"recorder_pid", QCoreApplication::applicationPid()}};
  save_journal();
  const auto id = before.value("uuid").toString();
  target_ = before.value("caption").toString();
  try {
    if (hide && before.value("noBorder").toBool()) {
      if (owner_ && before.value("pid").toInteger() == QCoreApplication::applicationPid()) {
        for (auto* child : owner_->findChildren<QWidget*>(QString{}, Qt::FindDirectChildrenOnly)) {
          if (dynamic_cast<WindowHeader*>(child) && child->isVisible()) {
            own_header_ = child;
            own_pinned_ = child->findChild<QWidget*>("windowTitleLabel") != nullptr;
            if (own_pinned_ && owner_->layout()) {
              own_margins_ = owner_->layout()->contentsMargins();
              auto margins = own_margins_;
              margins.setTop(margins.top() - WindowHeader::title_bar_height);
              owner_->layout()->setContentsMargins(margins);
            }
            child->hide();
            break;
          }
        }
      }
      if (!own_header_) throw std::runtime_error(
          "This window has no compositor decoration; its application-drawn title bar cannot be hidden by KWin");
    }
    const auto desired = run("var w=find(" + quote(id) + ");\n"
        "w.fullScreen=false; w.setMaximize(false,false); w.noBorder=" +
        (hide || before.value("noBorder").toBool() ? "true" : "false") + ";\n"
        "var f=w.frameGeometry, c=w.clientGeometry;\n"
        "var desired={x:f.x,y:f.y,width:" + QString::number(width) + "/w.output.scale+f.width-c.width,"
        "height:" + QString::number(height) + "/w.output.scale+f.height-c.height};\n"
        "return {frame:desired};");
    auto expected = before;
    expected.insert("frame", desired.value("frame"));
    expected.insert("noBorder", hide || before.value("noBorder").toBool());
    journal_.insert("applied", expected);
    save_journal();
    run("var w=find(" + quote(id) + "); w.frameGeometry=" + object(desired.value("frame").toObject()) +
        "; return state(w);");
    QElapsedTimer elapsed;
    elapsed.start();
    QJsonObject actual;
    do {
      actual = run("return state(find(" + quote(id) + "));");
      const auto client = actual.value("client").toObject();
      const auto scale = actual.value("scale").toDouble();
      if (qRound(client.value("width").toDouble() * scale) == width &&
          qRound(client.value("height").toDouble() * scale) == height &&
          (!hide || actual.value("noBorder").toBool())) break;
    } while (elapsed.elapsed() < 2000);
    journal_.insert("applied", actual);
    save_journal();
    const auto client = actual.value("client").toObject();
    const auto scale = actual.value("scale").toDouble();
    if (qRound(client.value("width").toDouble() * scale) != width ||
        qRound(client.value("height").toDouble() * scale) != height ||
        (hide && !actual.value("noBorder").toBool()))
      throw std::runtime_error("The selected window refused the requested client size or decoration change");
    journal_.insert("configuring", false);
    save_journal();
  } catch (...) {
    restore();
    throw;
  }
}
void KWinRecordingWindow::restore() {
  if (own_header_) {
    if (own_pinned_ && owner_ && owner_->layout()) owner_->layout()->setContentsMargins(own_margins_);
    own_header_->show();
    own_header_.clear();
  }
  if (journal_.isEmpty()) return;
  const auto result = run("var j=" + object(journal_) + "; var w;\n"
      "try { w=find(j.before.uuid); } catch(e) { return {closed:true}; }\n"
      "if(w.pid !== j.before.pid) throw new Error('KWin restoration identity changed');\n"
      "if(!j.configuring && !same(w.frameGeometry,j.applied.frame) && !same(w.frameGeometry,j.before.frame)) "
      "throw new Error('KWin window changed independently; retained restoration journal');\n"
      "w.fullScreen=false; w.setMaximize(false,false); w.noBorder=j.before.noBorder;\n"
      "w.frameGeometry=j.before.frame; w.setMaximize(Boolean(j.before.maximized&1),Boolean(j.before.maximized&2));\n"
      "w.fullScreen=j.before.fullScreen; return {restored:true};");
  if (!result.value("restored").toBool() && !result.value("closed").toBool())
    throw std::runtime_error("KWin did not confirm window restoration");
  if (!result.value("closed").toBool()) {
    QElapsedTimer elapsed;
    elapsed.start();
    bool restored{};
    do {
      const auto check = run("var b=" + object(journal_.value("before").toObject()) +
          "; var w=find(b.uuid); return {restored:same(w.frameGeometry,b.frame) && "
          "w.noBorder===b.noBorder && w.fullScreen===b.fullScreen && w.maximizeMode===b.maximized};");
      restored = check.value("restored").toBool();
    } while (!restored && elapsed.elapsed() < 2000);
    if (!restored) throw std::runtime_error("KWin restoration is not complete; retained restoration journal");
  }
  if (!QFile::remove(journal_path_)) throw std::runtime_error("Cannot remove KWin restoration journal");
  journal_ = {};
  target_.clear();
}
}
