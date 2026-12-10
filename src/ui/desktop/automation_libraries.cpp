#include "automation_libraries.hpp"
#include "automation_custom_interface.hpp"
#include "automation_bones.hpp"
#include "automation_hierarchy.hpp"
#include "automation_protocol.hpp"
#include "vecto/application/asset_library.hpp"
#include "vecto/application/asset_query.hpp"
#include "vecto/application/native_asset.hpp"
#include "vecto/core/automation_bones.hpp"
#include "vecto/core/automation_libraries.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#ifdef VECTO_LINKED_IMAGES
#include "../windows/assets_panel.hpp"
#include "../windows/native_asset_resources.hpp"
#endif
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QStandardPaths>
#include <QtCore/QUuid>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <map>
#include <thread>
#include <unordered_set>

// API-019 asset library (docs/slices/API-019-libraries.md). The Assets panel reads, packages and prepares
// insertions on worker threads, so query/save/place run as small jobs: validation on the editor thread, the
// desktop's own library code on a worker, and document commits on the editor thread only while the automation
// state is still the submitted one. Tags are a synchronous metadata write, as the panel's Organize.
namespace vecto_desktop::automation {
using namespace vecto;
using namespace vecto::core;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8, kPage = 200, kTags = 32;

QString path_text(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
std::string folded(const QString& value) { return value.toCaseFolded().toStdString(); }
std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit, int bytes = 256) {
  if (!o.contains(key) || o.value(key).isNull()) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", (key.toStdString() + " is an array of strings").c_str());
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", ("Too many values in " + key.toStdString()).c_str());
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().trimmed().isEmpty() || item.toString().toUtf8().size() > bytes)
      throw Error("invalid_request", ("Every value in " + key.toStdString() + " is a bounded nonempty string").c_str());
    result.push_back(item.toString().trimmed().toStdString());
  }
  return result;
}
// Setup preset inputs: an array of objects, each read with the same bounded string rules as the other fields.
std::vector<QJsonObject> objects(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.contains(key) || o.value(key).isNull()) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", (key.toStdString() + " is an array of objects").c_str());
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", ("Too many values in " + key.toStdString()).c_str());
  std::vector<QJsonObject> result;
  for (const auto& item : items) {
    if (!item.isObject()) throw Error("invalid_request", ("Every value in " + key.toStdString() + " is an object").c_str());
    result.push_back(item.toObject());
  }
  return result;
}
bool flag(const QJsonObject& o, const QString& key) {
  if (!o.contains(key) || o.value(key).isNull()) return false;
  if (!o.value(key).isBool()) throw Error("invalid_request", (key.toStdString() + " is a boolean").c_str());
  return o.value(key).toBool();
}
QJsonArray json(const std::vector<std::string>& values) {
  QJsonArray result;
  for (const auto& value : values) result.append(text(value));
  return result;
}
QJsonObject failed(const QString& code, const QString& message) {
  return {{"status", "failed"}, {"committed", false}, {"code", code}, {"message", message}};
}
QJsonObject refusal(const AutomationState& current, const LifecycleRefusal& refused,
                    const std::vector<PropertyTargetRefusal>& targets = {}) {
  QJsonObject result{{"state", state(current)},
      {"error", QJsonObject{{"code", text(refused.code)}, {"message", text(refused.message)}}}};
  QJsonArray items;
  for (const auto& item : targets) items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  if (!items.isEmpty()) result["refused"] = items;
  return result;
}
QJsonObject job_result(QJsonObject receipt) {
  if (const auto error = receipt.take("error"); error.isObject()) {
    receipt["status"] = "failed"; receipt["committed"] = false;
    receipt["code"] = error.toObject().value("code"); receipt["message"] = error.toObject().value("message");
  } else {
    receipt["status"] = "completed";
  }
  return receipt;
}
const char* asset_kind(const application::LibraryAsset& asset) {
  if (asset.is_native_selection()) return "native";
  if (asset.is_template()) return "template";
  const auto extension = asset.file.extension();
  return extension == ".svg" || extension == ".svgz" ? "vector" : "image";
}
bool pose(const application::LibraryAsset& asset) {
  return std::ranges::any_of(asset.organization.tags, [](const std::string& tag) {
    return QString::fromStdString(tag).compare(QStringLiteral("pose"), Qt::CaseInsensitive) == 0;
  });
}
std::vector<std::string> all_tags(const application::LibraryAsset& asset) {
  auto tags = asset.organization.tags;
  for (auto& tag : application::accepted_asset_tags(asset.tagging))
    if (std::ranges::find(tags, tag) == tags.end()) tags.push_back(std::move(tag));
  return tags;
}
// Setup preset inputs from the asset's manifest (read on the query worker); other assets have none.
QJsonArray input_json(const application::LibraryAsset& asset) {
  QJsonArray result;
  if (!asset.available || !asset.is_native_selection()) return result;
  try {
    for (const auto& input : application::read_native_asset_info(asset.file.parent_path()).inputs)
      result.append(QJsonObject{{"id", text(input.id.text())}, {"name", text(input.name)},
          {"binding", input.binding == application::SetupInputBinding::referenced ? "referenced" : "owned"},
          {"required", input.required}, {"collection", input.collection}, {"accepted_kinds", json(input.accepted_kinds)},
          {"defaults", static_cast<qint64>(input.defaults.size())}});
  } catch (const std::exception&) {}
  return result;
}
// Interface widgets of a setup preset; placed, each is the custom property `property` of the preset group.
QJsonArray interface_json(const application::LibraryAsset& asset) {
  QJsonArray result;
  if (!asset.available || !asset.is_native_selection()) return result;
  try {
    const auto controls = application::read_native_asset_info(asset.file.parent_path()).controls;
    for (const auto& widget : controls.widgets) {
      const auto group = std::ranges::find(controls.groups, widget.property.group, [](const auto& entry) {
        return std::optional<Uuid>(entry.id); });
      result.append(QJsonObject{{"label", text(widget.property.name)}, {"property", text(custom_property_address(widget.property))},
          {"group", group == controls.groups.end() ? QJsonValue() : QJsonValue(text(group->title))},
          {"row", widget.property.row ? QJsonValue(text(widget.property.row->text())) : QJsonValue()},
          {"clamp_min", widget.property.clamp_min}, {"clamp_max", widget.property.clamp_max},
          {"targets", static_cast<qint64>(widget.targets.size())}});
    }
  } catch (const std::exception&) {}
  return result;
}
QJsonObject asset_json(const application::LibraryAsset& asset) {
  const QString kind = asset_kind(asset);
  return {{"inputs", input_json(asset)}, {"interface", interface_json(asset)}, {"id", text(asset.id)}, {"name", text(asset.name)}, {"kind", kind}, {"file", path_text(asset.file)},
      {"available", asset.available}, {"tags", json(asset.organization.tags)},
      {"accepted_tags", json(application::accepted_asset_tags(asset.tagging))}, {"categories", json(asset.categories)},
      {"collection", text(asset.organization.collection)}, {"favorite", asset.organization.favorite},
      {"pack", asset.pack_id.empty() ? QJsonValue() : QJsonValue(text(asset.pack_id))}, {"variant", text(asset.variant)},
      {"placeable", asset.available && kind == QStringLiteral("native") && !pose(asset)},
      {"pose", asset.available && kind == QStringLiteral("native") && pose(asset)}};
}
// The Assets panel's search: case-folded facets and text ranked by asset_query_score, then name and ID.
struct QueryRequest final {
  application::AssetQuery query;
  std::size_t offset{}, limit{50};
};
QJsonObject run_query(const std::filesystem::path& directory, const QueryRequest& request, std::stop_token stop) {
  const auto assets = application::AssetLibrary(directory).assets();
  std::vector<std::pair<int, const application::LibraryAsset*>> matches;
  for (const auto& asset : assets) {
    if (stop.stop_requested()) throw std::runtime_error("cancelled");
    QStringList tags, categories;
    for (const auto& tag : all_tags(asset)) tags << QString::fromStdString(tag);
    for (const auto& category : asset.categories) categories << QString::fromStdString(category);
    if (asset.is_provider_icon()) categories << QStringLiteral("Icons");
    const auto kind = QString(asset_kind(asset));
    const auto metadata = QString::fromStdString(asset.name) + ' ' + QString::fromStdString(asset.variant) + ' ' +
        QString::fromStdString(asset.organization.collection) + ' ' + tags.join(' ') + ' ' + categories.join(' ');
    std::vector<std::string> folded_tags, folded_categories;
    for (const auto& tag : tags) folded_tags.push_back(folded(tag));
    for (const auto& category : categories) folded_categories.push_back(folded(category));
    const application::AssetQueryRecord record{folded(QString::fromStdString(asset.name)),
        folded(metadata + ' ' + path_text(asset.file)), folded(metadata + ' ' + path_text(asset.file.filename())), {},
        folded(QString::fromStdString(asset.organization.collection)), folded(QString::fromStdString(asset.variant)),
        std::move(folded_categories), std::move(folded_tags),
        kind == QStringLiteral("vector") ? 0 : kind == QStringLiteral("image") ? 1 : 2, asset.organization.favorite, nullptr};
    if (const auto score = application::asset_query_score(request.query, record)) matches.emplace_back(*score, &asset);
  }
  std::ranges::stable_sort(matches, [](const auto& a, const auto& b) { return a.first < b.first; });
  QJsonArray page;
  for (std::size_t i = request.offset; i < matches.size() && i < request.offset + request.limit; ++i)
    page.append(asset_json(*matches[i].second));
  return {{"status", "completed"}, {"committed", false}, {"assets", page}, {"total", static_cast<qint64>(matches.size())},
          {"offset", static_cast<qint64>(request.offset)}, {"library", path_text(directory)}};
}
}  // namespace

bool library_method(const QString& method) {
  return method == "library_query" || method == "library_save" || method == "library_place" || method == "library_tag" ||
         method == "library_apply_pose";
}

struct LibraryJobs::Impl final {
  struct Job final {
    QString id, kind;  // query | save | place | pose
    AutomationState source;
    bool cancelled{};
    QJsonObject result;
    qint64 finished{-1};
    std::atomic<bool> done{};
    QJsonObject queried;
    std::string error;  // "code\nmessage"
    application::PreparedLibraryAsset prepared;
#ifdef VECTO_LINKED_IMAGES
    application::NativeAsset asset;
    ui::windows::ImageLinkJob::Cache pixels;
#endif
    std::filesystem::path resources;
    CreateRequest context;
    std::string name;
    std::vector<LibraryInputAssignment> assignments;  // Apply Setup Preset
    // API-042 Apply Pose: the rig objects, Mirrored, amount and rig session state.
    std::vector<std::string> targets;
    bool mirrored{};
    double amount{1};
    BoneSessionFlags flags;
    std::jthread worker;  // last: joins before the members it writes are destroyed
  };
  EditorServices& editor;
  std::function<void()> changed;
  QElapsedTimer clock;
  std::map<QString, std::shared_ptr<Job>> jobs;
  std::shared_ptr<Job> active;
  Impl(EditorServices& services, std::function<void()> callback) : editor(services), changed(std::move(callback)) {
    clock.start();
  }
  ~Impl() { if (active) active->worker.request_stop(); }
  static void remove_owned_resources(const std::filesystem::path& directory) {
    std::error_code ignored;
    if (!directory.empty() && std::filesystem::is_regular_file(directory / ".native-placement", ignored))
      std::filesystem::remove_all(directory, ignored);
  }
  void purge() {
    std::erase_if(jobs, [&](const auto& entry) {
      return entry.second->finished >= 0 && clock.elapsed() - entry.second->finished >= kRetentionMs;
    });
    while (jobs.size() >= kRetained) {
      auto oldest = jobs.end();
      for (auto it = jobs.begin(); it != jobs.end(); ++it)
        if (it->second->finished >= 0 && (oldest == jobs.end() || it->second->finished < oldest->second->finished)) oldest = it;
      if (oldest == jobs.end()) break;
      jobs.erase(oldest);
    }
  }
  std::shared_ptr<Job> find(const QString& id) {
    purge();
    const auto found = jobs.find(id);
    if (found == jobs.end()) throw Error("result_unavailable", "Library job is unknown or its 600-second retention expired");
    return found->second;
  }
  QJsonObject commit(Job& job) {
    if (job.kind == "query") return job.queried;
    // The library already holds the update; it is not a document edit.
    if (job.kind == "update")
      return {{"status", "completed"}, {"committed", true}, {"asset", text(job.prepared.asset.id)},
          {"name", text(job.prepared.asset.name)}, {"history", QJsonObject{{"recorded", false}}}};
    if (editor.automation.busy()) return failed("busy", "The desktop entered an edit while the asset was prepared");
    if (editor.automation.state() != job.source)
      return failed("stale_context", "The document, history, selection or editing context changed during preparation");
    if (job.kind == "save") {
      const auto native = editor.automation.save_library_asset(job.source, job.prepared.edit);
      if (native.refusal) return failed(text(native.refusal->code), text(native.refusal->message));
      return {{"status", "completed"}, {"committed", true}, {"asset", text(job.prepared.asset.id)},
          {"name", text(job.prepared.asset.name)}, {"state", state(native.state)}, {"dirty", editor.session.dirty()},
          {"history", QJsonObject{{"recorded", native.history_recorded},
              {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}}}};
    }
#ifdef VECTO_LINKED_IMAGES
    if (job.kind == "pose") {
      const auto native = editor.automation.apply_pose_asset(job.source, job.targets, job.asset.document, job.mirrored,
                                                             job.amount, job.flags);
      if (native.refusal) return failed(text(native.refusal->code), text(native.refusal->message));
      return {{"status", "completed"}, {"committed", true}, {"state", state(native.state)}, {"dirty", editor.session.dirty()},
          {"history", QJsonObject{{"recorded", native.history_recorded},
              {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}}}};
    }
    // A setup preset applies through its inputs (assigned or defaults); other native assets insert in context.
    const auto preset = !job.asset.info.inputs.empty();
    if (preset && !job.context.references.empty())
      return failed("invalid_request", "Setup presets take inputs, not creation references");
    if (!preset && !job.assignments.empty()) return failed("not_applicable", "The asset has no setup preset inputs");
    auto receipt = job_result(hierarchy_receipt(preset
        ? editor.automation.apply_library_preset(job.source, job.asset, job.name, job.assignments)
        : editor.automation.place_library_asset(job.source, job.context, job.asset, job.name), editor));
    if (receipt.value("status").toString() != QStringLiteral("completed")) return receipt;
    for (auto& [key, pixels] : job.pixels) editor.images.publish_image(key, std::move(pixels));
    job.resources.clear();  // durable document ownership, including unsaved documents and undo/redo
    return receipt;
#else
    return failed("unsupported_format", "Native assets are unavailable in this build");
#endif
  }
  void tick() {
    purge();
    if (!active || !active->done.load(std::memory_order_acquire)) return;
    const auto job = active;
    active.reset();
    job->worker.join();
    if (job->cancelled) {
      job->result = {{"status", "cancelled"}, {"committed", false}};
    } else if (!job->error.empty()) {
      const auto split = job->error.find('\n');
      job->result = failed(text(job->error.substr(0, split)), text(job->error.substr(split + 1)));
    } else {
      try { job->result = commit(*job); }
      catch (const std::exception& failure) { job->result = failed("operation_failed", QString::fromUtf8(failure.what())); }
    }
    remove_owned_resources(job->resources);
    job->prepared = {};  // an uncommitted library edit discards its staged folder
#ifdef VECTO_LINKED_IMAGES
    job->asset = {};
    job->pixels.clear();
#endif
    job->finished = clock.elapsed();
    if (job->result.value("committed").toBool() && changed) changed();
  }
  // Runs `body` on the job's worker; failures become "code\nmessage".
  void start(const std::shared_ptr<Job>& job, std::function<void(Job&, std::stop_token)> body) {
    job->worker = std::jthread([raw = job.get(), body = std::move(body)](std::stop_token stop) {
      try {
        body(*raw, stop);
      } catch (const Error& error) {
        raw->error = error.code.toStdString() + "\n" + error.what();
      } catch (const std::invalid_argument& error) {
        raw->error = std::string("invalid_request\n") + error.what();
      } catch (const std::exception& error) {
        raw->error = std::string("operation_failed\n") + error.what();  // a cancelled job reports cancelled
      }
      raw->done.store(true, std::memory_order_release);
    });
  }
};

LibraryJobs::LibraryJobs(EditorServices& editor, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(editor, std::move(changed))) {}
LibraryJobs::~LibraryJobs() = default;
void LibraryJobs::tick() { impl_->tick(); }
bool LibraryJobs::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }

QJsonObject LibraryJobs::submit(const QString& method, const QJsonObject& params) {
#ifdef VECTO_LINKED_IMAGES
  auto& self = *impl_;
  auto& editor = self.editor;
  const auto directory = ui::windows::asset_library_directory();
  // Document edits and tags bind the caller's full `expected` state; a query reads only the library.
  const auto expected = [&] { return state(object(params, "expected"), editor.automation.state()); };
  const auto precondition = [&]() -> std::optional<LifecycleRefusal> {
    const auto bound = expected();
    if (!editor.session.document_open()) return LifecycleRefusal{"document_closed", "No document is open"};
    if (editor.automation.busy()) return LifecycleRefusal{"busy", "Finish the active edit, audition or transaction first"};
    if (editor.automation.state() != bound)
      return LifecycleRefusal{"stale_context", "The document, history, selection or editing context changed"};
    return std::nullopt;
  };
  if (method == "library_tag") {
    if (auto refused = precondition()) return refusal(editor.automation.state(), *refused);
    const auto id = string(params, "asset", 128).toStdString();
    const auto add = strings(params, "add", kTags), remove = strings(params, "remove", kTags);
    if (add.empty() && remove.empty()) throw Error("invalid_request", "Name tags to add or remove");
    application::LibraryAsset asset;
    try { asset = application::AssetLibrary(directory).tagged_asset(id); }
    catch (const std::exception&) { throw Error("not_found", ("The library has no asset " + id).c_str()); }
    auto organization = asset.organization;
    const auto same = [](const std::string& a, const std::string& b) {
      return QString::fromStdString(a).compare(QString::fromStdString(b), Qt::CaseInsensitive) == 0;
    };
    std::erase_if(organization.tags, [&](const std::string& tag) {
      return std::ranges::any_of(remove, [&](const std::string& r) { return same(tag, r); });
    });
    for (const auto& tag : add)
      if (std::ranges::none_of(organization.tags, [&](const std::string& t) { return same(t, tag); })) organization.tags.push_back(tag);
    QJsonObject result{{"state", state(editor.automation.state())}, {"committed", true}, {"asset", text(id)},
        {"history", QJsonObject{{"recorded", false}, {"label", QJsonValue()}, {"stack", "document_undo"}}}};
    if (organization == asset.organization) { result["status"] = "unchanged"; result["tags"] = json(organization.tags); return result; }
    try {
      application::validate_asset_metadata(organization, asset.categories);
      application::AssetLibrary(directory).organize(id, organization);
    } catch (const std::invalid_argument& error) { throw Error("invalid_request", error.what()); }
    result["status"] = "committed";
    result["tags"] = json(organization.tags);
    return result;
  }
  self.tick();
  if (self.active) return refusal(editor.automation.state(), {"busy", "Another library job is running; wait for it or cancel it"});
  auto job = std::make_shared<Impl::Job>();
  if (method == "library_query") {
    QueryRequest request;
    if (params.contains("text") && !params.value("text").isNull()) {
      const auto search = string(params, "text", 256).simplified();
      request.query.text = folded(search);
      for (const auto& term : search.split(' ', Qt::SkipEmptyParts)) request.query.terms.push_back(folded(term));
    }
    for (const auto& tag : strings(params, "tags", kTags)) request.query.tags.push_back(folded(QString::fromStdString(tag)));
    for (const auto& category : strings(params, "categories", kTags))
      request.query.categories.push_back(folded(QString::fromStdString(category)));
    for (const auto& kind : strings(params, "kinds", 3, 16)) {
      if (kind == "vector") request.query.types.push_back(0);
      else if (kind == "image") request.query.types.push_back(1);
      else if (kind == "native") request.query.types.push_back(2);
      else throw Error("invalid_request", "kinds are vector, image or native");
    }
    request.query.favorites = params.value("favorites").toBool();
    const auto bound = [&](const char* key, double fallback, double high) {
      const auto value = params.contains(key) && !params.value(key).isNull() ? number(params, key) : fallback;
      if (value < 0 || value > high || std::floor(value) != value) throw Error("invalid_request", (std::string(key) + " is out of range").c_str());
      return static_cast<std::size_t>(value);
    };
    request.offset = bound("offset", 0, 1e9);
    request.limit = bound("limit", 50, kPage);
    job->kind = "query";
    job->source = editor.automation.state();
    self.start(job, [directory, request](Impl::Job& raw, std::stop_token stop) { raw.queried = run_query(directory, request, stop); });
  } else if (method == "library_save") {
    LibrarySaveRequest request;
    request.targets = strings(params, "targets", kLibraryRoots, 128);
    for (const auto& input : objects(params, "inputs", application::kSetupInputReadLimit)) {
      const auto binding = input.contains("binding") ? string(input, "binding", 16) : QStringLiteral("owned");
      if (binding != QStringLiteral("owned") && binding != QStringLiteral("referenced"))
        throw Error("invalid_request", "binding is owned or referenced");
      request.inputs.push_back({string(input, "name", 128).trimmed().toStdString(), strings(input, "defaults", kLibraryRoots, 128),
          binding == QStringLiteral("referenced"), flag(input, "required"), flag(input, "collection"),
          strings(input, "accepted_kinds", application::setup_input_kinds().size(), 64)});
    }
    const auto name = string(params, "name", 512).trimmed().toStdString();
    application::AssetOrganization organization;
    organization.tags = strings(params, "tags", kTags);
    if (params.contains("collection") && !params.value("collection").isNull())
      organization.collection = string(params, "collection", 256).trimmed().toStdString();
    auto categories = strings(params, "categories", kTags);
    if (params.contains("pose") && !params.value("pose").isNull()) {
      // API-042 Save Pose to Library: the Poses controls' save (tagged Pose, in Poses unless categories are named).
      if (!request.targets.empty() || !request.inputs.empty()) throw Error("invalid_request", "Save a pose or targets, not both");
      const auto pose = object(params, "pose");
      request.pose_tag = string(pose, "tag").toStdString();
      request.pose = string(pose, "pose").toStdString();
      if (std::ranges::none_of(organization.tags, [](const std::string& tag) {
            return QString::fromStdString(tag).compare(QStringLiteral("pose"), Qt::CaseInsensitive) == 0; }))
        organization.tags.push_back("Pose");
      if (categories.empty()) categories.push_back("Poses");
    }
    try { application::validate_asset_metadata(organization, categories); }
    catch (const std::invalid_argument& error) { throw Error("invalid_request", error.what()); }
    // Edit Asset's Save: `replace` updates that saved selection in place, keeping its metadata.
    std::optional<application::LibraryAsset> replaced;
    if (params.contains("replace") && !params.value("replace").isNull()) {
      if (!request.pose.empty()) throw Error("invalid_request", "Replace an asset with targets, not a pose");
      const auto id = string(params, "replace", 128).toStdString();
      try { replaced = application::AssetLibrary(directory).tagged_asset(id); }
      catch (const std::exception&) { throw Error("not_found", ("The library has no asset " + id).c_str()); }
      if (!replaced->available || !replaced->is_native_selection()) throw Error("not_applicable", "Only saved selections are updated");
    }
    if (name.empty() && !replaced) throw Error("invalid_request", "name is 1 to 512 bytes");
    auto plan = editor.automation.plan_library_save(expected(), request);
    if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
    // Exposed parameters become Direct widgets of the preset Interface, optionally inside titled groups.
    application::SetupInterface exposed;
    if (params.contains("interface")) exposed = custom_interface_request(object(params, "interface"), false);
    const auto exposed_owners = plan.snapshot.visible_order();
    for (const auto& entry : objects(params, "exposed", application::kSetupWidgetLimit)) {
      const auto wanted = string(entry, "object", 128).toStdString();
      const auto owner = std::ranges::find_if(exposed_owners, [&](const core::Uuid& id) { return id.text() == wanted; });
      if (owner == exposed_owners.end()) throw Error("not_found", "An exposed object does not exist");
      const core::AnimationPropertyAddress target{*owner, string(entry, "property", 512).toStdString()};
      if (const auto refused = application::setup_target_refusal(plan.snapshot, target))
        throw Error("not_applicable", refused->c_str());
      const auto label = entry.contains("label") ? string(entry, "label", 128).trimmed().toStdString() : target.property;
      auto widget = application::make_setup_widget(plan.snapshot, target, label);
      if (!widget) throw Error("not_applicable", "This property cannot be exposed");
      if (entry.contains("group")) {
        const auto title = string(entry, "group", 256).trimmed().toStdString();
        auto group = std::ranges::find(exposed.groups, title, &core::CustomPropertyGroup::title);
        if (group == exposed.groups.end()) group = exposed.groups.insert(exposed.groups.end(), {core::make_uuid_v7(), title, false});
        widget->property.group = group->id;
      }
      if (entry.contains("row") && !entry.value("row").isNull()) {
        const auto row = string(entry, "row").toStdString();
        if (!is_uuid_v7(row)) throw Error("invalid_request", "An interface row must be a UUID v7");
        widget->property.row = Uuid{row};
      }
      for (const auto& [key, member] : {std::pair{"clamp_min", &widget->property.clamp_min},
                                       std::pair{"clamp_max", &widget->property.clamp_max}}) {
        if (!entry.contains(key)) continue;
        if (!entry.value(key).isBool()) throw Error("invalid_request", "Clamp options must be Boolean");
        *member = entry.value(key).toBool();
      }
      exposed.widgets.push_back(std::move(*widget));
    }
    try { application::validate_setup_interface(plan.snapshot, exposed); }
    catch (const std::invalid_argument& error) { throw Error("invalid_request", error.what()); }
    // The desktop's selection_bounds: the evaluated world bounds of the roots, else their artboard.
    std::unordered_set<std::string> roots;
    for (const auto& root : plan.roots) roots.insert(root.text());
    std::optional<Rect> bounds;
    for (const auto& proxy : editor.frame.scene().manipulation_proxies) {
      if (!roots.contains(proxy.owner.text())) continue;
      const auto value = transformed_bounds(proxy.local_bounds, proxy.world_matrix);
      bounds = bounds ? united(*bounds, value) : value;
    }
    const auto* board = plan.snapshot.owning_artboard(plan.roots.front());
    if (!bounds || bounds->empty()) bounds = transformed_bounds({0, 0, board->width, board->height}, affine_from(board->transform));
    const auto origin = inverse_transformed_point({bounds->x + bounds->width * .5, bounds->y + bounds->height * .5}, board->transform);
    if (!origin) throw Error("operation_failed", "The source artboard has a singular transform");
    job->kind = replaced ? "update" : "save";
    job->source = plan.state;
    std::vector<application::SetupInput> inputs;
    for (auto& input : plan.inputs)
      inputs.push_back({input.id, std::move(input.name),
          input.referenced ? application::SetupInputBinding::referenced : application::SetupInputBinding::owned,
          input.required, input.collection, std::move(input.defaults), std::move(input.accepted_kinds)});
    if (replaced) {
      const auto contents = replaced->file.parent_path();
      job->prepared.asset = *replaced;
      if (!name.empty()) job->prepared.asset.name = name;
      self.start(job, [snapshot = std::move(plan.snapshot), roots = plan.roots, bounds = *bounds, contents,
                       frame = editor.timeline.current_frame(), name = job->prepared.asset.name,
                       inputs = std::move(inputs), exposed = std::move(exposed)](Impl::Job&, std::stop_token stop) mutable {
        const auto saved = application::read_native_asset_info(contents);
        auto captured = application::capture_native_asset(snapshot, roots, saved.origin, bounds, frame, std::move(inputs),
                                                          std::move(exposed));
        application::AssetLibrary::replace_selection(contents, std::move(captured), name, ui::windows::prepare_native_preview, stop);
      });
    } else {
      self.start(job, [snapshot = std::move(plan.snapshot), roots = plan.roots, origin = *origin, bounds = *bounds,
                       frame = editor.timeline.current_frame(), directory, name, organization, categories,
                       inputs = std::move(inputs), exposed = std::move(exposed)](Impl::Job& raw, std::stop_token stop) mutable {
        auto captured = application::capture_native_asset(snapshot, roots, origin, bounds, frame, std::move(inputs),
                                                          std::move(exposed));
        raw.prepared = application::AssetLibrary(directory).prepare_selection(std::move(captured), name, organization,
            categories, ui::windows::prepare_native_preview, stop);
      });
    }
  } else if (method == "library_apply_pose") {
    // API-042: the Assets panel's Apply Pose (Mirrored) on explicit rig objects; the asset is read on the worker.
    if (auto refused = precondition()) return refusal(editor.automation.state(), *refused);
    job->targets = strings(params, "targets", kLibraryRoots, 128);
    if (job->targets.empty()) throw Error("invalid_request", "Name 1 to 64 rig objects");
    job->mirrored = params.value("mirrored").toBool();
    job->amount = params.contains("amount") && !params.value("amount").isNull() ? number(params, "amount") : 1.0;
    job->flags = bone_session_flags(params, editor);
    const auto id = string(params, "asset", 128).toStdString();
    application::LibraryAsset asset;
    try { asset = application::AssetLibrary(directory).tagged_asset(id); }
    catch (const std::exception&) { throw Error("not_found", ("The library has no asset " + id).c_str()); }
    if (!asset.available || !asset.is_native_selection() || !pose(asset))
      throw Error("not_applicable", "Only pose assets (native, tagged Pose) are applied");
    job->kind = "pose";
    job->source = editor.automation.state();
    self.start(job, [file = asset.file](Impl::Job& raw, std::stop_token) { raw.asset = application::read_native_asset(file); });
  } else {
    if (auto refused = precondition()) return refusal(editor.automation.state(), *refused);
    job->context = creation_context(params, 0);
    if (job->context.mode == CreationMode::selection_aware)
      throw Error("invalid_request", "Asset insertion takes normal, child, parent or sibling");
    const auto id = string(params, "asset", 128).toStdString();
    application::LibraryAsset asset;
    try { asset = application::AssetLibrary(directory).tagged_asset(id); }
    catch (const std::exception&) { throw Error("not_found", ("The library has no asset " + id).c_str()); }
    if (!asset.available || !asset.is_native_selection() || pose(asset))
      throw Error("not_applicable", "Only native selection assets are inserted here; place SVG/image files with media.place "
                                    "and open templates with documents.open");
    job->name = params.contains("name") && !params.value("name").isNull()
        ? string(params, "name", static_cast<int>(kObjectNameBytes)).toStdString() : asset.name;
    for (const auto& input : objects(params, "inputs", application::kSetupInputReadLimit))
      job->assignments.push_back({string(input, "input", 128).toStdString(), strings(input, "objects", kLibraryRoots, 128)});
    if (!job->assignments.empty() && !job->context.references.empty())
      throw Error("invalid_request", "Setup preset inputs replace creation references");
    job->kind = "place";
    job->source = editor.automation.state();
    job->resources = std::filesystem::path(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toStdU16String()) /
        "document-resources" / editor.session.document().id().text() / make_uuid_v7().text();
    self.start(job, [file = asset.file](Impl::Job& raw, std::stop_token stop) {
      raw.asset = application::read_native_asset(file);
      std::filesystem::create_directories(raw.resources);
      std::ofstream marker(raw.resources / ".native-placement");
      marker << "VECTO-NATIVE-PLACEMENT-1\n";
      marker.close();
      if (!marker) throw std::runtime_error("Cannot create document-owned asset resources");
      raw.pixels = ui::windows::collect_native_resources(raw.asset, raw.resources, stop);
    });
  }
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  self.purge();
  self.jobs.emplace(job->id, job);
  self.active = job;
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", job->kind},
          {"library", path_text(directory)}, {"state", state(job->source)}};
#else
  (void)method; (void)params;
  throw Error("unsupported_format", "The asset library is unavailable in this build");
#endif
}

QJsonObject LibraryJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result = {{"status", "running"}, {"state", state(job->source)}};
  result["job_id"] = id;
  result["job_kind"] = "library";
  result["kind"] = job->kind;
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

QJsonObject LibraryJobs::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) {
    job->cancelled = true;
    job->worker.request_stop();
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
