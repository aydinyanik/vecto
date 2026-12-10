#include "automation_export.hpp"
#include "automation_output.hpp"
#include "automation_protocol.hpp"
#include "../windows/lottie_rasterizer.hpp"
#include "../../application/output_capture.hpp"
#include "../../renderer/output_runner.hpp"
#include "../../renderer/skia_output.hpp"
#include "output_naming.hpp"
#include "vecto/application/game_character_export.hpp"
#include "vecto/application/game_character_corrections.hpp"  // GAME-013
#include "automation_game_preview.hpp"  // GAME-041
#include "vecto/application/game_character_preview.hpp"  // PREVIEW-POLISH: the preview's Skin
#include "vecto/application/image_sequence.hpp"
#include "vecto/application/lottie_export.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/application/output_channels.hpp"
#include "vecto/application/output_video.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/resource_budget.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <thread>

// API-017 delivery: plan (native), capture (editor thread) and the desktop's output pipeline on a dedicated
// output thread with its own OutputRenderer, as the Output window and vecto-cli run it. Untracked batches:
// no audit report beside the files. Nothing is written outside the named path or numbered prefix files.
namespace vecto_desktop::automation {
using namespace vecto;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kWaiting = 3;
constexpr std::array kKinds{"still", "sequence", "video", "lottie", "game_character"};
constexpr std::array kPhases{"preparing", "evaluating", "rendering", "encoding", "publishing", "verifying", "tracing",
                             "fitting"};  // GAME-013: fitting corrections
constexpr unsigned kFittingPhase = 7;      // GAME-013
QString path_text(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
QJsonObject refusal(const core::AutomationState& current, const core::LifecycleRefusal& refused) {
  return {{"state", state(current)}, {"error", QJsonObject{{"code", text(refused.code)}, {"message", text(refused.message)}}}};
}

// GAME-004: the report rows, as the export window shows them and the preflight returns them.
QJsonArray game_character_rows(const application::GameCharacterPlan& plan) {
  QJsonArray rows;
  for (const auto& row : plan.rows) {
    rows.append(QJsonObject{{"id", text(row.id)}, {"object", text(row.source.text())}, {"name", text(row.name)},
        {"feature", text(row.feature)}, {"status", text(application::game_character_status_name(row.status))},
        {"reason", text(row.reason)}, {"excluded", row.excluded},
        // GAME-013: a Corrections row's measured largest drift, null until fitted.
        {"drift", row.drift ? QJsonValue(*row.drift) : QJsonValue(QJsonValue::Null)},
        // GAME-040: where the drift is largest (null Action and frame 0: the rest pose; both null
        // with a drift: a test pose of the corrections fit).
        {"drift_action", row.drift_action.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text(row.drift_action))},
        {"drift_frame", row.drift_frame ? QJsonValue(*row.drift_frame) : QJsonValue(QJsonValue::Null)}});
  }
  return rows;
}
QJsonObject game_character_settings(const core::GameCharacterIntent& settings) {
  return {{"output_name", text(settings.output_name)}, {"atlas_scale", settings.atlas_scale},
          {"padding", static_cast<double>(settings.padding)},
          // GAME-013
          {"deformation", text(core::game_character_deformation_name(settings.deformation))},
          {"tolerance", settings.tolerance},
          // GAME-044
          {"sizes", [&] {
             QJsonArray sizes;
             for (const auto bit : {core::kGameCharacterSizeHalf, core::kGameCharacterSizeOne,
                                    core::kGameCharacterSizeDouble})
               if ((settings.sizes & bit) != 0) sizes.append(core::game_character_size_factor(bit));
             return sizes;
           }()},
          {"page_size", static_cast<double>(settings.page_size)},
          {"alpha", text(core::game_character_alpha_name(settings.alpha))},
          {"shared_atlas", text(settings.shared_atlas)}};
}
// GAME-013: the fitted corrections of the export (the report's result line and each binding).
QJsonObject game_character_corrections(const application::GameCharacterAtlas& atlas) {
  QJsonArray bindings;
  for (const auto& fit : atlas.corrections)
    bindings.append(QJsonObject{{"drift_max", fit.drift_max}, {"drift_p95", fit.drift_p95},
                                {"tolerance", fit.tolerance}, {"reached", fit.reached}, {"problem", text(fit.problem)},
                                {"part", text(fit.part)},
                                {"action", fit.action.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text(fit.action))},
                                {"frame", fit.frame}, {"drivers", static_cast<double>(fit.drivers)},
                                {"samples", static_cast<double>(fit.samples)}, {"bytes", static_cast<double>(fit.bytes)},
                                {"seconds", fit.seconds}, {"rest_order", fit.rest_order}});
  return {{"line", text(application::game_character_corrections_line(atlas))}, {"bindings", bindings}};
}
QJsonObject game_character_summary(const application::GameCharacterPlan& plan) {
  QJsonObject counts;
  for (const auto status : {application::GameCharacterStatus::live, application::GameCharacterStatus::converted,
                            application::GameCharacterStatus::baked, application::GameCharacterStatus::refused,
                            application::GameCharacterStatus::not_in_output})
    counts[text(application::game_character_status_name(status))] = static_cast<double>(plan.count(status));
  return {{"name", text(plan.name)}, {"settings", game_character_settings(plan.settings)},
          {"exportable", plan.exportable()}, {"counts", counts}, {"rows", game_character_rows(plan)},
          {"nodes", static_cast<double>(plan.nodes.size())}, {"cutouts", static_cast<double>(plan.parts.size())},
          {"actions", static_cast<double>(plan.actions.size())},
          // Delivery configuration: the settings are never keyed (owner decision D5).
          {"keyable", false}};
}
// GAME-007: the runtime's pose of the exported binary against Vecto's evaluation (the report's last line).
QJsonObject game_character_conformance(const application::GameCharacterConformance& result) {
  return {{"passed", result.passed}, {"line", text(application::game_character_conformance_line(result))},
          {"largest", result.largest}, {"allowed", result.allowed},
          {"action", result.action.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text(result.action))},
          {"frame", result.frame}, {"element", text(result.element)}, {"quantity", text(result.quantity)},
          {"largest_matrix", result.largest_linear}, {"poses", static_cast<double>(result.poses)},
          {"values", static_cast<double>(result.values)}, {"failures", static_cast<double>(result.failures)},
          {"first_failure", text(result.first_failure)}, {"error", text(result.error)}};
}
}  // namespace

struct ExportJobs::Impl final {
  struct Job final {
    QString id;
    core::AutomationState source;
    core::OutputExportKind kind{};
    std::unique_ptr<application::OutputBatch> batch;
    std::optional<application::OutputSnapshot> lottie;
    std::optional<application::GameCharacterSnapshot> game;  // GAME-004
    application::GameCharacterOutputs game_outputs;          // GAME-007: which character files to write
    bool game_check{};                                       // GAME-007: dry run with the conformance check
  bool game_preview{};                                     // GAME-041: the check also returns the Game Preview drift
    std::optional<GamePreviewBlendRequest> game_blend;       // GAME-042: and the preview's blend
    core::Uuid artboard;
    std::filesystem::path destination;
    std::vector<std::filesystem::path> replace;
    QJsonArray warnings, files;
    std::atomic<unsigned> phase{}, completed{}, total{};
    std::atomic<bool> done{};
    QJsonObject result;
    qint64 finished{-1};
    void release() {
      batch.reset();
      lottie.reset();
      game.reset();
    }
  };
  core::EditorServices& editor;
  QElapsedTimer clock;
  std::map<QString, std::shared_ptr<Job>> jobs;
  std::deque<std::shared_ptr<Job>> waiting;
  std::shared_ptr<Job> active;
  std::jthread worker;
  explicit Impl(core::EditorServices& services) : editor(services) { clock.start(); }
  ~Impl() { if (worker.joinable()) { worker.request_stop(); worker.join(); } }

  // GAME-004: plan, rest-pose atlas, JSON, binary (GAME-007) and the conformance check; existing files
  // are replaced only once all are ready. A check job (dry run with `check`) writes nothing.
  static void run_game_character(Job& job, std::stop_token stop) {
    job.phase = 1; job.total = 2;
    // GAME-013: fitting corrections reports its steps; Cancel stops it and writes nothing.
    job.game->fit_progress = [&job](const application::GameCharacterFitProgress& progress) {  // GAME-040
      job.phase = kFittingPhase;
      job.total = static_cast<unsigned>(std::min<std::size_t>(progress.total, 1000000));
      job.completed = static_cast<unsigned>(std::min<std::size_t>(progress.done, 1000000));
    };
    auto exported = application::export_game_character(std::move(*job.game), stop);
    job.game.reset();
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    const auto summary = game_character_summary(exported.plan);
    if (!exported.files) {
      job.result = {{"status", "failed"}, {"code", "unsupported_content"},
                    {"message", "Refused rows block the export; change or exclude them"}, {"report", summary}};
      return;
    }
    QJsonObject result{{"status", "completed"}, {"report", summary}};
    if (exported.conformance) result["conformance"] = game_character_conformance(*exported.conformance);
    if (!exported.atlas.corrections.empty()) result["corrections"] = game_character_corrections(exported.atlas);  // GAME-013
    if (job.game_preview)  // GAME-041; GAME-042: with the blend
      result["preview"] = game_character_preview_json(exported, stop, job.game_blend ? &*job.game_blend : nullptr);
    job.total = 2;  // GAME-013: back from the fit's steps
    if (!job.game_check) {
      job.phase = 4;
      const auto destinations =
          application::game_character_destinations(exported.plan, job.destination, job.game_outputs);
      // GAME-044: every written file, every atlas page of every Size included.
      for (const auto& file : application::publish_game_character(*exported.files, destinations, job.replace, stop))
        job.files.append(path_text(file));
    }
    job.completed = 2;
    job.result = result;
  }

  static void run(Job& job, std::stop_token stop) {
    if (job.kind == core::OutputExportKind::game_character) return run_game_character(job, stop);
    for (const auto& file : job.replace) {
      std::error_code error;
      std::filesystem::remove(file, error);
      if (error) throw std::runtime_error("Cannot replace the existing destination file");
    }
    if (job.kind == core::OutputExportKind::lottie) {
      application::LottieSnapshot snapshot{std::move(*job.lottie), job.artboard, 0,
          application::LottieAssetDelivery::embedded, ui::windows::lottie_rasterizer(), ui::windows::lottie_appearance_probe()};
      job.lottie.reset();
      job.phase = 1; job.total = 1;
      const auto candidate = application::analyze_lottie(std::move(snapshot), application::LottieQuality::high, stop);
      if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
      if (!candidate.exportable())
        throw Error("unsupported_content", candidate.diagnostic.empty() ? "The artboard cannot be exported as Lottie" : candidate.diagnostic.c_str());
      job.phase = 4;
      application::LottiePublication publication(job.destination, candidate.json, {}, stop);
      publication.commit(stop);
      job.completed = 1;
      job.files.append(path_text(job.destination));
      job.result = {{"status", "completed"}};
      return;
    }
    renderer::OutputRenderer output;
    renderer::OutputRunCallbacks callbacks;
    callbacks.progress = [&job](const renderer::OutputRunProgress& progress) noexcept {
      job.phase = static_cast<unsigned>(progress.phase);
      if (job.kind == core::OutputExportKind::video) {
        // One file: its encoded rows are the only measure of how far the render is.
        const std::uint64_t frames = job.total.load();
        job.completed = progress.rows_total ? static_cast<unsigned>(progress.rows_complete * frames / progress.rows_total) : 0U;
        return;
      }
      job.completed = progress.completed;
      job.total = progress.total;
    };
    renderer::OutputRunOptions options;
    options.collect_preview = false;
    const auto result = renderer::run_output_batch(*job.batch, output, stop, options, callbacks);
    for (const auto& file : job.batch->files) if (file.published) job.files.append(path_text(file.output_path()));
    if (result.state == renderer::OutputRunState::completed) job.result = {{"status", "completed"}};
    else job.result = {{"status", result.state == renderer::OutputRunState::cancelled ? "cancelled" : "failed"},
                       {"message", text(result.diagnostic)}};
  }
  void harvest() {
    if (active && active->done.load(std::memory_order_acquire)) {
      worker.join();
      active->finished = clock.elapsed();
      active->release();
      active.reset();
    }
    std::erase_if(jobs, [&](const auto& entry) {
      return entry.second->finished >= 0 && clock.elapsed() - entry.second->finished >= kRetentionMs;
    });
    start();
  }
  void start() {
    if (active || waiting.empty()) return;
    active = waiting.front(); waiting.pop_front();
    try {
      worker = std::jthread([job = active](std::stop_token stop) {
        try { run(*job, stop); }
        catch (const core::ResourceLimit& error) {
          job->result = {{"status", "failed"}, {"code", "limit_exceeded"}, {"message", QString::fromUtf8(error.what())}};
        } catch (const Error& error) {
          job->result = {{"status", "failed"}, {"code", error.code}, {"message", QString::fromUtf8(error.what())}};
        } catch (const std::exception& error) {
          job->result = {{"status", stop.stop_requested() ? "cancelled" : "failed"}, {"message", QString::fromUtf8(error.what())}};
        }
        job->done.store(true, std::memory_order_release);
      });
    } catch (const std::exception& error) {
      active->result = {{"status", "failed"}, {"message", QString::fromUtf8(error.what())}};
      active->release(); active->finished = clock.elapsed(); active.reset();
    }
  }
  QJsonObject submit_game_character(const QJsonObject& params);
  std::shared_ptr<Job> find(const QString& id) {
    harvest();
    const auto found = jobs.find(id);
    if (found == jobs.end()) throw Error("result_unavailable", "Export job is unknown or its 600-second retention expired");
    return found->second;
  }
};

ExportJobs::ExportJobs(core::EditorServices& editor) : impl_(std::make_unique<Impl>(editor)) {}
ExportJobs::~ExportJobs() = default;
void ExportJobs::tick() { impl_->harvest(); }
bool ExportJobs::owns(const QString& id) { impl_->harvest(); return impl_->jobs.contains(id); }

// GAME-004: export(kind="game_character", character=<defined character's root id>, path=<existing folder>)
// (GAME-045: an object without a Character Definition is refused with invalid_target). The files are named by
// the Game Character's Output Name: <name>.vchar.json, <name>.vchar (GAME-007) and <name>@<scale>x_0.png;
// `json` and `binary` (both true by default) turn the JSON or the binary off. A dry run returns the report
// rows (the preflight) and needs no path; with `check` it runs the export as a job that writes nothing and
// returns the conformance numbers. `exclude` lists row ids left out of the export.
QJsonObject ExportJobs::Impl::submit_game_character(const QJsonObject& params) {
  const auto current = editor.automation.state();
  if (!editor.session.document_open()) return refusal(current, {"document_closed", "No document is open"});
  if (state(object(params, "expected"), current) != current)
    return refusal(current, {"stale_context", "The document, history, selection or editing context changed"});
  if (editor.session.transaction_active() || editor.session.text_edit())
    return refusal(current, {"busy", "Finish the active edit first"});
  const auto root_text = string(params, "character", 64).toStdString();
  if (!core::is_uuid_v7(root_text)) return refusal(current, {"invalid_request", "character is the ID of a character root"});
  const core::Uuid root{root_text};
  std::set<std::string> excluded;
  const auto listed = params.value("exclude").toArray();
  if (listed.size() > 4096) return refusal(current, {"limit_exceeded", "Exclude at most 4096 rows"});
  for (const auto& entry : listed) excluded.insert(entry.toString().toStdString());
  const auto& document = editor.session.document();
  if (auto problem = application::game_character_problem(document, root); !problem.empty())
    return refusal(current, {"invalid_target", problem});
  const auto plan = application::plan_game_character(document, root, excluded);
  QJsonObject receipt{{"kind", "game_character"}, {"character", text(root.text())},
                      {"report", game_character_summary(plan)}, {"state", state(current)}};
  const bool dry_run = params.value("dry_run").toBool();
  const bool check = dry_run && params.value("check").toBool();
  const bool has_path = params.contains("path") && !params.value("path").isNull();
  application::GameCharacterOutputs outputs;
  for (const auto* key : {"json", "binary", "check", "preview", "fit"})  // GAME-041: preview, fit
    if (params.contains(QLatin1String(key)) && !params.value(QLatin1String(key)).isBool())
      return refusal(current, {"invalid_request", "json, binary, check, preview and fit are true or false"});
  // GAME-041: the Game Preview drift comes with a check job.
  if ((params.value("preview").toBool() || params.contains("fit") || params.contains("preview_skin")) && !check)
    return refusal(current, {"invalid_request", "preview and fit need dry_run and check"});
  outputs.json = params.value("json").toBool(true);
  outputs.binary = params.value("binary").toBool(true);
  if (!outputs.json && !outputs.binary)
    return refusal(current, {"invalid_request", "json and binary cannot both be false"});
  std::filesystem::path folder;
  std::vector<std::filesystem::path> destinations, replace;
  if (has_path && !check) {  // a check job writes nothing
    folder = std::filesystem::path(string(params, "path", 4096).toStdU16String());
    std::error_code error;
    if (!folder.is_absolute() || !std::filesystem::is_directory(folder, error))
      return refusal(current, {"invalid_path", "path is an existing folder for the Game Character files"});
    for (auto file : application::game_character_destinations(plan, folder, outputs).files()) {
      bool existing{};
      if (auto refused = core::validate_output_destination(file, params.value("overwrite").toBool(), &existing))
        return refusal(current, *refused);
      if (existing) replace.push_back(file);
      destinations.push_back(std::move(file));
    }
  } else if (!dry_run) {
    return refusal(current, {"invalid_request", "path is required unless dry_run is true"});
  }
  QJsonArray listed_files;
  for (const auto& file : destinations) listed_files.append(path_text(file));
  receipt["destinations"] = listed_files;
  receipt["replaces"] = static_cast<double>(replace.size());
  if (dry_run && (!check || !plan.exportable())) {
    receipt["status"] = "completed";
    receipt["committed"] = false;
    receipt["dry_run"] = true;
    if (check) receipt["conformance"] = QJsonValue(QJsonValue::Null);  // Refused rows: nothing to compare
    if (check && params.value("preview").toBool()) receipt["preview"] = QJsonValue(QJsonValue::Null);  // GAME-041
    return receipt;
  }
  if (!plan.exportable()) {
    auto refused = refusal(current, {"unsupported_content", "Refused rows block the export; change or exclude them"});
    refused["report"] = receipt["report"];
    return refused;
  }
  if (waiting.size() >= kWaiting) throw Error("busy", "Three export jobs are already waiting");
  while (jobs.size() >= core::kOutputExportJobs) {
    const auto oldest = std::ranges::min_element(jobs, {}, [](const auto& entry) {
      return entry.second->finished < 0 ? std::numeric_limits<qint64>::max() : entry.second->finished;
    });
    if (oldest->second->finished < 0) throw Error("busy", "The export job retention is full");
    jobs.erase(oldest);
  }
  auto job = std::make_shared<Job>();
  job->kind = core::OutputExportKind::game_character;
  job->destination = folder;
  job->game_outputs = outputs;
  job->game_check = check;
  if (!check) job->replace = std::move(replace);
  job->source = current;
  try {
    job->game = application::capture_game_character(editor, root);
  } catch (const std::exception& error) {
    return refusal(current, {"unsupported_content", error.what()});
  }
  job->game->excluded = std::move(excluded);
  job->game->fit_corrections = params.value("fit").toBool(true);  // GAME-041
  job->game_preview = params.value("preview").toBool();            // GAME-041
  if (params.contains("preview_skin")) {  // PREVIEW-POLISH: the Game Preview's Skin ("" for None)
    const auto name = params.value("preview_skin").toString().toStdString();
    const auto skin = std::ranges::find(plan.skins.skins, name, &application::GameCharacterSkinPlan::name);
    if (!job->game_preview || !params.value("preview_skin").isString())
      return refusal(current, {"invalid_request", "preview_skin is a Skin name and needs preview true"});
    if (!name.empty() && skin == plan.skins.skins.end())
      return refusal(current, {"invalid_request", "preview_skin names a Skin of the character, or \"\" for None"});
    application::set_game_character_preview_skin(*job->game, name.empty() ? core::Uuid{} : skin->id);
  }
  if (params.contains("preview_blend")) {  // GAME-042: the Game Preview's blend of two Actions
    const auto blend = params.value("preview_blend").toObject();
    const auto named = [&](const char* key) {
      const auto name = blend.value(key).toString().toStdString();
      return std::ranges::any_of(plan.actions, [&](const auto& action) { return action.name == name; });
    };
    const auto mix = blend.value("mix");
    const auto frame = blend.value("frame");
    if (!job->game_preview || !params.value("preview_blend").isObject())
      return refusal(current, {"invalid_request", "preview_blend is an object and needs preview true"});
    if (!named("from") || !named("to") || blend.value("from") == blend.value("to"))
      return refusal(current, {"invalid_request", "preview_blend names two different Actions of the character"});
    if (!(mix.isUndefined() || (mix.isDouble() && mix.toDouble() >= 0 && mix.toDouble() <= 2)))
      return refusal(current, {"invalid_request", "preview_blend.mix is a number of seconds from 0 to 2"});
    if (!(frame.isUndefined() || (frame.isDouble() && frame.toDouble() >= 0 &&
                                  frame.toDouble() == std::floor(frame.toDouble()) && frame.toDouble() < 1e9)))
      return refusal(current, {"invalid_request", "preview_blend.frame is a whole frame from 0"});
    GamePreviewBlendRequest request;
    request.from = blend.value("from").toString().toStdString();
    request.to = blend.value("to").toString().toStdString();
    request.mix = mix.isUndefined() ? 0.2 : mix.toDouble();
    if (!frame.isUndefined()) request.frame = static_cast<std::uint32_t>(frame.toDouble());
    request.snapshot = std::make_shared<application::GameCharacterSnapshot>(*job->game);
    job->game_blend = std::move(request);
  }
  job->game->rasterizer = ui::windows::lottie_rasterizer();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->total = 2;
  jobs.emplace(job->id, job);
  waiting.push_back(job);
  start();
  receipt["status"] = "completed";
  receipt["committed"] = false;
  receipt["job_id"] = job->id;
  receipt["job_status"] = job == active ? "running" : "queued";
  receipt["warnings"] = QJsonArray{};
  if (check) receipt["dry_run"] = true;
  return receipt;
}

QJsonObject ExportJobs::submit(const QJsonObject& params) {
  auto& self = *impl_;
  self.harvest();
  auto& editor = self.editor;
  if (params.value("kind").toString() == "game_character") return self.submit_game_character(params);
  const auto request = export_request(params);
  const bool dry_run = params.value("dry_run").toBool();
  const auto plan = editor.automation.plan_export(state(object(params, "expected"), editor.automation.state()), request);
  if (plan.refusal) return refusal(plan.state, *plan.refusal);
  const auto* board = editor.session.document().find_artboard(plan.artboard);
  const auto& preset = plan.values.output_preset;
  const bool lottie = request.kind == core::OutputExportKind::lottie;
  QJsonObject size;
  if (!lottie) {
    application::OutputSize resolved;
    try {
      auto configured = *board;  // the capture's mapping: bleed and resolution included
      core::set_artboard_render_values(configured, plan.values);
      resolved = application::resolve_output_size(editor.session.document(), configured, preset);
      application::validate_output_preset(preset, core::artboard_background(*board));
      if (preset.format == core::OutputFormat::av1)
        application::validate_av1_output(resolved.width, resolved.height, plan.values.timeline.fps, preset.av1);
    } catch (const std::exception& error) {
      return refusal(plan.state, {"unsupported_content", error.what()});
    }
    if (std::max(resolved.width, resolved.height) > core::kOutputExportMaxEdge)
      return refusal(plan.state, {"limit_exceeded", "Exports are limited to an 8192-pixel long edge"});
    size = {{"width", static_cast<double>(resolved.width)}, {"height", static_cast<double>(resolved.height)}};
  }
  // A Material artboard writes one file per chosen channel (procedural-materials.md 11): the
  // request's `channels`, else the render setting's.
  std::vector<application::OutputChannel> channels;
  if (!lottie) {
    auto chosen = core::find_render_setting(*board, plan.setting)->request;
    if (request.channels) chosen.channels = *request.channels;
    try { channels = application::output_channels(editor.session.document(), plan.artboard, chosen); }
    catch (const std::exception& error) { return refusal(plan.state, {"not_found", error.what()}); }
  } else if (request.channels) {
    return refusal(plan.state, {"invalid_request", "Lottie export takes no channels"});
  }
  const bool several = channels.size() > 1;
  if (channels.empty()) channels.emplace_back();
  const auto channel_destination = [&](const application::OutputChannel& channel) {
    return vecto::ui::desktop::output_channel_destination(plan.destination, channel.name, several,
                                                   request.kind != core::OutputExportKind::sequence);
  };
  // Every destination is checked before anything is captured or written.
  std::vector<std::filesystem::path> destinations, replace;
  const bool sheet = request.kind == core::OutputExportKind::sequence && core::sprite_sheet_output(preset);
  const auto add_destination = [&](std::filesystem::path file) -> std::optional<core::LifecycleRefusal> {
    bool existing{};
    if (auto refused = core::validate_output_destination(file, request.overwrite, &existing)) return refused;
    if (existing) replace.push_back(file);
    destinations.push_back(std::move(file));
    return std::nullopt;
  };
  for (const auto& channel : channels) {
    const auto base = channel_destination(channel);
    if (sheet) {
      // A sprite sheet is one PNG and its JSON frame data, named after the prefix.
      for (const auto* extension : {".png", ".json"}) {
        auto file = base;
        file += extension;
        if (auto refused = add_destination(std::move(file))) return refusal(plan.state, *refused);
      }
    } else if (request.kind == core::OutputExportKind::sequence) {
      for (auto frame = static_cast<std::int64_t>(plan.start); frame <= plan.end; frame += plan.step)
        if (auto refused = add_destination(application::output_frame_filename(base, static_cast<std::int32_t>(frame),
                                                                               preset.format)))
          return refusal(plan.state, *refused);
    } else if (auto refused = add_destination(base)) {
      return refusal(plan.state, *refused);
    }
  }
  try { application::validate_output_destinations(destinations); }
  catch (const std::exception& error) { return refusal(plan.state, {"invalid_path", error.what()}); }
  QJsonArray listed;
  for (const auto& file : destinations) { if (listed.size() == 16) break; listed.append(path_text(file)); }
  QJsonObject receipt{{"kind", kKinds[static_cast<std::size_t>(request.kind)]}, {"artboard", text(plan.artboard.text())},
      {"setting", text(plan.setting.text())}, {"preset", lottie ? QJsonValue() : QJsonValue(preset_json(preset))},
      {"size", lottie ? QJsonValue() : QJsonValue(size)},
      {"frames", QJsonObject{{"start", plan.start}, {"end", plan.end}, {"step", plan.step}}},
      {"destinations", listed}, {"destination_count", static_cast<double>(destinations.size())},
      {"replaces", static_cast<double>(replace.size())}, {"state", state(plan.state)}};
  if (dry_run) {
    receipt["status"] = "completed"; receipt["committed"] = false; receipt["dry_run"] = true;
    return receipt;
  }
  if (self.waiting.size() >= kWaiting) throw Error("busy", "Three export jobs are already waiting");
  // Bounded retention: the oldest finished jobs make room (at most 1 running + 3 waiting are unfinished).
  while (self.jobs.size() >= core::kOutputExportJobs) {
    const auto oldest = std::ranges::min_element(self.jobs, {}, [](const auto& entry) {
      return entry.second->finished < 0 ? std::numeric_limits<qint64>::max() : entry.second->finished; });
    if (oldest->second->finished < 0) throw Error("busy", "The export job retention is full");
    self.jobs.erase(oldest);
  }
  auto job = std::make_shared<Impl::Job>();
  job->kind = request.kind; job->artboard = plan.artboard; job->destination = plan.destination;
  job->replace = std::move(replace); job->source = plan.state;
  if (lottie) {
    try { job->lottie = application::capture_lottie(editor, plan.artboard).output; }
    catch (const std::exception& error) { return refusal(plan.state, {"unsupported_content", error.what()}); }
  } else {
    auto snapshot = application::capture_replay_output(editor, plan.artboard, plan.setting, plan.values);
    application::OutputQueueBudget budget;
    budget.add(snapshot);
    try { application::validate_output_profile(snapshot.preset, application::output_color_profile(snapshot)); }
    catch (const std::exception& error) { return refusal(plan.state, {"unsupported_format", error.what()}); }
    if (const auto warning = application::output_background_warning(snapshot.preset, core::artboard_background(*board),
            snapshot.transparency_background); !warning.empty())
      job->warnings.append(text(warning));
    for (const auto& warning : application::image_sequence_export_warnings(editor.session.document()))
      job->warnings.append(text(warning));
    job->batch = std::make_unique<application::OutputBatch>();
    auto& batch = *job->batch;
    for (const auto& channel : channels) {
      auto captured = snapshot;
      if (!channel.name.empty()) application::set_output_channel(captured, channel);
      const auto base = channel_destination(channel);
      if (request.kind == core::OutputExportKind::still) {
        captured.frame = plan.frame;
        batch.files.push_back({std::move(captured), base, false});
        continue;
      }
      const bool video = request.kind == core::OutputExportKind::video;
      auto part = application::make_output_sequence(std::move(captured), {plan.start, plan.end, plan.step},
          video ? std::filesystem::path(base).replace_extension() : base);
      if (video) part.files.front().destination = base;
      batch.sequence = batch.sequence || part.sequence;
      for (auto& file : part.files) batch.files.push_back(std::move(file));
    }
    batch.tracked = false;  // no vecto-job-*.json audit report beside the caller's files
    for (auto& file : batch.files) file.collision = application::OutputCollision::stop;
  }
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->total = request.kind == core::OutputExportKind::video
      ? static_cast<unsigned>(plan.end - plan.start + 1) * static_cast<unsigned>(channels.size())
      : sheet ? static_cast<unsigned>(channels.size()) : static_cast<unsigned>(destinations.size());
  self.jobs.emplace(job->id, job); self.waiting.push_back(job); self.start();
  // `status` is the submission's own outcome: `job_status` says the export itself has not finished.
  receipt["status"] = "completed"; receipt["committed"] = false; receipt["job_id"] = job->id;
  receipt["job_status"] = job == self.active ? "running" : "queued";
  receipt["warnings"] = job->warnings;
  return receipt;
}

QJsonObject ExportJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result["status"] = job == self.active ? "running" : "queued";
  result["job_id"] = id;
  result["job_kind"] = "export";
  result["kind"] = kKinds[static_cast<std::size_t>(job->kind)];
  result["state"] = state(job->source);
  result["context_changed"] = self.editor.automation.state() != job->source;
  const auto phase = std::min<std::size_t>(job->phase.load(), kPhases.size() - 1);
  result["progress"] = QJsonObject{{"phase", job->finished >= 0 ? "finished" : kPhases[phase]},
      {"completed", static_cast<double>(job->completed.load())}, {"total", static_cast<double>(job->total.load())}};
  if (job->finished >= 0) result["files"] = job->files;
  result["warnings"] = job->warnings;
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

// GAME-004, GAME-045 (D10): the Game Export settings of a defined character, one undo step. `settings`
// holds the fields to change over the current ones; an object without a Character Definition is refused.
QJsonObject game_character_mutation(const QJsonObject& params, core::EditorServices& editor) {
  const auto current = editor.automation.state();
  QJsonObject result{{"state", state(current)}, {"dirty", editor.session.dirty()}};
  const auto refuse = [&](const char* code, const std::string& message) {
    result["error"] = QJsonObject{{"code", code}, {"message", text(message)}};
    result["refused"] = QJsonArray{};
    return result;
  };
  if (!editor.session.document_open()) return refuse("document_closed", "No document is open");
  if (state(object(params, "expected"), current) != current)
    return refuse("stale_context", "The document, history, selection or editing context changed");
  const auto root_text = params.value("root").toString().toStdString();
  if (!core::is_uuid_v7(root_text)) return refuse("invalid_request", "root is the ID of a character root");
  const core::Uuid root{root_text};
  if (!editor.session.document().contains_node(root)) return refuse("not_found", "root does not exist");
  const auto* definition = editor.session.document().characters.find(root);
  if (!definition) return refuse("invalid_target", std::string(core::kGameExportNeedsCharacter));
  std::optional<core::GameCharacterIntent> settings;
  if (params.value("settings").isObject()) {
    const auto fields = params.value("settings").toObject();
    settings = definition->game_export;
    if (fields.contains("output_name")) settings->output_name = string(fields, "output_name", 120).toStdString();
    if (fields.contains("atlas_scale")) settings->atlas_scale = number(fields, "atlas_scale");
    if (fields.contains("padding")) {
      const double padding = number(fields, "padding");
      if (padding < 0 || padding > core::kGameCharacterMaximumPadding || padding != std::floor(padding))
        return refuse("invalid_value", "padding is a whole number of pixels from 0 to 64");
      settings->padding = static_cast<std::uint32_t>(padding);
    }
    // GAME-013: Deformation and Tolerance (not keyable, D5).
    if (fields.contains("deformation") &&
        !core::parse_game_character_deformation(fields.value("deformation").toString().toStdString(),
                                                settings->deformation))
      return refuse("invalid_value", "deformation is live_mesh, corrections or both");
    if (fields.contains("tolerance")) {
      const double tolerance = fields.value("tolerance").toDouble(-1);
      if (!fields.value("tolerance").isDouble() || !(tolerance >= core::kGameCharacterMinimumTolerance) ||
          !(tolerance <= core::kGameCharacterMaximumTolerance))
        return refuse("invalid_value", "tolerance is a distance in px (document pixels) from 0.01 to 10");
      settings->tolerance = tolerance;
    }
    // GAME-044: the atlas options (not keyable, D5).
    if (fields.contains("sizes")) {
      const auto sizes = fields.value("sizes").toArray();
      std::uint8_t bits = 0;
      for (const auto& size : sizes) {
        std::uint8_t bit = 0;
        for (const auto candidate : {core::kGameCharacterSizeHalf, core::kGameCharacterSizeOne,
                                     core::kGameCharacterSizeDouble})
          if (size.isDouble() && size.toDouble() == core::game_character_size_factor(candidate)) bit = candidate;
        if (bit == 0 || (bits & bit) != 0) bits = 0xFF;
        else bits = static_cast<std::uint8_t>(bits | bit);
      }
      if (!fields.value("sizes").isArray() || bits == 0 || bits == 0xFF)
        return refuse("invalid_value", "sizes is a list of 0.5, 1 and 2, each at most once, at least one");
      settings->sizes = bits;
    }
    if (fields.contains("page_size")) {
      const double page_size = fields.value("page_size").toDouble(-1);
      if (!fields.value("page_size").isDouble() || page_size != std::floor(page_size) || page_size < 0 ||
          !core::valid_game_character_page_size(static_cast<std::uint32_t>(page_size)))
        return refuse("invalid_value", "page_size is 1024, 2048, 4096 or 8192 pixels");
      settings->page_size = static_cast<std::uint32_t>(page_size);
    }
    if (fields.contains("alpha") &&
        !core::parse_game_character_alpha(fields.value("alpha").toString().toStdString(), settings->alpha))
      return refuse("invalid_value", "alpha is premultiplied or straight");
    if (fields.contains("shared_atlas")) {
      const auto shared = string(fields, "shared_atlas", 120).trimmed().toStdString();
      if (!core::valid_game_character_output_name(shared))
        return refuse("invalid_value", "shared_atlas is a file name: letters, digits, space, '-', '_' and '.'");
      settings->shared_atlas = shared;
    }
  } else {
    return refuse("invalid_request", "settings is an object of the Game Export fields to change");
  }
  const auto revision = editor.session.history_revision();
  const auto changed = editor.drawing_layers.set_game_export(root, std::move(*settings));
  result["state"] = state(editor.automation.state());
  result["dirty"] = editor.session.dirty();
  if (!changed.ok) return refuse("operation_failed", changed.message);
  const bool recorded = editor.session.history_revision() != revision;
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = "game_character";
  result["history"] = QJsonObject{{"recorded", recorded},
                                  {"label", recorded ? QJsonValue(text(editor.session.undo_label())) : QJsonValue()},
                                  {"stack", "document_undo"}};
  return result;
}

QJsonObject ExportJobs::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job == self.active) self.worker.request_stop();
  else if (job->finished < 0) {
    std::erase(self.waiting, job);
    job->release(); job->finished = self.clock.elapsed(); job->result = {{"status", "cancelled"}};
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
