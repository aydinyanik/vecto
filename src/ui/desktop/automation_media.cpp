#include "automation_media.hpp"
#include "automation_hierarchy.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/automation_media.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_defects.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/render_pass_placement.hpp"
#include "vecto/core/resource_budget.hpp"
#include "vecto/core/session_commands.hpp"
#ifdef VECTO_LINKED_IMAGES
#include "../windows/image_link_job.hpp"
#include "../windows/image_sequence_controls.hpp"
#include "vecto/application/image_sequence.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../windows/svg_import_prepare.hpp"
#endif
#ifdef VECTO_ALEMBIC
#include "vecto/alembic/reader.hpp"
#endif
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <algorithm>
#include <array>
#include <atomic>
#include <fstream>
#include <iterator>
#include <map>
#include <stop_token>
#include <thread>
#include <type_traits>
#include <utility>

// API-018 images and media (docs/slices/API-018-media.md). The desktop's media preparation is asynchronous
// (File › Place, Relink, Update Image), so placement, import and relink run as small jobs: the native plan
// validates on the editor thread, the desktop's own preparation reads and decodes the named files on a worker,
// and the commit runs on the editor thread only while the automation state is still the submitted one (the
// desktop likewise cancels a placement when the document or selection changed meanwhile). API-035
// (docs/slices/API-035-scenes.md) adds glTF scenes (the same ImageLinkJob path) and Alembic references (the
// Alembic inspector's worker read, alembic::read_cameras, then Import Alembic / Reload / Relink).
namespace vecto_desktop::automation {
using namespace vecto;
using namespace vecto::core;
namespace {
constexpr qint64 kRetentionMs = 600000;
constexpr std::size_t kRetained = 8;
constexpr int kReceiptRefusals = 48;
constexpr std::array kFileKinds{"image", "video", "audio", "svg", "photoshop", "scene", "alembic", "splat"};
constexpr std::array kObjectKinds{"image", "video", "audio", "scene", "scan", "alembic", "splat"};
constexpr qsizetype kDescribedItems = 64;  // per list in a scene/Alembic describe
constexpr std::array kInputSpaces{"automatic", "srgb", "linear_srgb"};
constexpr std::array kAlphas{"automatic", "straight", "premultiplied", "ignore"};

QString path_text(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
std::filesystem::path path_of(const QJsonValue& value) {
  if (!value.isString() || value.toString().isEmpty() || value.toString().toUtf8().size() > 4096)
    throw Error("invalid_request", "Paths are nonempty strings of at most 4096 bytes");
  return std::filesystem::path(value.toString().toStdU16String());
}
std::vector<std::string> ids(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.contains(key) || o.value(key).isNull()) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many targets");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonObject refusal(const AutomationState& current, const LifecycleRefusal& refused,
                    const std::vector<PropertyTargetRefusal>& targets = {}) {
  QJsonObject result{{"state", state(current)},
      {"error", QJsonObject{{"code", text(refused.code)}, {"message", text(refused.message)}}}};
  if (!targets.empty()) {
    QJsonArray items;
    for (const auto& item : targets) {
      if (items.size() == kReceiptRefusals) break;
      items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    }
    result["refused"] = items;
    result["refused_count"] = static_cast<int>(targets.size());
  }
  return result;
}
QJsonObject edit_receipt(const MediaEditReceipt& native, EditorServices& editor) {
  if (native.refusal) return refusal(native.state, *native.refusal, native.refused);
  QJsonArray changed;
  for (const auto& id : native.changed) changed.append(text(id.text()));
  return {{"status", native.committed ? "committed" : "unchanged"}, {"committed", native.committed},
      {"changed", changed}, {"state", state(native.state)}, {"dirty", editor.session.dirty()},
      {"history", QJsonObject{{"recorded", native.history_recorded},
          {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}}}};
}
// A commit receipt as a job result: refusals become a failed job's code/message (a job read never errors).
QJsonObject job_result(QJsonObject receipt) {
  if (const auto error = receipt.take("error"); error.isObject()) {
    receipt["status"] = "failed"; receipt["committed"] = false;
    receipt["code"] = error.toObject().value("code"); receipt["message"] = error.toObject().value("message");
  } else {
    receipt["status"] = "completed";
  }
  return receipt;
}
QJsonObject failed(const QString& code, const QString& message) {
  return {{"status", "failed"}, {"committed", false}, {"code", code}, {"message", message}};
}
[[maybe_unused]] std::filesystem::path utf8_path(const std::string& text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }
// A bounded list: at most kDescribedItems entries; `count` reports the full size.
template <class Items, class Make>
QJsonObject bounded(const Items& items, Make make) {
  QJsonArray list;
  for (std::size_t i = 0; i < items.size() && list.size() < kDescribedItems; ++i) list.append(make(i, items[i]));
  return {{"items", list}, {"count", static_cast<double>(items.size())}};
}
// GS-001: a Gaussian Splat capture's facts. Its settings are ordinary splat.* properties.
// GS-002: `gltf` names the KHR_gaussian_splatting primitive of a glTF reference's splat
// object (null for capture files); `color_space` is what the loaded file declares.
QJsonValue describe_splat(const ImageIntent& image) {
  if (!image.splat) return QJsonValue();
  const auto& splat = *image.splat;
  const auto triple = [](const std::array<double, 3>& value) { return QJsonArray{value[0], value[1], value[2]}; };
  const QJsonValue gltf = splat.gltf_mesh < 0 ? QJsonValue()
      : QJsonValue(QJsonObject{{"mesh", static_cast<double>(splat.gltf_mesh)},
                               {"primitive", static_cast<double>(splat.gltf_primitive)}});
  QJsonValue color_space;
  if (image.splat_source) {
    const auto space = image.splat_source->color_space;
    color_space = QString::fromLatin1(space == core::GaussianSplatColorSpace::srgb ? "srgb"
        : space == core::GaussianSplatColorSpace::linear ? "linear_srgb" : "unspecified");
  }
  return QJsonObject{{"count", static_cast<double>(splat.splat_count)}, {"sh_degree", static_cast<double>(splat.sh_degree)},
      {"lobes", static_cast<double>(splat.lobes)}, {"antialiased", splat.antialiased},
      {"robust_minimum", triple(splat.robust_minimum)}, {"robust_maximum", triple(splat.robust_maximum)},
      {"loaded", image.splat_source != nullptr}, {"gltf", gltf}, {"color_space", color_space}};
}
// API-035: a placed glTF scene's settings (authored, as API-004 edits them) and the facts of its loaded source.
QJsonValue describe_scene(const ImageIntent& image) {
  if (!image.gltf) return QJsonValue();
  const auto& settings = *image.gltf;
  QJsonObject result{{"scene", static_cast<double>(settings.scene)}, {"clip", static_cast<double>(settings.clip)},
      {"imported_camera", static_cast<double>(settings.imported_camera)},
      {"native_camera", settings.native_camera.empty() ? QJsonValue() : QJsonValue(text(settings.native_camera))},
      {"trim_start", settings.trim_start}, {"trim_end", settings.trim_end}, {"timeline_offset", settings.timeline_offset},
      {"speed", settings.speed}, {"loop", settings.loop}, {"remap", settings.remap}, {"source", QJsonValue()}};
  if (const auto& source = image.gltf_source) {
    std::vector<std::size_t> cameras;
    for (std::size_t i = 0; i < source->nodes.size(); ++i) if (source->nodes[i].camera) cameras.push_back(i);
    result["source"] = QJsonObject{
        {"scenes", bounded(source->scenes, [](std::size_t i, const GltfScene& scene) {
          return QJsonObject{{"index", static_cast<double>(i)}, {"name", text(scene.name)},
                             {"roots", static_cast<double>(scene.roots.size())}};
        })},
        {"default_scene", static_cast<double>(source->default_scene)},
        {"clips", bounded(source->clips, [](std::size_t i, const GltfClip& clip) {
          return QJsonObject{{"index", static_cast<double>(i)}, {"name", text(clip.name)}, {"start", clip.start},
                             {"end", clip.end}};
        })},
        {"cameras", bounded(cameras, [&](std::size_t, std::size_t node) {
          const auto& camera = source->cameras[*source->nodes[node].camera];
          return QJsonObject{{"imported_camera", static_cast<double>(node)}, {"name", text(source->nodes[node].name)},
                             {"camera", text(camera.name)}, {"orthographic", camera.orthographic}};
        })},
        {"nodes", static_cast<double>(source->nodes.size())}, {"meshes", static_cast<double>(source->meshes.size())},
        {"lights", static_cast<double>(source->lights.size())},
        {"triangles", static_cast<double>(source->triangles)}, {"vertices", static_cast<double>(source->vertices)},
        {"dependencies", bounded(source->dependencies, [](std::size_t, const std::string& path) { return QJsonValue(text(path)); })},
        {"warnings", bounded(source->warnings, [](std::size_t, const std::string& warning) { return QJsonValue(text(warning)); })}};
  }
  return result;
}
// API-035: an ABC Reference (root group) with its camera/transform proxies and the loaded source's time range.
QJsonObject describe_alembic(const MediaDescription& item) {
  const auto& group = *item.alembic;
  const auto& reference = *group.alembic;
  QJsonArray nodes;
  for (const auto* proxy : item.proxies) {
    if (nodes.size() == kDescribedItems) break;
    nodes.append(QJsonObject{{"id", text(proxy->id.text())}, {"name", text(proxy->name)},
        {"path", text(proxy->alembic_proxy->path)},
        {"schema", proxy->alembic_proxy->schema == AlembicSchema::camera ? "camera" : "xform"},
        {"focal_length", proxy->camera ? QJsonValue(proxy->camera->focal_length) : QJsonValue()}});
  }
  const auto& source = reference.source;
  return {{"id", text(group.id.text())}, {"name", text(group.name)}, {"kind", "alembic"},
      {"source", QJsonObject{{"path", text(reference.locator)}, {"label", text(reference.locator)}, {"embedded", false},
          {"exists", item.exists}, {"relative", reference.relative_path}}},
      {"pass", QJsonValue()}, {"passes", QJsonValue()},
      {"size", QJsonValue()}, {"native", QJsonValue()}, {"input_space", QJsonValue()}, {"alpha", QJsonValue()}, {"interpretation", ""},
      {"status", text(item.status)}, {"message", text(item.message)}, {"video", QJsonValue()}, {"audio", QJsonValue()},
      {"scene", QJsonValue()}, {"splat", QJsonValue()},
      {"alembic", QJsonObject{{"fingerprint", text(reference.fingerprint)}, {"loaded", source != nullptr},
          {"start", source ? QJsonValue(source->start_seconds) : QJsonValue()},
          {"end", source ? QJsonValue(source->end_seconds) : QJsonValue()},
          {"nodes", nodes}, {"node_count", static_cast<double>(item.proxies.size())}}}};
}
#ifdef VECTO_LINKED_IMAGES
// The render passes of `image`'s EXR file, read from the retained bytes of any image of it.
std::vector<ui::windows::ImagePassInfo> render_passes_of(const Document& document, const ImageIntent& image) {
  return ui::windows::document_image_passes(document, image);
}
#endif
// An image sequence's numbering, settings and the frames its folder holds now.
QJsonValue describe_sequence(const ImageIntent& image) {
  if (!application::is_image_sequence(image)) return QJsonValue();
  const auto& s = *image.video->editorial->sequence;
  QJsonObject sequence{{"folder", text(image.locator)}, {"prefix", text(s.prefix)}, {"suffix", text(s.suffix)},
      {"first_frame", s.start_frame}, {"frame_step", s.frame_step}, {"padding", s.padding}, {"rate", s.rate},
      {"missing_frames", text(std::string(kImageSequenceMissingNames[static_cast<std::size_t>(s.missing)]))}};
  if (const auto report = image.video_source ? image.video_source->sequence_report() : std::nullopt) {
    QJsonArray missing;
    for (const auto frame : report->missing) missing.append(static_cast<double>(frame));
    sequence["frames"] = static_cast<double>(report->frames);
    sequence["missing"] = missing;
    sequence["newer_on_disk"] = static_cast<double>(report->beyond);
  }
  return sequence;
}
// NaN/Inf pixels the decoder found (NaN Cleanup): null when none are known.
QJsonValue describe_defects(EditorServices& editor, const ImageIntent& image) {
  const auto defects = editor.evaluation.image_defects(image.id);
  if (!defects) return QJsonValue();
  QJsonArray frames;
  for (const auto& [frame, pixels] : defects->frames)
    frames.append(QJsonObject{{"frame", static_cast<double>(frame)}, {"pixels", static_cast<double>(pixels)}});
  return QJsonObject{{"current", static_cast<double>(defects->current)}, {"frames", frames},
      {"unchecked", static_cast<double>(defects->unchecked)}, {"repaired", defects->repaired}};
}
QJsonValue describe_passes([[maybe_unused]] EditorServices& editor, [[maybe_unused]] const ImageIntent& image) {
#ifdef VECTO_LINKED_IMAGES
  const auto passes = render_passes_of(editor.session.document(), image);
  if (passes.size() < 2) return QJsonValue();
  QJsonArray list;
  for (const auto& pass : passes)
    list.append(QJsonObject{{"name", text(pass.name)}, {"channels", text(pass.channels)}, {"kind", text(pass.kind)}});
  return list;
#else
  return QJsonValue();
#endif
}

// Beauty Pass Only: each target Render Passes group becomes one image of `pass_name`, or of
// the beauty pass its EXR file stores (the first pass when none is classified as beauty).
QJsonObject single_pass(EditorServices& editor, const AutomationState& expected, const QJsonObject& params) {
  const auto targets = ids(params, "targets", kMediaTargets);
  std::optional<std::string> requested;
  if (params.contains("pass_name") && !params.value("pass_name").isNull())
    requested = string(params, "pass_name", 255).toStdString();
  std::vector<std::pair<std::string, std::string>> groups;
  std::vector<PropertyTargetRefusal> missing;
  for (const auto& text : targets) {
    std::string pass = requested.value_or(std::string());
#ifdef VECTO_LINKED_IMAGES
    const auto& document = editor.session.document();
    if (const auto id = is_uuid_v7(text) ? std::optional{Uuid(text)} : std::nullopt; id && document.node_kind(*id)) {
      const auto images = render_pass_group_images(document, *id);
      const auto passes = images.empty() ? std::vector<ui::windows::ImagePassInfo>{} : render_passes_of(document, *images.front());
      if (!images.empty() && passes.empty()) { missing.push_back({text, {}, "source_unavailable"}); continue; }
      if (requested && !passes.empty() &&
          std::ranges::none_of(passes, [&](const auto& info) { return info.name == *requested; })) {
        missing.push_back({text, {}, "not_applicable"}); continue;
      }
      if (!requested) pass = ui::windows::beauty_pass_name(passes);
    }
#endif
    groups.emplace_back(text, pass.empty() ? std::string("RGBA") : pass);
  }
  if (!missing.empty())
    return refusal(editor.automation.state(),
                   {"refused_targets", "A target's EXR file is not loaded or does not store pass_name; nothing changed"}, missing);
  return edit_receipt(editor.automation.use_single_render_pass(expected, groups), editor);
}
}  // namespace

bool media_method(const QString& method) {
  return method == "media_place" || method == "media_relink" || method == "media_reset_size" ||
         method == "media_interpret" || method == "media_single_pass" || method == "media_single_frame";
}

QJsonObject describe_media(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", kMediaTargets);
  const auto native = editor.automation.describe_media(targets);
  if (native.refusal) return refusal(native.state, *native.refusal, native.refused);
  QJsonArray media;
  for (const auto& item : native.media) {
    if (item.alembic) { media.append(describe_alembic(item)); continue; }
    const auto& image = *item.image;
    QJsonValue video, audio, size = QJsonValue();
    if (item.kind == MediaObjectKind::video && image.video)
      video = QJsonObject{{"duration", image.video->duration_seconds}, {"fps", image.video->frames_per_second},
          {"start", image.video->start_seconds}, {"in", image.video->source_in}, {"out", image.video->source_out},
          {"has_audio", image.video->has_audio}};
    if (item.kind == MediaObjectKind::audio)
      audio = QJsonObject{{"pending", image.audio_pending}, {"error", text(image.audio_error)},
          {"duration", image.video ? image.video->duration_seconds : 0.0}};
    if (item.native_width && item.native_height)
      size = QJsonObject{{"width", static_cast<double>(*item.native_width)}, {"height", static_cast<double>(*item.native_height)}};
    media.append(QJsonObject{{"id", text(image.id.text())}, {"name", text(image.name)},
        {"kind", kObjectKinds[static_cast<std::size_t>(item.kind)]},
        {"source", QJsonObject{{"path", item.embedded ? QJsonValue() : QJsonValue(text(image.locator))},
            {"label", text(image.locator)}, {"embedded", item.embedded}, {"exists", item.exists},
            {"layer", static_cast<int>(image.layer)}}},
        {"pass", image.pass.empty() ? QJsonValue() : QJsonValue(text(image.pass))}, {"passes", describe_passes(editor, image)},
        {"size", QJsonObject{{"width", image.width}, {"height", image.height}}}, {"native", size},
        {"input_space", kInputSpaces[static_cast<std::size_t>(image.input_space)]},
        {"alpha", kAlphas[static_cast<std::size_t>(image.alpha)]},
        {"interpretation", text(image.interpretation)}, {"status", text(item.status)}, {"message", text(item.message)},
        {"video", video}, {"sequence", describe_sequence(image)}, {"audio", audio}, {"scene", describe_scene(image)},
        {"splat", describe_splat(image)}, {"alembic", QJsonValue()}, {"defects", describe_defects(editor, image)}});
  }
  return {{"media", media}, {"truncated", native.truncated}, {"state", state(native.state)}};
}

QJsonObject scan_media_defects(EditorServices& editor, const QJsonObject& params) {
  const auto& document = editor.session.document();
  std::vector<PropertyTargetRefusal> unknown;
  std::vector<const ImageIntent*> images;
  for (const auto& target : ids(params, "targets", kMediaTargets)) {
    const auto* image = is_uuid_v7(target) ? document.raster.find_image(Uuid(target)) : nullptr;
    if (image) images.push_back(image);
    else unknown.push_back({target, {}, "not_found"});
  }
  if (!unknown.empty())
    return refusal(editor.automation.state(), {"refused_targets", "A target is not an image object; nothing was scanned"}, unknown);
  double scanned = 0;
  QJsonArray media;
  for (const auto* image : images) {
    try {
      scanned += static_cast<double>(scan_image_defects(*image, {}));
    } catch (const std::exception& error) {
      return {{"status", "failed"}, {"code", "operation_failed"}, {"message", QString::fromUtf8(error.what())}};
    }
    media.append(QJsonObject{{"id", text(image->id.text())}, {"defects", describe_defects(editor, *image)}});
  }
  return {{"status", "completed"}, {"scanned", scanned}, {"media", media}, {"state", state(editor.automation.state())}};
}

struct MediaJobs::Impl final {
  struct Job final {
    QString id, kind;  // place | render_passes | import | relink | update
    AutomationState source;
    MediaPlaceRequest place;
    MediaEditRequest edit;
    QJsonArray files;
    bool photoshop{}, alembic{}, cancelled{};  // alembic: Import Alembic (import) or ABC Reference relink/update
    QJsonObject result;
    qint64 finished{-1};
#ifdef VECTO_LINKED_IMAGES
    std::atomic<bool> done{};
    std::optional<ui::windows::PreparedSvgImport> artwork;
    std::vector<std::pair<Uuid, AlembicReferenceIntent>> alembic_sources;  // place: one entry with an empty ID
    std::string error;
    ui::windows::ImageLinkJob link;
    std::jthread worker;  // last: joins before the members it writes are destroyed
#endif
  };
  EditorServices& editor;
  std::function<void()> changed;
  QElapsedTimer clock;
  std::map<QString, std::shared_ptr<Job>> jobs;
  std::shared_ptr<Job> active;
  Impl(EditorServices& services, std::function<void()> callback) : editor(services), changed(std::move(callback)) {
    clock.start();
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
    if (found == jobs.end()) throw Error("result_unavailable", "Media job is unknown or its 600-second retention expired");
    return found->second;
  }
#ifdef VECTO_LINKED_IMAGES
  // The SVG/Photoshop worker: only the named file is read. SVG that links other files is refused first.
  static void prepare_artwork(Job& job, std::filesystem::path file) {
    try {
      if (!job.photoshop) {
        std::ifstream input(file, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (!input.good() && !input.eof()) throw std::runtime_error("SVG could not be read");
        if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0x1f && static_cast<unsigned char>(bytes[1]) == 0x8b)
          throw Error("unsupported_content", "Compressed SVG is not accepted; place the uncompressed .svg");
        if (svg_links_external_files(bytes))
          throw Error("unsupported_content", "SVG links files outside itself; embed them as data: URIs or place them separately");
      }
      job.artwork = ui::windows::prepare_svg_import(path_text(file), {},
          job.place.name ? QString::fromStdString(*job.place.name) : QString());
    } catch (const Error& error) {
      job.error = error.code.toStdString() + "\n" + error.what();
    } catch (const std::exception& error) {
      job.error = std::string("operation_failed\n") + error.what();
    }
    job.done.store(true, std::memory_order_release);
  }
  // The Alembic worker (AlembicControls::start): read each named archive's cameras; one read per file.
  static void prepare_alembic(Job& job, std::stop_token stop) {
    try {
#ifdef VECTO_ALEMBIC
      std::map<std::string, std::shared_ptr<const AlembicSource>> read;
      for (auto& [id, intent] : job.alembic_sources) {
        auto& source = read[intent.locator];
        if (!source) source = alembic::read_cameras(utf8_path(intent.locator), stop);
        if (stop.stop_requested()) throw std::runtime_error("Alembic import cancelled");
        intent.source = source; intent.fingerprint = source->fingerprint;
      }
#else
      (void)stop;
      throw std::runtime_error("Alembic import is unavailable in this build");
#endif
    } catch (const std::exception& error) {
      job.error = std::string("operation_failed\n") + error.what();
    }
    job.done.store(true, std::memory_order_release);
  }
  QJsonObject commit(Job& job, std::optional<ui::windows::ImageJobResult>& prepared) {
    if (editor.automation.busy()) return failed("busy", "The desktop entered an edit while the media was prepared");
    if (editor.automation.state() != job.source)
      return failed("stale_context", "The document, history, selection or editing context changed during preparation");
    if (job.alembic) {
      if (job.kind == "import")
        return job_result(hierarchy_receipt(
            editor.automation.place_alembic(job.source, job.place, std::move(job.alembic_sources.front().second)), editor));
      return job_result(edit_receipt(editor.automation.edit_alembic(job.source, job.edit, std::move(job.alembic_sources)),
                                     editor));
    }
    if (job.kind == "import") {
      auto receipt = job_result(hierarchy_receipt(editor.automation.import_media(job.source, job.place, job.artwork->artwork,
                                                                                 job.photoshop), editor));
      if (receipt.value("status").toString() != QStringLiteral("completed")) return receipt;
      for (auto& [key, pixels] : job.artwork->images) editor.images.publish_image(key, std::move(pixels));
      QString notes = job.artwork->psd ? ui::windows::photoshop_notes(*job.artwork->psd) : QString();
      if (!job.artwork->psd && (job.artwork->artwork.rasterized_scopes || job.artwork->artwork.outlined_texts))
        notes = QStringLiteral("%1 unsupported object/group scopes were embedded as PNG.\n%2 text objects were converted to editable outlines.")
            .arg(job.artwork->artwork.rasterized_scopes).arg(job.artwork->artwork.outlined_texts);
      receipt["notes"] = notes;
      return receipt;
    }
    // Detected render passes (PASS-001). Publication is disposable: pixels are keyed by content,
    // ready when the group evaluates.
    for (auto& item : prepared->pass_images)
      if (item.pixels) editor.images.publish_image(image_content_key(item.intent), item.pixels);
    // API-035: a glTF scene may read buffers and textures in its own folder (or below), nothing outside it.
    for (const auto& item : prepared->images)
      if (item.intent.gltf_source &&
          !gltf_dependencies_contained(utf8_path(item.intent.locator), item.intent.gltf_source->dependencies))
        return failed("unsupported_content", "The glTF scene reads files outside its own folder; move its buffers and "
                                             "textures beside it or below it");
    std::vector<ImageIntent> intents;
    for (auto& item : prepared->images) {
      // Place fits each still/video to its decoded pixel size, as File › Place does.
      if (job.kind == "place" && !item.intent.gltf && !is_editorial_audio(item.intent) && item.pixels &&
          item.pixels->width && item.pixels->height) {
        item.intent.width = item.pixels->width; item.intent.height = item.pixels->height;
      }
      if (item.pixels) editor.images.publish_image(image_content_key(item.intent), item.pixels);
      intents.push_back(std::move(item.intent));
    }
    intents.insert(intents.end(), std::make_move_iterator(prepared->undecoded.begin()),
                   std::make_move_iterator(prepared->undecoded.end()));
    if (job.kind == "place")
      return job_result(hierarchy_receipt(editor.automation.place_media(job.source, job.place, std::move(intents),
                                                                         std::move(prepared->render_passes)), editor));
    const auto receipt = editor.automation.edit_media(job.source, job.edit, std::move(intents));
    if (receipt.committed && prepared->owned_sources) prepared->owned_sources->retain();
    return job_result(edit_receipt(receipt, editor));
  }
#endif
  void tick() {
    purge();
#ifdef VECTO_LINKED_IMAGES
    if (!active) return;
    const auto job = active;
    std::optional<ui::windows::ImageJobResult> prepared;
    if (job->kind == "import" || job->alembic) {
      if (!job->done.load(std::memory_order_acquire)) return;
      job->worker.join();
    } else if (!(prepared = job->link.take())) {
      return;
    }
    active.reset();
    std::string error = prepared ? prepared->error : job->error;
    if (job->cancelled || (prepared && prepared->cancelled)) job->result = {{"status", "cancelled"}, {"committed", false}};
    else if (!error.empty()) {
      const auto split = error.find('\n');
      const bool coded = (job->kind == "import" || job->alembic) && split != std::string::npos;
      job->result = failed(coded ? text(error.substr(0, split)) : QStringLiteral("operation_failed"),
                           text(coded ? error.substr(split + 1) : error));
    } else {
      try { job->result = commit(*job, prepared); }
      catch (const ResourceLimit& limit) { job->result = failed("limit_exceeded", QString::fromUtf8(limit.what())); }
      catch (const std::exception& failure) { job->result = failed("operation_failed", QString::fromUtf8(failure.what())); }
    }
    job->artwork.reset();
    job->alembic_sources.clear();
    job->finished = clock.elapsed();
    if (job->result.value("committed").toBool() && changed) changed();
#endif
  }
};

MediaJobs::MediaJobs(EditorServices& editor, std::function<void()> changed)
    : impl_(std::make_unique<Impl>(editor, std::move(changed))) {}
MediaJobs::~MediaJobs() = default;
void MediaJobs::tick() { impl_->tick(); }
bool MediaJobs::owns(const QString& id) { impl_->purge(); return impl_->jobs.contains(id); }

QJsonObject MediaJobs::submit(const QString& method, const QJsonObject& params) {
  auto& self = *impl_;
  auto& editor = self.editor;
  const auto expected = state(object(params, "expected"), editor.automation.state());
  if (method == "media_reset_size") {
    MediaEditRequest request{MediaEditKind::reset_native_size, ids(params, "targets", kMediaTargets), {}};
    return edit_receipt(editor.automation.edit_media(expected, request), editor);
  }
  if (method == "media_single_pass") return single_pass(editor, expected, params);
  self.tick();
  auto job = std::make_shared<Impl::Job>();
  MediaPlan plan;
  if (method == "media_place") {
    job->place.context = creation_context(params, 0);
    const auto files = params.value("files");
    if (!files.isArray() || files.toArray().isEmpty()) throw Error("invalid_request", "files must list absolute paths");
    if (files.toArray().size() > static_cast<qsizetype>(kMediaFiles)) throw Error("limit_exceeded", "Place 1 to 16 files per call");
    for (const auto& file : files.toArray()) job->place.files.push_back(path_of(file));
    job->place.reference = params.value("reference").toBool();
    if (params.contains("name") && !params.value("name").isNull())
      job->place.name = string(params, "name", static_cast<int>(kObjectNameBytes)).toStdString();
    plan = editor.automation.plan_media_place(expected, job->place);
    if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
    const auto front = plan.kinds.front();
    job->alembic = front == MediaFileKind::alembic;
    job->kind = front == MediaFileKind::svg || front == MediaFileKind::photoshop || job->alembic ? "import" : "place";
    job->photoshop = front == MediaFileKind::photoshop;
    for (const auto& file : job->place.files) job->files.append(path_text(file));
  } else if (method == "media_interpret") {
    // The inspector's Interpretation and Alpha: the targets re-decode from their accepted source.
    const auto choice = [&](const char* key, const auto& names, auto& out) {
      if (!params.contains(key) || params.value(key).isNull()) return;
      const auto name = string(params, key);
      const auto found = std::ranges::find_if(names, [&](const char* n) { return name == QLatin1String(n); });
      if (found == names.end()) throw Error("invalid_request", "Unknown input_space or alpha value");
      out = static_cast<std::remove_cvref_t<decltype(*out)>>(found - names.begin());
    };
    job->edit.kind = MediaEditKind::interpret;
    job->edit.targets = ids(params, "targets", kMediaTargets);
    choice("input_space", kInputSpaces, job->edit.input_space);
    choice("alpha", kAlphas, job->edit.alpha);
    if (params.contains("pass_name") && !params.value("pass_name").isNull())
      job->edit.pass = string(params, "pass_name", 255).toStdString();
    if (params.contains("sequence_rate") && !params.value("sequence_rate").isNull())
      job->edit.sequence_rate = params.value("sequence_rate").toDouble();
    if (params.contains("missing_frames") && !params.value("missing_frames").isNull()) {
      const auto name = string(params, "missing_frames").toStdString();
      const auto found = std::ranges::find(kImageSequenceMissingNames, name);
      if (found == kImageSequenceMissingNames.end()) throw Error("invalid_request", "missing_frames is hold, transparent or error");
      job->edit.sequence_missing = static_cast<ImageSequenceMissing>(found - kImageSequenceMissingNames.begin());
    }
    plan = editor.automation.plan_media_edit(expected, job->edit);
    if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
#ifdef VECTO_LINKED_IMAGES
    // A pass must be stored in each target's file, as the inspector's Pass list offers.
    if (job->edit.pass) {
      std::vector<PropertyTargetRefusal> missing;
      for (const auto& id : plan.targets) {
        const auto passes = render_passes_of(editor.session.document(), *editor.session.document().raster.find_image(id));
        if (std::ranges::none_of(passes, [&](const auto& pass) { return pass.name == *job->edit.pass; }))
          missing.push_back({id.text(), {}, "not_applicable"});
      }
      if (!missing.empty())
        return refusal(plan.state, {"refused_targets", "pass_name is not stored in every target's EXR file; nothing changed"}, missing);
    }
#endif
    job->kind = "interpret";
  } else if (method == "media_single_frame") {
    // Single Frame: each target sequence, or sequence image of a target group, becomes a still of
    // the frame at the playhead. Hidden passes read the file only and decode once shown.
    job->edit.kind = MediaEditKind::single_frame;
    {
      const auto& document = editor.session.document();
      std::vector<Uuid> nodes;
      std::vector<PropertyTargetRefusal> unknown;
      for (const auto& target : ids(params, "targets", kMediaTargets)) {
        if (is_uuid_v7(target) && document.node_kind(Uuid(target))) nodes.emplace_back(target);
        else unknown.push_back({target, {}, "not_found"});
      }
      if (!unknown.empty()) return refusal(editor.automation.state(), {"refused_targets", "A target does not exist; nothing changed"}, unknown);
      for (const auto& image : ui::windows::selected_sequence_images(document, nodes)) job->edit.targets.push_back(image.id.text());
      if (job->edit.targets.empty())
        return refusal(editor.automation.state(), {"not_applicable", "Single Frame takes image sequences or groups of them"}, {});
    }
    plan = editor.automation.plan_media_edit(expected, job->edit);
    if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
    job->kind = "single_frame";
  } else {
    const auto kind = string(params, "kind");
    if (kind != "relink" && kind != "update") throw Error("invalid_request", "kind is relink or update");
    job->edit.kind = kind == "relink" ? MediaEditKind::relink : MediaEditKind::update;
    job->edit.targets = ids(params, "targets", kMediaTargets);
    if (job->edit.kind == MediaEditKind::relink) job->edit.file = path_of(params.value("path"));
    else if (params.contains("path") && !params.value("path").isNull()) throw Error("invalid_request", "update takes no path");
    plan = editor.automation.plan_media_edit(expected, job->edit);
    if (plan.refusal) return refusal(plan.state, *plan.refusal, plan.refused);
    job->kind = kind;
    job->alembic = plan.alembic;
    if (job->edit.kind == MediaEditKind::relink) job->files.append(path_text(job->edit.file));
  }
  QJsonArray kinds;
  for (const auto kind : plan.kinds) kinds.append(kFileKinds[static_cast<std::size_t>(kind)]);
  if (params.value("dry_run").toBool())
    return {{"status", "completed"}, {"committed", false}, {"dry_run", true}, {"kind", job->kind}, {"kinds", kinds},
            {"files", job->files}, {"state", state(plan.state)}};
#ifdef VECTO_LINKED_IMAGES
  if (self.active) return refusal(plan.state, {"busy", "Another media job is preparing; wait for it or cancel it"});
  self.purge();
  job->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  job->source = plan.state;
  if (job->alembic) {
    // Import Alembic reads the named file; Reload/Relink each reference's (current or new) source.
    if (job->kind == "import") {
      AlembicReferenceIntent intent;
      const auto locator = job->place.files.front().u8string();
      intent.locator.assign(locator.begin(), locator.end());
      job->alembic_sources.emplace_back(Uuid{}, std::move(intent));
    } else {
      const auto locator = job->edit.file.u8string();
      for (const auto& id : plan.targets) {
        auto intent = *editor.session.document().find_group(id)->alembic;
        if (job->edit.kind == MediaEditKind::relink) intent.locator.assign(locator.begin(), locator.end());
        intent.source.reset();
        job->alembic_sources.emplace_back(id, std::move(intent));
      }
    }
    job->worker = std::jthread([raw = job.get()](std::stop_token stop) { Impl::prepare_alembic(*raw, stop); });
  } else if (job->kind == "import") {
    job->worker = std::jthread([raw = job.get(), file = job->place.files.front()] { Impl::prepare_artwork(*raw, file); });
  } else {
    std::vector<ImageIntent> requests;
    std::vector<Uuid> undecoded;  // Hidden passes of a Single Frame.
    if (job->kind == "place") {
      for (const auto& file : job->place.files) {
        ImageIntent image;
        const auto absolute = file.u8string();
        image.locator.assign(absolute.begin(), absolute.end());
        const auto name = file.filename().u8string();
        image.name = job->place.name ? *job->place.name : std::string(name.begin(), name.end());
        requests.push_back(std::move(image));
      }
    } else {
      const auto locator = job->edit.file.u8string();
      for (const auto& id : plan.targets) {
        auto image = *editor.session.document().raster.find_image(id);
        if (job->edit.kind == MediaEditKind::relink) { image.locator.assign(locator.begin(), locator.end()); image.original.reset(); }
        if (job->edit.input_space) image.input_space = *job->edit.input_space;
        if (job->edit.alpha) image.alpha = *job->edit.alpha;
        if (job->edit.pass) image.pass = *job->edit.pass;
#ifdef VECTO_LINKED_IMAGES
        if (job->edit.sequence_missing) image.video->editorial->sequence->missing = *job->edit.sequence_missing;
        if (job->edit.sequence_rate) application::set_image_sequence_rate(image, *job->edit.sequence_rate);
        if (job->edit.kind == MediaEditKind::single_frame) {
          const auto& document = editor.session.document();
          if (image_pass_deferred(document, image)) undecoded.push_back(image.id);
          image = ui::windows::image_sequence_still_at(document, std::move(image),
                                                    editor.timeline.current_frame() / document.timeline().fps);
        }
#endif
        requests.push_back(std::move(image));
      }
    }
    // Interpretation re-decodes the accepted source; a changed file still needs Update Image. Place
    // (not Place Reference) builds a multichannel EXR with light passes as a Render Passes group.
    const auto resources = job->kind == "relink"
        ? ui::windows::path_media_resources(editor.session.document(), plan.targets) : ui::windows::MediaResourceRequest{};
    job->link.start(std::move(requests), job->kind != "interpret", {}, job->kind == "place" && !job->place.reference, resources, {},
                    editor.session.document().timeline().fps, std::move(undecoded));
  }
  self.jobs.emplace(job->id, job);
  self.active = job;
  return {{"status", "completed"}, {"committed", false}, {"job_id", job->id}, {"kind", job->kind}, {"kinds", kinds},
          {"files", job->files}, {"state", state(plan.state)}};
#else
  return refusal(plan.state, {"unsupported_format", "Media preparation is unavailable in this build"});
#endif
}

QJsonObject MediaJobs::get(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  QJsonObject result;
  if (job->finished >= 0) result = job->result;
  else result = {{"status", "running"}, {"state", state(job->source)}};
  result["job_id"] = id;
  result["job_kind"] = "media";
  result["kind"] = job->kind;
  result["files"] = job->files;
  result["progress"] = QJsonObject{{"phase", job->finished >= 0 ? "finished" : "preparing"}};
  result["expires_in_seconds"] = job->finished < 0 ? QJsonValue::Null
      : QJsonValue(std::max<qint64>(0, (kRetentionMs - (self.clock.elapsed() - job->finished)) / 1000));
  return result;
}

QJsonObject MediaJobs::cancel(const QString& id) {
  auto& self = *impl_;
  const auto job = self.find(id);
  if (job->finished < 0) {
    job->cancelled = true;
#ifdef VECTO_LINKED_IMAGES
    job->link.cancel();  // SVG/Photoshop parsing has no stop point: the result is discarded when it ends
    job->worker.request_stop();  // the Alembic reader stops at its next check
#endif
  }
  return {{"status", "completed"}, {"committed", false}, {"target", get(id)}};
}
}  // namespace vecto_desktop::automation
