#include "automation_performance_smoke.hpp"
#include "desktop_window.hpp"
#include "hierarchy_tree.hpp"
#include "motion_path_ui_event_trace.hpp"
#include "../desktop/automation_preview.hpp"
#include "../desktop/automation_protocol.hpp"
#include "../../../benchmarks/primitive001_fixture.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document_codec.hpp"
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonDocument>
#include <QtCore/QItemSelectionModel>
#include <QtCore/QSaveFile>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QApplication>
#include <QtGui/QMouseEvent>
#include "vecto/core/gltf_frame.hpp"
#include <algorithm>
#include <stdexcept>
#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace vecto_desktop {
namespace {
void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
using vecto::ui::windows::MotionPathUiEventTrace;
QJsonObject metrics(VectoWindow& window) {
  const auto& evaluation = window.editor().frame.metrics();
  const auto& render = window.canvas().metrics();
  QJsonObject result{{"evaluations", static_cast<double>(evaluation.updates)},
      {"path_misses", static_cast<double>(evaluation.path_misses)},
      {"source_evaluations", static_cast<double>(evaluation.source_path_evaluations)},
      {"evaluation_surfaces", static_cast<double>(evaluation.surface_allocations)},
      {"evaluation_ms", evaluation.last_duration_ms},
      {"frames", static_cast<double>(render.frames_presented)},
      {"renderer_ms", render.last_renderer_duration_ms},
      {"overlay_ms", render.last_overlay_duration_ms},
      {"render_surfaces", static_cast<double>(render.effect_surface_allocations)},
      {"paths_created", static_cast<double>(render.skia_path_resources_created)},
      {"paths_updated", static_cast<double>(render.skia_path_resources_updated)},
      {"retained_bytes", static_cast<double>(render.retained_cache_bytes)},
      {"items_visited", static_cast<double>(render.scene_items_visited)},
      {"partial_redraws", static_cast<double>(render.partial_redraw_frames)},
      {"tile_renders", static_cast<double>(render.artwork_tile_renders)},
      {"frame", window.editor().frame.scene().playback.frame},
      {"material_misses", static_cast<double>(evaluation.material_cache_misses)},
      {"renderer_material_misses", static_cast<double>(render.material_cache_misses)},
      {"effect_misses", static_cast<double>(render.effect_cache_misses)},
      {"material_bytes", static_cast<double>(render.material_cache_bytes)},
      {"effect_bytes", static_cast<double>(render.effect_cache_bytes)},
      {"artwork_bytes", static_cast<double>(render.artwork_tile_bytes)},
      {"image_uploads", static_cast<double>(render.image_uploads)},
      {"interactive_readbacks", static_cast<double>(render.interactive_readbacks)},
      {"explicit_readbacks", static_cast<double>(render.explicit_sample_readbacks)}};
  // VECTO_RENDER_STAGE_TIMINGS=1 attribution (CPU wall time; queue_present includes WSI work).
  if (const auto& stages = render.last_render_stages; stages.enabled) {
    result["prepare_ms"] = stages.prepare_ms; result["display_ms"] = stages.display_ms;
    result["flush_ms"] = stages.flush_ms; result["present_ms"] = stages.present_ms;
  }
  return result;
}
}  // namespace
struct AutomationPerformanceSmoke::Impl final {
  std::unique_ptr<automation::PreviewJobs> previews;
  vecto::core::Uuid sentinel;
  decltype(vecto::core::DrawItem{}.path) sentinel_path;
  MotionPathUiEventTrace trace;
  QJsonArray frames, frame_events, sync_sections;
  std::uint64_t unrelated_changes{}, off_frame_publications{};
  bool observing{}, material_probe{};
  std::shared_ptr<const vecto::core::ImagePixels> sentinel_image;
  std::uint64_t unrelated_image_changes{}, unrelated_input_changes{}, sentinel_observations{};

  void observe(VectoWindow& window) {
    if (!observing) return;
    require(frames.size() < 100000, "Benchmark observation bound exceeded");
    frames.append(metrics(window));
    const auto& scene = window.editor().frame.scene();
    const auto found = std::ranges::find(scene.items, sentinel, &vecto::core::DrawItem::owner);
    require(found != scene.items.end(), "Reference fixture sentinel disappeared");
    if (material_probe) {
      require(found->image_pixels && found->image_pixels->external, "Unrelated GLB has no evaluated frame");
      const auto frame = std::dynamic_pointer_cast<const vecto::core::GltfFrame>(found->image_pixels->external);
      require(bool(frame), "Unrelated sentinel is not a GLB");
      ++sentinel_observations;
      if (sentinel_image && sentinel_image != found->image_pixels) {
        ++unrelated_image_changes;
        const auto previous = std::dynamic_pointer_cast<const vecto::core::GltfFrame>(sentinel_image->external);
        if (!previous || !vecto::core::same_gltf_frame(*previous, *frame)) ++unrelated_input_changes;
      }
      sentinel_image = found->image_pixels;
    }
    if (sentinel_path && sentinel_path != found->path) ++unrelated_changes;
    sentinel_path = found->path;
    if (scene.playback.frame == 10) ++off_frame_publications;
  }
  // Attribution only: per-panel wall time of each benchmark mutation's shell refresh.
  void sync_panels(VectoWindow& window) {
    QJsonObject sections;
    window.sync_panels({.section_timings = observing ? &sections : nullptr});
    if (observing && sync_sections.size() < 4096) sync_sections.append(sections);
  }
  void drain() {
    require(!trace.overflow && !trace.stage_overflow, "Benchmark event trace overflow");
    for (const auto& event : trace.events) {
      if (event.depth != 0) continue;
      // Attribution only: wall time of the traced stages nested in this event, by name.
      QJsonObject stages;
      int presents{};
      for (const auto& stage : trace.stages) {
        if (stage.begin_ns < event.begin_ns || stage.end_ns > event.end_ns) continue;
        const auto name = QString::fromLatin1(stage.name);
        presents += name == QLatin1String("canvas.presenter_submit");
        stages[name] = stages[name].toDouble() + static_cast<double>(stage.end_ns - stage.begin_ns) / 1e6;
      }
      if (presents) frame_events.append(QJsonObject{
          {"ui_frame_ms", static_cast<double>(event.end_ns - event.begin_ns) / 1e6},
          {"presents", static_cast<double>(presents)}, {"event_type", event.type},
          {"receiver", event.receiver_name}, {"stages", stages}});
    }
    trace.events.clear(); trace.stages.clear();
  }
};
AutomationPerformanceSmoke::AutomationPerformanceSmoke() : impl_(std::make_shared<Impl>()) {}
AutomationPerformanceSmoke::~AutomationPerformanceSmoke() {
  if (MotionPathUiEventTrace::active == &impl_->trace) MotionPathUiEventTrace::active = nullptr;
}
bool AutomationPerformanceSmoke::tick(VectoWindow& window, const QDir& directory) {
  auto& self = *impl_;
  self.drain();
  if (self.previews) self.previews->tick();
  QFile input(directory.filePath("benchmark.request"));
  if (!input.exists()) return false;
  require(input.open(QIODevice::ReadOnly), "Cannot read benchmark command");
  const auto request = QJsonDocument::fromJson(input.readAll()).object();
  input.close(); require(input.remove(), "Cannot claim benchmark command");
  const auto command = request["command"].toString();
  QJsonObject response{{"sequence", request["sequence"]}};
  auto& editor = window.editor();
  QElapsedTimer elapsed; elapsed.start();
  if (command == "material-observe") {
    require(!self.observing, "Stop observation before changing its sentinel");
    self.material_probe = true;
    self.sentinel = vecto::core::Uuid(request["sentinel"].toString().toStdString());
    require(!self.sentinel.empty(), "Missing unrelated reference sentinel");
    require(!window.canvas().motion_path_present_observer, "Canvas observation is already owned");
    window.canvas().motion_path_present_observer = [weak = std::weak_ptr(impl_), &window](auto, const auto&) {
      if (const auto alive = weak.lock()) alive->observe(window);
    };
  } else if (command == "material-renderer") {
    require(!self.observing, "Switch renderer outside measurement window");
    const auto renderer = request["renderer"].toString();
    require(renderer == "filament" || renderer == "path-tracer", "Unknown material renderer");
    const bool native = window.canvas().native_layers_readiness().find("enabled=1") != std::string::npos;
    if (native != (renderer == "path-tracer")) {
      const QPointF local(window.canvas().width()-24., window.canvas().height()<270 ? 168. : 288.);
      const QPointF global(window.canvas().mapToGlobal(local.toPoint()));
      QMouseEvent press(QEvent::MouseButtonPress,local,global,Qt::LeftButton,Qt::LeftButton,{});
      QMouseEvent release(QEvent::MouseButtonRelease,local,global,Qt::LeftButton,Qt::NoButton,{});
      QApplication::sendEvent(&window.canvas(),&press); QApplication::sendEvent(&window.canvas(),&release);
    }
    // frame_selected() creates an editor camera: lens/DoF qualification must use the authored output camera.
    window.canvas().return_to_output_camera();
    window.canvas().submit_scene();
  } else if (command == "material-scroll") {
    auto* panel = window.findChild<QScrollArea*>(QStringLiteral("MaterialsPanel"));
    require(panel, "Materials panel missing");
    for (auto* parent=panel->parentWidget(); parent; parent=parent->parentWidget())
      if (auto* dock=qobject_cast<QDockWidget*>(parent)) { dock->show(); dock->raise(); break; }
    panel->verticalScrollBar()->setValue(static_cast<int>(request["fraction"].toDouble()*panel->verticalScrollBar()->maximum()));
    response["scroll_maximum"] = panel->verticalScrollBar()->maximum();
    response["scroll_value"] = panel->verticalScrollBar()->value();
  } else if (command == "material-status") {
    response["ready"] = window.canvas().native_layers_ready();
    response["readiness"] = QString::fromStdString(window.canvas().native_layers_readiness());
    response["editor_camera"] = bool(editor.frame.editor_camera());
    if (request["final_quality"].toBool()) window.canvas().schedule_final_quality();
  } else if (command == "material-capture") {
    require(!self.observing, "Diagnostic readback is forbidden inside a timed window");
    // Playback deliberately stays noisy. Only explicit diagnostic captures may
    // opt out; idle/optics captures retain the convergence requirement by default.
    const bool require_convergence = request["require_convergence"].toBool(true);
    require(!require_convergence || window.canvas().native_layers_ready(), "Material capture is not converged");
    const auto name = request["name"].toString();
    require(!name.isEmpty() && !name.contains('/') && !name.contains('\\'), "Capture name must be local");
    window.canvas().enable_diagnostic_capture(true); window.canvas().submit_scene();
    const auto frame = window.canvas().consume_diagnostic_frame(); window.canvas().enable_diagnostic_capture(false);
    require(frame.has_value(), "Material diagnostic frame missing");
    QImage image(frame->bgra_pixels.data(), int(frame->width), int(frame->height), int(frame->width*4), QImage::Format_ARGB32_Premultiplied);
    require(image.save(directory.filePath(name+".png")), "Save material diagnostic frame");
    response["width"] = int(frame->width); response["height"] = int(frame->height);
  } else if (command == "load") {
    require(!self.previews, "Reference fixture already loaded");
    auto fixture = vecto::benchmarks::make_primitive001_fixture();
    self.sentinel = fixture.unrelated;
    const auto path = directory.filePath("reference-2000.vecto").toStdString();
    require(vecto::core::DocumentCodec::write_atomic(path, fixture.document).ok, "Write reference fixture");
    require(editor.session.open(path).ok, "Open reference fixture");
    require(editor.timeline.set_current_frame(40).ok, "Reference live frame");
    window.sync_panels({});
    self.previews = std::make_unique<automation::PreviewJobs>(editor);
    require(!window.canvas().motion_path_present_observer, "Canvas observation is already owned");
    window.canvas().motion_path_present_observer = [weak = std::weak_ptr(impl_), &window](auto, const auto&) {
      if (const auto alive = weak.lock()) alive->observe(window);
    };
    response["primitive_count"] = static_cast<int>(editor.session.document().primitives().size());
    response["sentinel"] = automation::text(self.sentinel.text());
  } else if (command == "begin") {
    require((self.previews || self.material_probe) && !self.observing, "Invalid benchmark begin");
    self.frames = {}; self.frame_events = {}; self.trace.events.clear(); self.trace.stages.clear();
    self.unrelated_changes = 0; self.off_frame_publications = 0; self.sentinel_path.reset();
    self.sentinel_image.reset(); self.unrelated_image_changes=0; self.unrelated_input_changes=0; self.sentinel_observations=0;
    self.observing = true;
    MotionPathUiEventTrace::active = &self.trace;
  } else if (command == "create") {
    vecto::ui::windows::MotionPathUiStageScope stage("bench.command");
    const auto receipt = editor.automation.rectangle_batch(editor.automation.state(), automation::steps(request));
    stage.next("bench.receipt");
    response["receipt"] = automation::receipt(receipt);
    require(receipt.result.ok && receipt.committed, "Native benchmark compound failed");
    stage.next("bench.sync_panels");
    self.sync_panels(window);
  } else if (command == "undo") {
    vecto::ui::windows::MotionPathUiStageScope stage("bench.command");
    require(editor.automation.history(editor.automation.state(), false).ok, "Native benchmark Undo failed");
    stage.next("bench.sync_panels");
    self.sync_panels(window);
  } else if (command == "preview") {
    auto params = request["params"].toObject();
    params["expected"] = automation::state(editor.automation.state());
    response["receipt"] = self.previews->submit(params);
  } else if (command == "result") {
    response["result"] = self.previews->get(request["job_id"].toString(), request["pixels"].toBool(), 0);
  } else if (command == "playing") {
    require(editor.timeline.set_preview_range(40, 80).ok, "Benchmark playback range");
    require(editor.timeline.set_preview_playback(true).ok, "Benchmark playback preview");
    require(editor.timeline.set_loop_playback(true).ok, "Benchmark playback looping");
    require(editor.timeline.set_playing(request["enabled"].toBool()).ok, "Benchmark playback state");
    window.sync_panels({});
  } else if (command == "sample" || command == "end") {
    response["frames"] = std::move(self.frames); self.frames = {};
    response["frame_events"] = std::move(self.frame_events); self.frame_events = {};
    response["sync_sections"] = std::move(self.sync_sections); self.sync_sections = {};
    response["unrelated_image_changes"] = static_cast<double>(self.unrelated_image_changes);
    response["unrelated_input_changes"] = static_cast<double>(self.unrelated_input_changes);
    response["sentinel_observations"] = static_cast<double>(self.sentinel_observations);
    response["unrelated_changes"] = static_cast<double>(self.unrelated_changes);
    response["off_frame_publications"] = static_cast<double>(self.off_frame_publications);
    if (command == "end") {
      self.observing = false; MotionPathUiEventTrace::active = nullptr;
    }
  } else if (command == "restrict") {
    // API-003 fixture setup through the desktop's own hierarchy commands.
    const vecto::core::Uuid hide{request["hide"].toString().toStdString()}, lock{request["lock"].toString().toStdString()};
    require(editor.session.set_selection(std::vector{hide}).ok &&
            editor.hierarchy.set_selection_visibility(vecto::core::Visibility::off).ok, "Hide fixture object");
    require(editor.session.set_selection(std::vector{lock}).ok &&
            editor.hierarchy.set_selection_lock(vecto::core::LockScope::selection, true).ok, "Lock fixture object");
    require(editor.session.clear_selection().ok, "Clear fixture selection");
    // Keep the clean-document exit contract: the restricted fixture becomes the saved baseline.
    require(editor.session.save(directory.filePath("reference-2000.vecto").toStdString()).ok, "Save restricted fixture");
    window.sync_panels({});
  } else if (command == "heterogeneous") {
    // API-004 fixture: rectangle (parent of a child rectangle), circle and open path.
    vecto::core::Document document;
    const auto board = document.artboard().id;
    vecto::core::TransformIntent placed;
    placed.position = {200, 120};
    placed.rotation = 30;
    const auto rect = document.create_primitive(vecto::core::PrimitiveKind::rectangle, {board, {}, 0}, placed);
    placed.position = {420, 160}; placed.rotation = 0;
    const auto circle = document.create_primitive(vecto::core::PrimitiveKind::circle, {board, {}, 1}, placed);
    vecto::core::PathContourIntent contour;
    contour.id = vecto::core::make_uuid_v7();
    contour.anchors = {{vecto::core::make_uuid_v7(), {-40, 0}}, {vecto::core::make_uuid_v7(), {40, 30}}};
    contour.segments = {vecto::core::make_uuid_v7()};
    placed.position = {300, 320};
    const auto path = document.create_path({board, {}, 2}, placed, {contour});
    const auto child = document.create_primitive(vecto::core::PrimitiveKind::rectangle, {board, rect, 0});
    const auto path_file = directory.filePath("heterogeneous.vecto").toStdString();
    require(vecto::core::DocumentCodec::write_atomic(path_file, document).ok, "Write heterogeneous fixture");
    require(editor.session.open(path_file).ok, "Open heterogeneous fixture");
    window.sync_panels({});
    for (const auto& [key, id] : {std::pair{"rectangle", rect}, {"circle", circle}, {"path", path}, {"child", child}})
      response[key] = automation::text(id.text());
  } else if (command == "cloner") {
    // API-005/006 fixture: the desktop's selection-aware Cloner creation wraps the target(s) as children.
    std::vector<vecto::core::Uuid> targets;
    for (const auto& item : request["targets"].toArray()) targets.emplace_back(item.toString().toStdString());
    if (targets.empty()) targets.emplace_back(request["target"].toString().toStdString());
    const auto target = targets.front();
    require(editor.session.set_selection(targets).ok && editor.creation.create_cloner().ok, "Create fixture Cloner");
    const auto cloner = editor.session.document().parent_of(target);
    require(cloner.has_value(), "Fixture Cloner does not parent the target");
    require(editor.session.clear_selection().ok, "Clear fixture selection");
    window.sync_panels({});
    response["cloner"] = automation::text(cloner->text());
  } else if (command == "inspector") {
    // What the desktop inspector shows for the current selection (shared catalog descriptors).
    QJsonArray rows;
    const auto prefix = request["prefix"].toString().toStdString();
    const std::string_view prefixes[]{prefix};
    for (const auto& descriptor : editor.properties.common_properties({}, prefixes)) {
      QJsonObject row{{"id", automation::text(descriptor.id)}, {"mixed", descriptor.mixed},
          {"eligible", static_cast<int>(descriptor.eligible)}, {"keyed", static_cast<int>(descriptor.keyed)}};
      if (descriptor.common_value)
        if (const auto* n = std::get_if<double>(&*descriptor.common_value)) row["value"] = *n;
      rows.append(row);
    }
    response["rows"] = rows;
    response["frame"] = editor.timeline.current_frame();
  } else if (command == "selection") {
    // What the desktop shows: the Object Manager rows the user sees selected.
    QJsonArray trees;
    for (auto* view : window.findChildren<QTreeView*>()) {
      auto* tree = dynamic_cast<vecto::ui::windows::HierarchyTree*>(view);
      if (!tree || !tree->selectionModel()) continue;
      QJsonArray rows;
      for (const auto& row : tree->selectionModel()->selectedRows()) rows.append(row.data(Qt::UserRole).toString());
      const auto current = tree->selectionModel()->currentIndex();
      trees.append(QJsonObject{{"rows", rows}, {"visible", tree->isVisible()}, {"current", current.isValid() ? current.data(Qt::UserRole).toString() : QString()}});
    }
    response["object_manager"] = trees;
  } else throw std::runtime_error("Unknown benchmark command");
  response["native_ms"] = static_cast<double>(elapsed.nsecsElapsed()) / 1e6;
  vecto::ui::windows::MotionPathUiStageScope stage("bench.response");
  response["metrics"] = metrics(window);
  response["context"] = automation::document(editor);
#ifdef __GLIBC__
  const auto allocation = mallinfo2();
  response["heap_live_bytes"] = static_cast<double>(allocation.uordblks + allocation.hblkhd);
  response["heap_reserved_bytes"] = static_cast<double>(allocation.arena + allocation.hblkhd);
#endif
  QSaveFile output(directory.filePath("benchmark.json"));
  const auto bytes = QJsonDocument(response).toJson(QJsonDocument::Compact);
  require(output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size() && output.commit(),
          "Cannot write benchmark response");
  return true;
}
}  // namespace vecto_desktop
