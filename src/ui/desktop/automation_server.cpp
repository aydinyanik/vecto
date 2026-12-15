#ifdef VECTO_SCREEN_RECORDING
#include "../windows/recording_panel.hpp"
#endif
#include "../windows/crash_reporter.hpp"
#include "automation_server.hpp"
#include "automation_documents.hpp"
#include "automation_protocol.hpp"
#include "automation_query.hpp"
#include "automation_catalog.hpp"
#include "automation_objects.hpp"
#include "automation_storyboard_html.hpp"
#include "automation_storyboard_voice.hpp"
#include "automation_storyboard_print.hpp"
#include "automation_separations.hpp"
#include "automation_tool_settings.hpp"
#include "automation_deformers.hpp"
#include "automation_fields.hpp"
#include "automation_paths.hpp"
#include "automation_strokes.hpp"
#include "automation_text.hpp"
#include "automation_appearance.hpp"
#include "automation_effect_profiles.hpp"
#include "automation_effects.hpp"
#include "automation_timeline.hpp"
#include "automation_generators.hpp"
#include "automation_hierarchy.hpp"
#include "automation_references.hpp"
#include "automation_properties.hpp"
#include "automation_custom_interface.hpp"
#include "automation_preset_inputs.hpp"
#include "automation_preview.hpp"
#include "automation_output.hpp"
#include "print_controller.hpp"
#include <QtWidgets/QWidget>
#include "automation_export.hpp"
#include "automation_media.hpp"
#include "automation_libraries.hpp"
#include "automation_swatches.hpp"
#include "automation_data_sources.hpp"
#include "automation_materials.hpp"
#include "automation_graphs.hpp"
#include "automation_paint.hpp"
#include "automation_drawings.hpp"
#include "automation_motion.hpp"
#include "automation_editorial.hpp"
#include "automation_spatial.hpp"
#include "automation_bones.hpp"
#include "automation_constraints.hpp"
#include "automation_characters.hpp"
#include "vecto/core/automation_characters.hpp"
#include "automation_retarget.hpp"
#include "vecto/core/automation_retarget.hpp"
#include "automation_particles.hpp"
#include "automation_audio.hpp"
#include "automation_color.hpp"
#include "automation_dimensions.hpp"
#include "automation_physics.hpp"
#include "automation_depth_ai.hpp"
#include "automation_fx_bake.hpp"
#include "automation_particle_cache.hpp"
#include "automation_layer_3d_export.hpp"
#include "automation_lens_flare.hpp"
#include "automation_fx_graph.hpp"
#include "automation_content_fill.hpp"
#include "automation_splat_points.hpp"
#include "automation_tracking.hpp"
#include "vecto/core/automation_deformers.hpp"
#include "vecto/core/automation_fields.hpp"
#include "vecto/core/automation_paths.hpp"
#include "vecto/core/automation_strokes.hpp"
#include "vecto/core/automation_text.hpp"
#include "vecto/core/automation_appearance.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/automation_timeline.hpp"
#include "vecto/core/automation_output.hpp"
#include "vecto/core/automation_media.hpp"
#include "vecto/core/automation_splat_points.hpp"
#include "vecto/core/automation_graphs.hpp"
#include "vecto/core/automation_paint.hpp"
#include "vecto/core/automation_drawings.hpp"
#include "vecto/core/automation_motion.hpp"
#include "vecto/core/automation_editorial.hpp"
#include "vecto/core/automation_spatial.hpp"
#include "vecto/core/automation_bones.hpp"
#include "vecto/core/automation_dimensions.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "vecto/core/automation_particles.hpp"
#include "vecto/core/automation_audio.hpp"
#include "vecto/core/automation_physics.hpp"
#include "vecto/core/automation_tracking.hpp"
#include "vecto/core/automation_tracking_solve.hpp"
#include "vecto/core/automation_libraries.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/resource_budget.hpp"
#include "desktop_shell.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointer>
#include <QtCore/QRandomGenerator>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtCore/QUuid>
#include <QtCore/QtEndian>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>
#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace vecto_desktop {
namespace {
using namespace automation;
constexpr qsizetype request_limit = 1024 * 1024, response_limit = 4 * 1024 * 1024;
constexpr qint64 retention_ms = 30 * 60 * 1000;
QString random_hex() {
  QByteArray bytes(32, Qt::Uninitialized);
  for (qsizetype i = 0; i < bytes.size(); i += 4) {
    const auto n = QRandomGenerator::system()->generate();
    qToBigEndian(n, bytes.data() + i);
  }
  return QString::fromLatin1(bytes.toHex());
}
QString private_directory() {
#ifdef _WIN32
  const auto base = qEnvironmentVariable("LOCALAPPDATA");
#elif defined(__APPLE__)
  const auto base = QDir::homePath() + "/Library/Caches";
#else
  // MCP launchers commonly retain HOME but intentionally omit XDG_RUNTIME_DIR.
  // Discovery must be identical in the desktop and a separately installed client.
  const auto base = QDir::homePath() + "/.cache";
#endif
  if (base.isEmpty()) throw Error("unavailable", "No user-private discovery location");
  const auto path = base + "/vecto/automation";
  if (!QDir().mkpath(path)) throw Error("unavailable", "Cannot create automation discovery directory");
#ifndef _WIN32
  struct stat info{};
  const auto native = QFile::encodeName(path);
  if (::lstat(native.constData(), &info) || !S_ISDIR(info.st_mode) || info.st_uid != ::geteuid() ||
      ::chmod(native.constData(), S_IRWXU))
    throw Error("unavailable", "Automation discovery directory is not owned by this user");
#endif
  return path;
}
// A launch that crashed or was killed never removes its record. Remove those of
// processes that have ended, with their socket, so clients only find running ones.
void remove_ended_records(const QString& directory) {
  const QDir folder(directory);
  for (const auto& name : folder.entryList({QStringLiteral("*.json")}, QDir::Files)) {
    QFile file(folder.filePath(name));
    if (file.size() > 4096 || !file.open(QIODevice::ReadOnly)) continue;
    const auto record = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    bool numeric = false;
    const int pid = record.value("pid").toString().toInt(&numeric);
    const auto written = QFileInfo(file).lastModified().toMSecsSinceEpoch();
    if (!numeric || pid <= 0 || vecto::ui::windows::process_running(pid, written)) continue;
    QFile::remove(folder.filePath(name));
    QFile::remove(folder.filePath(QFileInfo(name).completeBaseName() + ".sock"));
  }
}
QJsonObject failure(const QString& code, const QString& message) {
  return {{"error", QJsonObject{{"code", code}, {"message", message}}}};
}
bool mutation(const QString& method) {
  return method == "recording_control" || method == "material_edit" || method == "rectangle_batch" || method == "undo" || method == "redo" ||
      method == "preview" || method == "operation_cancel" || method == "job_cancel" || lifecycle_method(method) ||
      selection_method(method) || property_method(method) || object_method(method) || hierarchy_method(method) ||
      reference_method(method) || generator_method(method) || deformer_method(method) ||
      field_method(method) || path_method(method) || stroke_method(method) || text_method(method) ||
      appearance_method(method) || effect_method(method) || lens_flare_method(method) || fx_graph_method(method) || timeline_method(method) ||
      method == "output_edit" || method == "export" || media_method(method) || swatch_method(method) || data_source_method(method) ||
      library_method(method) || graph_method(method) || paint_method(method) || drawing_method(method) ||
      motion_method(method) || editorial_method(method) || scene_method(method) || rig_method(method) || character_method(method) || retarget_map_method(method) ||
      physics_method(method) || tracking_method(method) || particle_method(method) || audio_method(method) ||
      fx_bake_method(method) || particle_cache_method(method) || layer_3d_export_method(method) || depth_ai_method(method) || content_fill_method(method) || method == "color_edit" || dimension_method(method) ||
      splat_points_method(method);
}
}
struct AutomationServer::Impl final {
  struct Peer final {
    QPointer<QLocalSocket> socket;
    QByteArray input;
    bool authenticated{};
    int queued{};
  };
  struct Record final {
    QByteArray fingerprint;
    QJsonObject result;
    qint64 finished{-1};
  };
  struct Pending final {
    QString id, method;
    QJsonObject params;
    std::shared_ptr<Peer> peer;
    qint64 admitted{};
  };
  AutomationServer& owner;
  DesktopShell& shell;
  DocumentFiles& files;
  automation::PreviewJobs previews;
  automation::ExportJobs exports;
  automation::StoryboardHtmlJobs storyboard_html;
  automation::StoryboardVoiceJobs storyboard_voice;
  automation::MediaJobs media;
  automation::LibraryJobs libraries;
  automation::EditorialJobs editorial;
  automation::PhysicsJobs physics;
  automation::TrackingJobs tracking;
  automation::FxBakeAutomation fx_bakes;
  automation::ParticleCacheAutomation particle_caches;
  automation::Layer3DExportAutomation layer_3d_exports;
  automation::DepthAiAutomation depth_ai;
  automation::ContentFillJobs content_fills;
  automation::SplatPointJobs splat_points;
  QLocalServer listener;
  QTimer maintenance;
  QElapsedTimer clock;
  QString instance{QUuid::createUuid().toString(QUuid::WithoutBraces)}, secret{random_hex()}, discovery;
  std::map<QString, Record> records;
  std::deque<Pending> queue;
  int peers{}, authenticated{};
  bool scheduled{};

  Impl(AutomationServer& parent, DesktopShell& desktop, DocumentFiles& documents)
      : owner(parent), shell(desktop), files(documents), previews(desktop.editor()), exports(desktop.editor()), storyboard_html(desktop.editor()), storyboard_voice(desktop.editor()),
        media(desktop.editor(), [this] { shell.sync_panels({}); }),
        libraries(desktop.editor(), [this] { shell.sync_panels({}); }), editorial(desktop.editor(), [this] { shell.sync_panels({}); }),
        physics(desktop.editor(), [this] { shell.sync_panels({}); }), tracking(desktop.editor(), [this] { shell.sync_panels({}); }),
        fx_bakes(desktop.editor()), particle_caches(desktop.editor()), layer_3d_exports(desktop.editor()), depth_ai(desktop.editor()), content_fills(desktop.editor(), [this] { shell.sync_panels({}); }),
        splat_points(desktop.editor(), [this] { shell.sync_panels({}); }) {
    clock.start();
    const auto directory = private_directory();
    remove_ended_records(directory);
#ifdef _WIN32
    const auto endpoint = "vecto-" + instance;
#else
    const auto endpoint = directory + "/" + instance + ".sock";
#endif
    listener.setSocketOptions(QLocalServer::UserAccessOption);
    listener.setMaxPendingConnections(8);
    if (!listener.listen(endpoint)) throw Error("unavailable", "Cannot listen on the private automation endpoint");
    discovery = directory + "/" + instance + ".json";
    QSaveFile file(discovery);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner))
      throw Error("unavailable", "Cannot create private automation discovery record");
    const auto bytes = QJsonDocument(QJsonObject{{"protocol", 1}, {"instance", instance}, {"credential", secret},
        {"endpoint", listener.fullServerName()}, {"pid", QString::number(QCoreApplication::applicationPid())}}).toJson(QJsonDocument::Compact);
    if (file.write(bytes) != bytes.size() || !file.commit())
      throw Error("unavailable", "Cannot publish automation discovery record");
    QObject::connect(&listener, &QLocalServer::newConnection, &owner, [this] { accept(); });
    maintenance.setInterval(250);
    QObject::connect(&maintenance, &QTimer::timeout, &owner, [this] { purge(); previews.tick(); exports.tick(); storyboard_html.tick(); storyboard_voice.tick(); media.tick(); libraries.tick(); editorial.tick(); physics.tick(); tracking.tick(); fx_bakes.tick(); particle_caches.tick(); layer_3d_exports.tick(); depth_ai.tick(); content_fills.tick(); splat_points.tick(); });
    maintenance.start();
  }
  ~Impl() {
    maintenance.stop();
    for (auto* socket : listener.findChildren<QLocalSocket*>()) socket->disconnect(&owner);
    listener.close(); QFile::remove(discovery);
  }
  QString window() const { return QString::number(clock.elapsed() / 30000 + 1); }
  QJsonObject envelope(QJsonObject result) const {
    result["instance"] = instance; result["protocol"] = 1; result["admission_window"] = window();
    return result;
  }
  void send(Peer& peer, QJsonObject result) {
    if (!peer.socket) return;
    auto bytes = QJsonDocument(envelope(std::move(result))).toJson(QJsonDocument::Compact);
    if (bytes.size() > response_limit || peer.socket->bytesToWrite() + bytes.size() + 4 > response_limit + 4) {
      peer.socket->abort(); return;
    }
    QByteArray header(4, Qt::Uninitialized);
    qToBigEndian(static_cast<quint32>(bytes.size()), header.data());
    peer.socket->write(header); peer.socket->write(bytes);
  }
  void accept() {
    while (auto* socket = listener.nextPendingConnection()) {
      if (peers >= 8) { socket->abort(); socket->deleteLater(); continue; }
      ++peers;
      socket->setReadBufferSize(request_limit + 4);
      auto peer = std::make_shared<Peer>(); peer->socket = socket;
      QObject::connect(socket, &QLocalSocket::disconnected, &owner, [this, peer, socket] {
        --peers; if (peer->authenticated) --authenticated;
        peer->socket = nullptr; socket->deleteLater();
      });
      QObject::connect(socket, &QLocalSocket::readyRead, &owner, [this, peer] { receive(*peer, peer); });
      QTimer::singleShot(5000, &owner, [peer] { if (!peer->authenticated && peer->socket) peer->socket->abort(); });
    }
  }
  void receive(Peer& peer, const std::shared_ptr<Peer>& holder) {
    if (!peer.socket) return;
    peer.input += peer.socket->read(request_limit + 4 - peer.input.size());
    while (peer.input.size() >= 4 && peer.socket) {
      const auto size = qFromBigEndian<quint32>(peer.input.constData());
      if (!size || size > request_limit) { peer.socket->abort(); return; }
      if (peer.input.size() < 4 + size) return;
      const auto bytes = peer.input.mid(4, size); peer.input.remove(0, 4 + size);
      QJsonParseError parse;
      const auto json = QJsonDocument::fromJson(bytes, &parse);
      QJsonObject response;
      try {
        if (parse.error != QJsonParseError::NoError || !json.isObject()) throw Error("invalid_request", "Expected one UTF-8 JSON object");
        response = request(holder, json.object());
      } catch (const Error& e) { response = failure(e.code, QString::fromUtf8(e.what())); }
        catch (const std::exception& e) { response = failure("internal_error", QString::fromUtf8(e.what())); }
      send(peer, std::move(response));
    }
  }
  void purge() {
    const auto now = clock.elapsed();
    std::erase_if(records, [&](const auto& entry) { return entry.second.finished >= 0 && now - entry.second.finished >= retention_ms; });
  }
  void valid_id(const QString& id) const {
    const auto parts = id.split(':');
    bool ok{};
    const auto epoch = parts.size() == 3 ? parts[1].toULongLong(&ok) : 0;
    const auto current = window().toULongLong();
    if (parts.size() != 3 || parts[0] != instance || !ok || QString::number(epoch) != parts[1] ||
        parts[2].size() != 32 || std::any_of(parts[2].begin(), parts[2].end(), [](QChar c) {
          return !(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f');
        })) throw Error("invalid_operation_id", "Operation ID must bind this instance, admission window and 128 random bits");
    if (!epoch || epoch + 1 < current) throw Error("operation_expired", "Operation is outside its admission window and no receipt is retained");
    if (epoch > current) throw Error("invalid_operation_id", "Operation admission window is in the future");
  }
  QJsonObject lookup(const QString& id) {
    purge();
    const auto found = records.find(id);
    if (found != records.end()) return found->second.result;
    valid_id(id);
    return {{"operation_id", id}, {"status", "not_admitted"}, {"committed", QJsonValue::Null}};
  }
  QJsonObject request(const std::shared_ptr<Peer>& peer, const QJsonObject& input) {
    if (string(input, "credential") != secret || string(input, "instance") != instance)
      throw Error("unauthorized", "Invalid instance or credential");
    if (number(input, "protocol") != 1) throw Error("unsupported_protocol", "Native protocol version 1 is required");
    if (!peer->authenticated) {
      if (authenticated == 4) throw Error("busy", "Four automation clients are already attached");
      peer->authenticated = true; ++authenticated;
    }
    const auto method = string(input, "method");
    const auto params = object(input, "params");
    if (method == "hello") return {{"capabilities", QJsonArray{"rectangle_batch", "properties", "inspect", "preview", "guarded_history", "operation_recovery", "document_lifecycle", "document_backups", "project_storage", "query", "catalog", "changes", "selection", "property_describe", "property_edit", "custom_interface_describe", "custom_interface_edit", "transform_arrange", "object_edit", "artboard_edit", "storyboard_describe", "storyboard_pdf", "storyboard_html", "storyboard_voice", "tool_settings", "creation_catalog", "create", "hierarchy_move", "reference_describe", "reference_edit", "generator_catalog", "generator_describe", "generator_create", "generator_edit", "deformer_describe", "deformer_edit", "field_catalog", "field_create", "field_describe", "field_edit", "path_describe", "path_regions", "path_edit", "stroke_catalog", "stroke_describe", "stroke_edit", "text_catalog", "text_fonts", "text_describe", "text_edit", "appearance_describe", "appearance_edit", "effect_catalog", "style_describe", "effect_describe", "effect_profiles", "style_edit", "effect_edit", "lens_flare_describe", "lens_flare_edit", "fx_graph_describe", "fx_graph_edit", "lens_flare_presets", "lens_flare_preset_edit", "lens_flare_textures", "timeline_status", "timeline_describe", "timeline_transport", "timeline_settings", "timeline_key_edit", "timeline_track_edit", "output_describe", "output_edit", "output_separations", "export",
        "print_describe", "print_refresh", "print_prepare", "print_prepare_test", "print_prepare_preset", "print_preset", "print_preview", "print_submit", "print_status", "print_cancel", "print_report", "print_reprint",
        "recording_status", "recording_control", "preset_inputs_describe", "media_describe", "media_scan_defects", "media_place", "media_relink", "media_reset_size", "media_interpret", "media_single_pass", "media_single_frame", "splat_points", "swatch_describe", "swatch_edit", "data_source_describe", "data_source_cells", "data_source_values", "data_source_push", "data_source_hold", "data_source_add", "data_source_set", "data_source_remove", "data_source_reload", "data_source_collect", "material_describe", "material_edit",
        "depth_model_list", "depth_status", "depth_model_install", "depth_model_remove",
        "library_query", "library_save", "library_place", "library_tag", "graph_catalog", "graph_describe", "graph_edit", "paint_describe", "paint_create", "paint_edit", "mask_describe", "mask_edit", "drawing_describe", "drawing_create", "drawing_edit", "motion_catalog", "motion_describe", "motion_edit", "editorial_describe", "editorial_edit", "editorial_import", "editorial_export", "scene_describe", "scene_create", "scene_edit", "constraint_describe", "constraint_edit", "rig_describe", "rig_edit", "point_tag_describe", "point_tag_edit", "physics_describe", "physics_create", "physics_edit", "physics_bake", "tracking_describe", "tracking_samples", "tracking_edit", "tracking_track", "tracking_solve", "tracking_camera", "tracking_calibrate", "particle_describe", "particle_create", "particle_edit", "audio_catalog", "audio_describe", "audio_edit", "fx_bake_describe", "particle_cache_describe", "particle_cache_bake", "particle_cache_export", "particle_cache_clear", "layer_3d_export_describe", "layer_3d_export", "fx_bake", "fx_bake_clear", "paint_content_fill", "color_describe", "color_edit", "dimension_describe", "dimension_create", "dimension_attach", "selection_object_create", "bone_describe", "bone_edit", "pose_describe", "pose_edit", "library_apply_pose",
        "character_describe", "character_suggest", "character_edit", "retarget_map_describe", "retarget_map_edit"}},
        {"limits", QJsonObject{{"request_bytes", request_limit}, {"response_bytes", response_limit}, {"batch_steps", 32},
            {"clients", 4}, {"queued_per_client", 8}, {"queued_total", 32}, {"receipt_seconds", 1800},
            {"query_items", kQueryPageItems}, {"change_records", kChangeRecords},
            {"selection_targets", static_cast<int>(vecto::core::kSelectionTargets)},
            {"property_targets", static_cast<int>(vecto::core::kPropertyTargets)},
            {"property_edits", static_cast<int>(vecto::core::kPropertyEdits)},
            {"property_names", static_cast<int>(vecto::core::kPropertyNames)},
            {"property_descriptions", static_cast<int>(vecto::core::kPropertyDescriptions)},
            {"arrange_targets", static_cast<int>(vecto::core::kSelectionTargets)},
            {"object_targets", static_cast<int>(vecto::core::kObjectTargets)},
            {"name_bytes", static_cast<int>(vecto::core::kObjectNameBytes)},
            {"duplicate_mapping", static_cast<int>(vecto::core::kDuplicateMapping)},
            {"artboard_size", vecto::core::kArtboardMaximumSize},
            {"creation_references", static_cast<int>(vecto::core::kCreationReferences)},
            {"hierarchy_targets", static_cast<int>(vecto::core::kHierarchyTargets)},
            {"placements", static_cast<int>(vecto::core::kPlacementReceipt)},
            {"reference_targets", static_cast<int>(vecto::core::kReferenceTargets)},
            {"reference_properties", static_cast<int>(vecto::core::kReferenceProperties)},
            {"reference_overrides", static_cast<int>(vecto::core::kReferenceOverrides)},
            {"reference_overridable", static_cast<int>(vecto::core::kReferenceOverridable)},
            {"generator_targets", static_cast<int>(vecto::core::kGeneratorTargets)},
            {"generator_children", static_cast<int>(vecto::core::kGeneratorChildren)},
            {"deformer_targets", static_cast<int>(vecto::core::kDeformerEditTargets)},
            {"deformer_knots", static_cast<int>(vecto::core::kDeformerKnotEdits)},
            {"deformer_remap_points", static_cast<int>(vecto::core::kDeformerRemapPoints)},
            {"field_targets", static_cast<int>(vecto::core::kFieldTargets)},
            {"field_layers", static_cast<int>(vecto::core::kFieldLayers)},
            {"field_effectors", static_cast<int>(vecto::core::kFieldEffectors)},
            {"field_profile_points", static_cast<int>(vecto::core::kFieldProfilePoints)},
            {"path_targets", static_cast<int>(vecto::core::kPathTargets)},
            {"path_anchors", static_cast<int>(vecto::core::kPathAnchors)},
            {"path_described_anchors", static_cast<int>(vecto::core::kPathDescribedAnchors)},
            {"shape_builder_sources", static_cast<int>(vecto::core::kMaxShapeBuilderOperands)},
            {"shape_builder_regions", static_cast<int>(vecto::core::kMaxShapeBuilderGestureRegions)},
            {"stroke_samples", static_cast<int>(vecto::core::kStrokeSamples)},
            {"stroke_targets", static_cast<int>(vecto::core::kStrokeTargets)},
            {"stroke_pressure_knots", static_cast<int>(vecto::core::kStrokePressureKnots)},
            {"stroke_described_knots", static_cast<int>(vecto::core::kStrokeDescribedKnots)},
            {"stroke_settings", static_cast<int>(vecto::core::kStrokeSettings)},
            {"text_content_bytes", static_cast<int>(vecto::core::kTextContentBytes)},
            {"text_targets", static_cast<int>(vecto::core::kTextTargets)},
            {"text_described_bytes", static_cast<int>(vecto::core::kTextDescribedBytes)},
            {"text_described_spans", static_cast<int>(vecto::core::kTextDescribedSpans)},
            {"text_style_edits", static_cast<int>(vecto::core::kTextStyleEdits)},
            {"text_font_page", static_cast<int>(vecto::core::kTextFontPage)},
            {"appearance_targets", static_cast<int>(vecto::core::kAppearanceTargets)},
            {"appearance_entries", static_cast<int>(vecto::core::kAppearanceEntries)},
            {"appearance_stops", static_cast<int>(vecto::core::kAppearanceStops)},
            {"appearance_described_stops", static_cast<int>(vecto::core::kAppearanceDescribedStops)},
            {"appearance_material_edits", static_cast<int>(vecto::core::kAppearanceMaterialEdits)},
            {"appearance_dash_values", static_cast<int>(vecto::core::kAppearanceDashValues)},
            {"appearance_described_tracks", static_cast<int>(vecto::core::kAppearanceDescribedTracks)},
            {"effect_targets", static_cast<int>(vecto::core::kEffectTargets)},
            {"effect_described_tags", static_cast<int>(vecto::core::kEffectDescribedTags)},
            {"effect_described_effects", static_cast<int>(vecto::core::kEffectDescribedEffects)},
            {"effect_references", static_cast<int>(vecto::core::kEffectReferences)},
            {"effect_parameter_edits", static_cast<int>(vecto::core::kEffectParameterEdits)},
            {"effect_catalog_kinds", static_cast<int>(vecto::core::kEffectCatalogKinds)},
            {"timeline_targets", static_cast<int>(vecto::core::kTimelineTargets)},
            {"timeline_described_tracks", static_cast<int>(vecto::core::kTimelineDescribedTracks)},
            {"timeline_described_keys", static_cast<int>(vecto::core::kTimelineDescribedKeys)},
            {"timeline_key_values", static_cast<int>(vecto::core::kTimelineKeyValues)},
            {"timeline_key_refs", static_cast<int>(vecto::core::kTimelineKeyRefs)},
            {"timeline_tracks", static_cast<int>(vecto::core::kTimelineTracks)},
            {"output_artboards", static_cast<int>(vecto::core::kOutputArtboards)},
            {"export_max_edge", static_cast<int>(vecto::core::kOutputExportMaxEdge)},
            {"export_frames", static_cast<int>(vecto::core::kOutputExportFrames)},
            {"export_jobs", static_cast<int>(vecto::core::kOutputExportJobs)}, {"export_retention_seconds", 600},
            {"media_files", static_cast<int>(vecto::core::kMediaFiles)},
            {"media_targets", static_cast<int>(vecto::core::kMediaTargets)},
            {"media_source_bytes", static_cast<double>(vecto::core::image_limits::source_bytes)},
            {"media_svg_bytes", static_cast<double>(vecto::core::kMediaSvgBytes)},
            {"media_scene_bytes", static_cast<double>(vecto::core::kMediaSceneBytes)},
            {"media_alembic_bytes", static_cast<double>(vecto::core::kMediaAlembicBytes)},
            {"media_decoded_bytes", static_cast<double>(vecto::core::image_limits::decoded_budget())},
            {"media_dimension", static_cast<int>(vecto::core::image_limits::dimension)},
            {"media_jobs", 8}, {"media_retention_seconds", 600},
            {"splat_point_indices", static_cast<int>(vecto::core::kSplatPointIndices)},
            {"splat_mesh_jobs", 1}, {"splat_mesh_retention_seconds", 600},
            {"swatch_targets", static_cast<int>(vecto::core::kSwatchTargets)},
            {"swatch_described", static_cast<int>(vecto::core::kSwatchDescribed)},
            {"swatch_stops", static_cast<int>(vecto::core::kSwatchStops)},
            {"swatch_ase_bytes", static_cast<double>(vecto::core::kSwatchAseBytes)},
            {"library_page", 200}, {"library_roots", static_cast<int>(vecto::core::kLibraryRoots)},
            {"library_tags", 32}, {"library_jobs", 8}, {"library_retention_seconds", 600},
            {"graph_targets", static_cast<int>(vecto::core::kGraphTargets)},
            {"graph_value_targets", static_cast<int>(vecto::core::kGraphValueTargets)},
            {"graph_described_graphs", static_cast<int>(vecto::core::kGraphDescribedGraphs)},
            {"graph_described_nodes", static_cast<int>(vecto::core::kGraphDescribedNodes)},
            {"graph_node_parameters", static_cast<int>(vecto::core::kGraphNodeParameters)},
            {"graph_connections", static_cast<int>(vecto::core::kGraphConnections)},
            {"graph_nodes", static_cast<int>(vecto::core::kGraphEditNodes)},
            {"graph_catalog_kinds", static_cast<int>(vecto::core::kGraphCatalogKinds)},
            {"paint_samples", static_cast<int>(vecto::core::kPaintSamples)}, {"paint_targets", static_cast<int>(vecto::core::kPaintTargets)},
            {"paint_selection_points", static_cast<int>(vecto::core::kPaintSelectionPoints)},
            {"paint_brush_radius", vecto::core::kPaintBrushRadius}, {"paint_fill_gap", vecto::core::kPaintFillGap},
            {"paint_described_fills", static_cast<int>(vecto::core::kPaintDescribedFills)},
            {"drawing_targets", static_cast<int>(vecto::core::kDrawingTargets)},
            {"drawing_described_drawings", static_cast<int>(vecto::core::kDrawingDescribedDrawings)},
            {"drawing_described_exposures", static_cast<int>(vecto::core::kDrawingDescribedExposures)},
            {"drawing_hold_frames", vecto::core::kDrawingHoldFrames},
            {"drawing_tween_spans", static_cast<int>(vecto::core::kDrawingTweenSpans)},
            {"motion_key_refs", static_cast<int>(vecto::core::kMotionKeyRefs)},
            {"motion_profile_edits", static_cast<int>(vecto::core::kMotionProfileEdits)},
            {"scene_targets", static_cast<int>(vecto::core::kSceneTargets)}, {"scene_artboards", static_cast<int>(vecto::core::kSceneArtboards)}, {"scene_described_items", static_cast<int>(vecto::core::kSceneDescribedItems)},
            {"constraint_targets", static_cast<int>(vecto::core::kConstraintTargets)}, {"constraint_add_targets", static_cast<int>(vecto::core::kConstraintAddTargets)}, {"constraint_described_tags", static_cast<int>(vecto::core::kConstraintDescribedTags)}, {"constraint_value_edits", static_cast<int>(vecto::core::kConstraintValueEdits)}, {"point_tag_anchors", static_cast<int>(vecto::core::kPointTagAnchors)}, {"bone_targets", static_cast<int>(vecto::core::kBoneTargets)}, {"dimension_targets", static_cast<int>(vecto::core::kDimensionTargets)}, {"dimension_points", static_cast<int>(vecto::core::kDimensionPoints)}, {"bone_tips", static_cast<int>(vecto::core::kBoneTips)}, {"bone_described", static_cast<int>(vecto::core::kBoneDescribed)}, {"bone_value_edits", static_cast<int>(vecto::core::kBoneValueEdits)}, {"pose_described_values", static_cast<int>(vecto::core::kPoseDescribedValues)},
            {"character_targets", static_cast<int>(vecto::core::kCharacterTargets)}, {"character_chains", static_cast<int>(vecto::core::kMaximumCharacterChains)}, {"character_chain_parts", static_cast<int>(vecto::core::kMaximumCharacterChainParts)}, {"retarget_maps_described", static_cast<int>(vecto::core::kRetargetMapsDescribed)},
            {"audio_targets", static_cast<int>(vecto::core::kAudioTargets)}, {"audio_described_clips", static_cast<int>(vecto::core::kAudioDescribedClips)},
            {"particle_targets", static_cast<int>(vecto::core::kParticleTargets)}, {"particle_described", static_cast<int>(vecto::core::kParticleDescribed)}, {"particle_gradient_stops", static_cast<int>(vecto::core::kParticleGradientStops)},
            {"physics_targets", static_cast<int>(vecto::core::kPhysicsTargets)}, {"physics_described", static_cast<int>(vecto::core::kPhysicsDescribed)}, {"physics_values", static_cast<int>(vecto::core::kPhysicsValues)}, {"physics_bake_frames", static_cast<int>(vecto::core::kPhysicsBakeFrames)}, {"physics_jobs", 1}, {"physics_retention_seconds", 600},
            {"tracking_trackers", static_cast<int>(vecto::core::kTrackingTrackers)}, {"tracking_described_tracks", static_cast<int>(vecto::core::kTrackingDescribedTracks)}, {"tracking_tracks", static_cast<int>(vecto::core::kTrackingTracks)}, {"tracking_values", static_cast<int>(vecto::core::kTrackingValues)}, {"tracking_sample_frames", static_cast<int>(vecto::core::kTrackingSampleFrames)}, {"tracking_run_frames", static_cast<int>(vecto::core::kTrackingRunFrames)}, {"tracking_jobs", 1}, {"tracking_solve_cameras", static_cast<int>(vecto::core::kTrackingSolveCameras)}, {"tracking_solve_landmarks", static_cast<int>(vecto::core::kTrackingSolveLandmarks)}, {"tracking_retention_seconds", 600},
            {"fx_bakers", static_cast<int>(vecto::core::kFxBakers)}, {"fx_bake_retention_seconds", 600},
            {"content_fill_jobs", 1}, {"content_fill_retention_seconds", 600}, {"content_fill_pixels", static_cast<qint64>(vecto::core::kMaximumContentFillPixels)},
            {"editorial_artboards", static_cast<int>(vecto::core::kEditorialArtboards)}, {"editorial_described_markers", static_cast<int>(vecto::core::kEditorialDescribedMarkers)}, {"editorial_described_clips", static_cast<int>(vecto::core::kEditorialDescribedClips)}, {"editorial_clip_edits", static_cast<int>(vecto::core::kEditorialClipEdits)}, {"editorial_otio_bytes", static_cast<qint64>(vecto::core::kEditorialOtioBytes)}}}};
    if (method == "creation_catalog") return automation::creation_catalog();
    if (method == "storyboard_describe") return automation::describe_storyboard(shell.editor(), params);
    if (method == "storyboard_pdf") return automation::storyboard_pdf(shell.editor(), params);
    if (method == "output_separations") return automation::output_separations(shell.editor(), params);
    if (method == "tool_settings") return automation::tool_settings(shell, params);
    if (method == "storyboard_html") return storyboard_html.submit(params);
    if (method == "storyboard_voice") return storyboard_voice.submit(params);
    if (method == "reference_describe") return automation::describe_references(shell.editor(), params);
    if (method == "generator_catalog") return automation::generator_catalog();
    if (method == "generator_describe") return automation::describe_generators(shell.editor(), params);
    if (method == "deformer_describe") return automation::describe_deformers(shell.editor(), params);
    if (method == "field_catalog") return automation::field_catalog();
    if (method == "field_describe") return automation::describe_fields(shell.editor(), params);
    if (method == "path_describe") return automation::describe_paths(shell.editor(), params);
    if (method == "path_regions") return automation::path_regions(shell.editor(), params);
    if (method == "stroke_catalog") return automation::stroke_catalog();
    if (method == "stroke_describe") return automation::describe_strokes(shell.editor(), params);
    if (method == "text_catalog") return automation::text_catalog();
    if (method == "text_fonts") return automation::text_fonts(shell.editor(), params);
    if (method == "text_describe") return automation::describe_text(shell.editor(), params);
    if (method == "appearance_describe") return automation::describe_appearance(shell.editor(), params);
    if (method == "effect_catalog") return automation::effect_catalog(params);
    if (method == "style_describe") return automation::describe_styles(shell.editor(), params, false);
    if (method == "effect_describe") return automation::describe_styles(shell.editor(), params, true);
    if (method == "effect_profiles") return automation::describe_effect_profiles(shell.editor(), params);
    if (method == "lens_flare_describe") return automation::describe_lens_flares(shell.editor(), params);  // LF-1
    if (method == "fx_graph_describe") return automation::describe_fx_graph(shell.editor(), params);  // FXG-1
    if (method == "lens_flare_presets") return automation::lens_flare_presets(params);  // LF-3
    if (method == "lens_flare_textures") return automation::lens_flare_textures();  // LF-5
    if (method == "timeline_status") return automation::timeline_status(shell.editor());
    if (method == "timeline_describe") return automation::describe_timeline(shell.editor(), params);
    if (method == "print_describe" || method == "print_refresh" || method == "print_prepare" ||
        method == "print_preview" || method == "print_submit" || method == "print_status" || method == "print_cancel" ||
        method == "print_report" || method == "print_reprint" || method == "print_prepare_test" ||
        method == "print_prepare_preset" || method == "print_preset") {
      auto* window = dynamic_cast<QWidget*>(&shell);
      if (!window) throw Error("unavailable", "Printing requires a desktop window");
      return print_controller(shell.editor(), *window).request(method.mid(6), params);
    }
    if (method == "output_describe") return automation::describe_output(shell.editor(), params);
    if (method == "media_describe") return automation::describe_media(shell.editor(), params);
    if (method == "media_scan_defects") return automation::scan_media_defects(shell.editor(), params);
    if (automation::splat_points_read(method, params)) return splat_points.read(params);
    if (method == "material_describe") return automation::describe_materials(shell.editor(), params);
    if (method == "swatch_describe") return automation::describe_swatches(shell.editor(), params);
    if (method == "data_source_describe") return automation::describe_data_sources(shell.editor(), params);
    if (method == "data_source_cells") return automation::data_source_cells(shell.editor(), params);
    if (method == "data_source_values") return automation::data_source_values(shell.editor(), params);
    if (method == "graph_catalog") return automation::graph_catalog(params);
    if (method == "graph_describe") return automation::describe_graphs(shell.editor(), params);
    if (method == "paint_describe" || method == "mask_describe") return automation::describe_paint(shell.editor(), params);
    if (method == "drawing_describe") return automation::describe_drawings(shell.editor(), params);
    if (method == "motion_catalog") return automation::motion_catalog();
    if (method == "motion_describe") return automation::describe_motion(shell.editor(), params);
    if (method == "editorial_describe") return automation::describe_editorial(shell.editor(), params);
    if (method == "scene_describe") return automation::describe_scene(shell.editor(), params);
    if (method == "constraint_describe") return automation::describe_constraints(shell.editor(), params);
    if (method == "rig_describe") return automation::describe_rigs(shell.editor(), params);
    if (method == "bone_describe") return automation::describe_bones(shell.editor(), params);
    if (method == "pose_describe") return automation::describe_poses(shell.editor(), params);
    if (method == "character_describe") return automation::describe_characters(shell.editor(), params);
    if (method == "character_suggest") return automation::suggest_characters(shell.editor(), params);
    if (method == "retarget_map_describe") return automation::describe_retarget_maps(shell.editor(), params);
    if (method == "point_tag_describe") return automation::describe_point_tags(shell.editor(), params);
    if (method == "physics_describe") return automation::describe_physics(shell.editor(), params);
    if (method == "particle_describe") return automation::describe_particles(shell.editor(), params);
    if (method == "audio_catalog") return automation::audio_catalog();
    if (method == "audio_describe") return automation::describe_audio(shell.editor(), params);
    if (method == "color_describe") return automation::describe_color(shell.editor(), params);
    if (method == "dimension_describe") return automation::describe_dimensions(shell.editor(), params);  // API-043
    if (method == "fx_bake_describe") return fx_bakes.describe(params);
    if (method == "particle_cache_describe") return particle_caches.describe(params);
    if (method == "layer_3d_export_describe") return layer_3d_exports.describe(params);
    if (method == "depth_model_list") return depth_ai.models();
    if (method == "depth_status") return depth_ai.status(params);
    if (method == "tracking_describe" || method == "tracking_samples" || method == "tracking_solve") return tracking.read(method, params);
    if (method == "recording_status") {
#ifdef VECTO_SCREEN_RECORDING
      return vecto::ui::windows::recording_command(dynamic_cast<QWidget*>(&shell), "status", {});
#else
      throw Error("unavailable", "Screen recording is unavailable on this platform");
#endif
    }
    if (method == "document") return automation::document(shell.editor());
    if (method == "document_status") return automation::document_status(shell.editor(), files);
    if (method == "document_backups") return automation::document_backups(params, files);
    if (method == "properties") return params.contains("targets") ? automation::describe_properties(shell.editor(), params)
                                                                  : QJsonObject{{"properties", automation::properties()}};
    if (method == "custom_interface_describe") return automation::describe_custom_interface(shell.editor(), params);
    if (method == "preset_inputs_describe") return automation::describe_preset_inputs(shell.editor(), params);
    if (method == "inspect") return automation::inspect(shell.editor(), params);
    if (method == "query") return automation::query(shell.editor(), params);
    if (method == "catalog") return automation::type_catalog();
    if (method == "changes") return automation::changes(shell.editor(), params);
    if (method == "operation") return lookup(string(params, "operation_id"));
    if ((method == "job" || method == "job_result") && exports.owns(string(params, "job_id"))) return exports.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && storyboard_html.owns(string(params, "job_id")))
      return storyboard_html.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && storyboard_voice.owns(string(params, "job_id")))
      return storyboard_voice.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && media.owns(string(params, "job_id"))) return media.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && libraries.owns(string(params, "job_id"))) return libraries.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && editorial.owns(string(params, "job_id"))) return editorial.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && physics.owns(string(params, "job_id"))) return physics.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && tracking.owns(string(params, "job_id"))) return tracking.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && fx_bakes.owns(string(params, "job_id"))) return fx_bakes.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && particle_caches.owns(string(params, "job_id")))
      return particle_caches.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && layer_3d_exports.owns(string(params, "job_id")))
      return layer_3d_exports.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && depth_ai.owns(string(params, "job_id"))) return depth_ai.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && content_fills.owns(string(params, "job_id"))) return content_fills.get(string(params, "job_id"));
    if ((method == "job" || method == "job_result") && splat_points.owns(string(params, "job_id")))
      return splat_points.get(string(params, "job_id"));
    if (method == "job" || method == "job_result") {
      const auto offset = method == "job_result" && params.contains("offset") ? number(params, "offset") : 0.0;
      if (std::floor(offset) != offset || offset < 0 || offset > 64.0 * 1024 * 1024)
        throw Error("invalid_request", "PNG offset must be a non-negative integer");
      return previews.get(string(params, "job_id"), method == "job_result", static_cast<qint64>(offset));
    }
    if (!mutation(method)) throw Error("unsupported_operation", "Method is not in native protocol 1");
    const auto id = string(input, "operation_id");
    const auto semantic = QJsonDocument(QJsonObject{{"method", method}, {"params", params}}).toJson(QJsonDocument::Compact);
    const auto fingerprint = QCryptographicHash::hash(semantic, QCryptographicHash::Sha256);
    purge();
    if (const auto old = records.find(id); old != records.end()) {
      if (old->second.fingerprint != fingerprint) throw Error("operation_conflict", "This operation ID already identifies different input");
      return old->second.result;
    }
    valid_id(id);
    if (semantic.size() > 16384) throw Error("limit_exceeded", "Rectangle protocol operations are limited to 16 KiB");
    if (records.size() >= 4096 || queue.size() >= 32 || peer->queued >= 8)
      throw Error("busy", "Native operation retention or queue budget is full");
    // Reserve 16 KiB per record (64 MiB / 4096) before admitting any mutation.
    QJsonObject queued{{"operation_id", id}, {"status", "queued"}, {"committed", QJsonValue::Null}};
    records.emplace(id, Record{fingerprint, queued});
    if (method == "operation_cancel") {
      QJsonObject result;
      try {
        const auto target = string(params, "operation_id");
        const auto found = std::find_if(queue.begin(), queue.end(), [&](const auto& item) { return item.id == target; });
        if (found != queue.end()) {
          --found->peer->queued; queue.erase(found);
          finish(target, {{"status", "cancelled"}, {"committed", false}});
        }
        result = {{"status", "completed"}, {"committed", false}, {"target", lookup(target)}};
      } catch (const Error& e) { result = failure(e.code, QString::fromUtf8(e.what())); }
      finish(id, std::move(result)); return records.at(id).result;
    }
    queue.push_back({id, method, params, peer, clock.elapsed()}); ++peer->queued;
    schedule();
    return queued;
  }
  void finish(const QString& id, QJsonObject result) {
    result["operation_id"] = id;
    if (result.contains("error")) { result["status"] = "refused"; result["committed"] = false; }
    auto& record = records.at(id);
    record.result = std::move(result); record.finished = clock.elapsed();
  }
  void schedule() {
    if (scheduled || queue.empty()) return;
    scheduled = true;
    QTimer::singleShot(0, &owner, [this] { scheduled = false; dispatch(); schedule(); });
  }
  void dispatch() {
    if (queue.empty()) return;
    const auto pending = std::move(queue.front()); queue.pop_front(); --pending.peer->queued;
    auto& editor = shell.editor();
    QJsonObject result;
    bool refresh{};
    try {
      if (clock.elapsed() - pending.admitted >= 30000) throw Error("queue_timeout", "Operation expired in the native queue");
      if (pending.method == "rectangle_batch") {
        const auto native = editor.automation.rectangle_batch(automation::state(object(pending.params, "expected"), editor.automation.state()), steps(pending.params));
        result = receipt(native); refresh = native.committed;
      } else if (pending.method == "undo" || pending.method == "redo") {
        const auto native = editor.automation.history(automation::state(object(pending.params, "expected"), editor.automation.state()), pending.method == "redo");
        refresh = native.ok;
        result = {{"status", native.ok ? "committed" : "refused"}, {"committed", native.ok},
            {"message", text(native.message)}, {"state", automation::state(editor.automation.state())}, {"history_domain", "document"}};
      } else if (lifecycle_method(pending.method)) {
        result = automation::document_lifecycle(pending.method, pending.params, editor, files);
        refresh = !result.contains("error") || result.contains("file");
      } else if (selection_method(pending.method)) {
        result = automation::selection_edit(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (property_method(pending.method)) {
        result = automation::property_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (object_method(pending.method)) {
        result = automation::object_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (hierarchy_method(pending.method)) {
        result = automation::hierarchy_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (reference_method(pending.method)) {
        result = automation::reference_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (generator_method(pending.method)) {
        result = automation::generator_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (deformer_method(pending.method)) {
        result = automation::deformer_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (field_method(pending.method)) {
        result = automation::field_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (path_method(pending.method)) {
        result = automation::path_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (stroke_method(pending.method)) {
        result = automation::stroke_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (text_method(pending.method)) {
        result = automation::text_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (appearance_method(pending.method)) {
        result = automation::appearance_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (effect_method(pending.method)) {
        result = automation::effect_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (fx_graph_method(pending.method)) {  // FXG-1
        result = automation::fx_graph_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (lens_flare_method(pending.method)) {  // LF-1
        result = pending.method == "lens_flare_preset_edit" ? automation::lens_flare_preset_mutation(pending.params, editor)
                                                            : automation::lens_flare_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (timeline_method(pending.method)) {
        result = automation::timeline_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (pending.method == "color_edit") {
        result = automation::color_edit(pending.params, editor);
        refresh = !result.contains("error");
      } else if (automation::dimension_method(pending.method)) {  // API-043
        result = automation::dimension_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (pending.method == "output_edit") {
        result = automation::output_edit(pending.params, editor);
        refresh = !result.contains("error");
      } else if (pending.method == "recording_control") {
#ifdef VECTO_SCREEN_RECORDING
        try {
          result = vecto::ui::windows::recording_command(dynamic_cast<QWidget*>(&shell),
              string(pending.params, "action", 16), pending.params);
          result["status"] = "completed";
          result["committed"] = false;
        } catch (const std::exception& error) {
          throw Error("refused", error.what());
        }
#else
        throw Error("unavailable", "Screen recording is unavailable on this platform");
#endif
      } else if (media_method(pending.method)) {
        result = media.submit(pending.method, pending.params);
        refresh = result.value("committed").toBool();
      } else if (pending.method == "material_edit") {
        result = automation::material_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (data_source_method(pending.method)) {
        result = automation::data_source_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (swatch_method(pending.method)) {
        result = automation::swatch_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (graph_method(pending.method)) {
        result = automation::graph_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (paint_method(pending.method)) {
        result = automation::paint_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (drawing_method(pending.method)) {
        result = automation::drawing_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (motion_method(pending.method)) {
        result = automation::motion_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (scene_method(pending.method)) {
        result = automation::scene_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (rig_method(pending.method)) {
        result = automation::rig_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (character_method(pending.method)) {
        result = automation::character_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (retarget_map_method(pending.method)) {
        result = automation::retarget_map_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (editorial_method(pending.method)) {
        result = editorial.submit(pending.method, pending.params);
        refresh = result.value("committed").toBool();
      } else if (physics_method(pending.method)) {
        result = physics.submit(pending.method, pending.params);
        refresh = !result.contains("error");
      } else if (particle_method(pending.method)) {
        result = automation::particle_mutation(pending.method, pending.params, editor);
        refresh = !result.contains("error");
      } else if (audio_method(pending.method)) {
        result = automation::audio_mutation(pending.params, editor);
        refresh = !result.contains("error");
      } else if (tracking_method(pending.method)) { result = tracking.submit(pending.method, pending.params); refresh = !result.contains("error");
      } else if (depth_ai_method(pending.method)) { result = depth_ai.submit(pending.method, pending.params); refresh = false;
      } else if (particle_cache_method(pending.method)) {
        result = particle_caches.submit(pending.method, pending.params);
      } else if (layer_3d_export_method(pending.method)) {
        result = layer_3d_exports.submit(pending.params);
        refresh = !result.contains("error");
      } else if (fx_bake_method(pending.method)) { result = fx_bakes.submit(pending.method, pending.params); refresh = !result.contains("error");
      } else if (content_fill_method(pending.method)) { result = content_fills.submit(pending.params); refresh = !result.contains("error");
      } else if (splat_points_method(pending.method)) {
        result = splat_points.submit(pending.params);
        refresh = !result.contains("error");
      } else if (library_method(pending.method)) {
        result = libraries.submit(pending.method, pending.params);
      } else if (pending.method == "export") result = exports.submit(pending.params);
      else if (pending.method == "preview") result = previews.submit(pending.params);
      else if (exports.owns(string(pending.params, "job_id"))) result = exports.cancel(string(pending.params, "job_id"));
      else if (storyboard_html.owns(string(pending.params, "job_id"))) result = storyboard_html.cancel(string(pending.params, "job_id"));
      else if (storyboard_voice.owns(string(pending.params, "job_id"))) result = storyboard_voice.cancel(string(pending.params, "job_id"));
      else if (media.owns(string(pending.params, "job_id"))) result = media.cancel(string(pending.params, "job_id"));
      else if (libraries.owns(string(pending.params, "job_id"))) result = libraries.cancel(string(pending.params, "job_id"));
      else if (editorial.owns(string(pending.params, "job_id"))) result = editorial.cancel(string(pending.params, "job_id"));
      else if (physics.owns(string(pending.params, "job_id"))) result = physics.cancel(string(pending.params, "job_id"));
      else if (tracking.owns(string(pending.params, "job_id"))) result = tracking.cancel(string(pending.params, "job_id"));
      else if (depth_ai.owns(string(pending.params, "job_id"))) result = depth_ai.cancel(string(pending.params, "job_id"));
      else if (fx_bakes.owns(string(pending.params, "job_id"))) result = fx_bakes.cancel(string(pending.params, "job_id"));
      else if (particle_caches.owns(string(pending.params, "job_id"))) result = particle_caches.cancel(string(pending.params, "job_id"));
      else if (layer_3d_exports.owns(string(pending.params, "job_id"))) result = layer_3d_exports.cancel(string(pending.params, "job_id"));
      else if (content_fills.owns(string(pending.params, "job_id"))) result = content_fills.cancel(string(pending.params, "job_id"));
      else if (splat_points.owns(string(pending.params, "job_id"))) result = splat_points.cancel(string(pending.params, "job_id"));
      else result = previews.cancel(string(pending.params, "job_id"));
    } catch (const Error& e) { result = failure(e.code, QString::fromUtf8(e.what())); }
      catch (const vecto::core::ResourceLimit& e) { result = failure("limit_exceeded", QString::fromUtf8(e.what())); }
      catch (const std::exception& e) { result = failure("operation_failed", QString::fromUtf8(e.what())); }
    finish(pending.id, std::move(result));
    if (refresh) shell.sync_panels({});
  }
};
AutomationServer::AutomationServer(DesktopShell& shell, DocumentFiles& files)
    : impl_(std::make_unique<Impl>(*this, shell, files)) {}
AutomationServer::~AutomationServer() = default;
} // namespace vecto_desktop
