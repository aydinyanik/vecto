#include "automation_protocol.hpp"
#include "automation_tracking_json.hpp"
#include "vecto/core/automation_tracking_calibration.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

// API-045 (docs/slices/API-045-tracking-solve.md): `tracking_calibrate` — the Lens Calibration dialog's scan and fit of
// a placed calibration clip as a job, and its Apply as one step when the job finishes calibrated.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
template <std::size_t N>
std::size_t token_of(const QJsonObject& o, const QString& key, const std::array<const char*, N>& names, std::size_t fallback) {
  if (!o.contains(key)) return fallback;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i)
    if (value == names[i]) return i;
  throw Error("invalid_request", "A calibration setting is not a known value");
}
std::uint32_t count_of(const QJsonObject& o, const QString& key, std::uint32_t fallback) {
  if (!o.contains(key)) return fallback;
  const auto v = number(o, key);
  if (v < 0 || v > 1000 || std::floor(v) != v) throw Error("invalid_request", "Target columns and rows are small integers");
  return static_cast<std::uint32_t>(v);
}
bool flag_of(const QJsonObject& o, const QString& key, bool fallback) {
  if (!o.contains(key)) return fallback;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Calibration locks and apply are Booleans");
  return o.value(key).toBool();
}
}  // namespace

QJsonObject submit_tracking_calibration(EditorServices& editor, const QJsonObject& params,
                                        std::shared_ptr<TrackingCalibrationRun>& run) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  TrackingCalibrationRequest request;
  request.tracker = string(params, "tracker").toStdString();
  request.clip = string(params, "clip").toStdString();
  const auto target = params.contains("target") ? object(params, "target") : QJsonObject{};
  request.target.kind = static_cast<CalibrationTargetKind>(
      token_of(target, "kind", std::array{"checkerboard", "circle_grid", "asymmetric_circle_grid"}, 0));
  request.target.columns = count_of(target, "columns", request.target.columns);
  request.target.rows = count_of(target, "rows", request.target.rows);
  if (target.contains("spacing")) request.target.spacing = number(target, "spacing");
  request.model = static_cast<LensModelKind>(
      token_of(params, "model", std::array{"brown-conrady-1", "fisheye-equidistant-1", "fisheye-equisolid-1"}, 0));
  const auto locks = params.contains("locks") ? object(params, "locks") : QJsonObject{};
  request.locks = {flag_of(locks, "principal_point", false), flag_of(locks, "k2", false), flag_of(locks, "k3", false),
                   flag_of(locks, "tangential", false)};
  request.apply = flag_of(params, "apply", true);
  auto native = editor.automation.start_lens_calibration(expected, request);
  if (native.refusal) return with_tracking_refusal(QJsonObject{{"state", state(native.state)}}, *native.refusal, native.refused);
  run = std::move(native.run);
  return {};
}

QJsonObject finish_tracking_calibration(EditorServices& editor, const TrackingCalibrationRun& run,
                                        const TrackingCalibrationSnapshot& snapshot, bool cancelled) {
  QJsonObject result{{"committed", false}, {"message", text(snapshot.error)},
                     {"scan", QJsonObject{{"examined", static_cast<qint64>(snapshot.examined)},
                                          {"found", static_cast<qint64>(snapshot.found)},
                                          {"frames", static_cast<qint64>(snapshot.frames)},
                                          {"width", static_cast<qint64>(snapshot.width)},
                                          {"height", static_cast<qint64>(snapshot.height)}}},
                     {"history", QJsonObject{{"recorded", false}, {"label", QJsonValue()}, {"stack", "document_undo"}}}};
  if (cancelled || snapshot.stopped) {
    result["status"] = "cancelled";
    return result;
  }
  if (const auto& r = snapshot.result) {
    constexpr std::array kOutcomes{"calibrated", "ambiguous", "failed"};
    const auto& l = r->lens;
    result["calibration"] = QJsonObject{
        {"outcome", kOutcomes[std::min<std::size_t>(std::size_t(r->outcome), 2)]}, {"message", text(r->message)},
        {"lens", QJsonObject{{"known", l.known}, {"model", text(lens_model_id(l.model))}, {"focal", l.focal},
                             {"center_x", l.center.x}, {"center_y", l.center.y}, {"k1", l.k1}, {"k2", l.k2},
                             {"k3", l.k3}, {"p1", l.p1}, {"p2", l.p2}, {"aspect", l.aspect}, {"skew", l.skew}}},
        {"rms", r->rms}, {"held_out_rms", r->held_out_rms ? QJsonValue(*r->held_out_rms) : QJsonValue()},
        {"observations", static_cast<qint64>(r->observations)}, {"outliers", static_cast<qint64>(r->outliers)},
        {"reach", r->reach}, {"seconds", r->seconds}};
  }
  if (!snapshot.result || !snapshot.error.empty()) {
    result["status"] = "failed";
    result["code"] = "operation_failed";
    return result;
  }
  result["status"] = "completed";
  if (!run.apply) return result;
  const auto applied = editor.automation.apply_lens_calibration(run, snapshot);
  if (applied.refusal) {
    result["status"] = "failed";
    result["code"] = text(applied.refusal->code);
    result["message"] = text(applied.refusal->message);
    return result;
  }
  result["committed"] = applied.history_recorded;
  result["history"] = QJsonObject{{"recorded", applied.history_recorded},
      {"label", applied.history_recorded ? QJsonValue(text(applied.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
