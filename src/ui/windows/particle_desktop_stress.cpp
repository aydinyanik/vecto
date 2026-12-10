#include "desktop_harness_window.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/particle_output.hpp"
#include <iomanip>
#include <sstream>
#include <tuple>
#include <unordered_set>

namespace vecto_desktop {
namespace {
using namespace vecto::core;
void require_particle(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
using ParticleProjectionSample = std::tuple<SpatialPoint,SpatialPoint,AffineTransform,
    double,double,ParticleOrientation>;
using ParticlePresentationSample = std::tuple<Uuid,Uuid,std::uint32_t,std::uint32_t,
    AffineTransform,Color,std::optional<ParticleProjectionSample>,ParticlePaint>;
// Viewport batches publish compact instances; compare their expanded members.
std::vector<DrawItem> particle_members(const EvaluatedScene& scene) {
  std::vector<DrawItem> result;
  for (const auto& item : scene.items) {
    if (item.particle_batch) append_particle_instances(item, result);
    else if (item.particle_instance) result.push_back(item);
  }
  return result;
}
std::vector<ParticlePresentationSample> particle_presentation(const EvaluatedScene& scene) {
  std::vector<ParticlePresentationSample> result;
  const auto members = particle_members(scene);
  result.reserve(members.size());
  for (const auto& item : members) {
    std::optional<ParticleProjectionSample> pose;
    if (item.particle_pose) {
      const auto& p = *item.particle_pose;
      pose.emplace(p.position,p.velocity,p.source_to_particle,p.scale,p.rotation,p.orientation);
    }
    result.emplace_back(item.owner,item.source,item.instance_index,item.member_index,
        item.world_matrix,item.color,std::move(pose),item.particle_paint ? *item.particle_paint : ParticlePaint{});
  }
  return result;
}
HierarchyTarget particle_child(const Document& document, std::optional<Uuid> parent = {}) {
  return {document.artboard().id, parent,
      parent ? document.children_of(*parent)->size() : document.artboard().children.size()};
}
Uuid particle_rectangle(Document& document, std::optional<Uuid> parent, Point position, double w, double h) {
  TransformIntent transform; transform.position = position;
  const auto id = document.create_rectangle(particle_child(document, parent), transform);
  auto value = *document.find_primitive(id); value.width = w; value.height = h; value.corner_radius = 0;
  require_particle(document.replace_primitive(id, value), "Particle workload rectangle");
  return id;
}
void pin_particle_workload(Document& document) {
  auto text = DocumentCodec::encode(document);
  std::unordered_map<std::string, std::string> ids;
  for (std::size_t i = 0; i+36 <= text.size(); ++i) {
    const auto old = text.substr(i,36);
    if (!is_uuid_v7(old)) continue;
    std::ostringstream id;
    id << "0198f3a1-0000-7000-8000-" << std::hex << std::setfill('0') << std::setw(12) << ids.size()+1;
    const auto [at, inserted] = ids.try_emplace(old,id.str()); (void)inserted;
    text.replace(i,36,at->second); i+=35;
  }
  Document pinned(false);
  const auto result = DocumentCodec::decode(text,pinned);
  if (!result.ok) throw std::runtime_error(result.message);
  document = std::move(pinned);
}
Document particle_workload(bool physical, bool spatial, bool collisions) {
  auto document = Document::make_new();
  require_particle(document.set_timeline(60,0,240), "Particle workload timeline");
  const Point center{document.artboard().width*.5,document.artboard().height*.5};
  const auto system = document.create_generate_modifier(GenerateModifierKind::particle_system,particle_child(document));
  const auto emitter = particle_rectangle(document,system,center,800,400);
  auto generator = *document.find_generate_modifier(system);
  auto& settings = generator.particles;
  settings.emitters = {emitter}; settings.region = ParticleRegion::interior;
  settings.direction = ParticleDirection::custom; settings.direction_space = ParticleDirectionSpace::artboard;
  settings.direction_x = .2; settings.direction_y = -.3; settings.direction_z = spatial ? 1 : 0;
  settings.dimension = spatial ? ParticleDimension::spatial : ParticleDimension::planar;
  settings.orientation = spatial ? ParticleOrientation::camera : ParticleOrientation::world;
  settings.speed = .3; settings.lifetime = 10; settings.rate = 0; settings.seed = 424242;
  settings.count_limit = physical ? 1000 : 10000; settings.radius = 3;
  settings.particle_collisions = collisions;
  settings.bursts = {{make_uuid_v7(),0,settings.count_limit,true}};
  if (spatial) {
    auto source = *document.find_primitive(emitter);
    source.transform.spatial.enabled = true; source.transform.spatial.rotation_y = 25;
    require_particle(document.replace_primitive(emitter,source), "Tilt spatial emitter");
    const auto collection = document.create_group(particle_child(document,system),{},"Particle artwork");
    (void)particle_rectangle(document,collection,{0,0},6,6);
    const auto composite = document.create_group(particle_child(document,collection),{},"Composite artwork");
    (void)particle_rectangle(document,composite,{-3,0},4,8);
    (void)particle_rectangle(document,composite,{3,0},4,8);
    settings.prototypes = collection;
    const auto camera = document.create_group(particle_child(document),{},"Animated particle camera");
    auto view = *document.find_group(camera); view.camera = CameraIntent{};
    view.transform.position = center; view.transform.spatial.enabled = true;
    view.transform.spatial.position_z = -1000;
    require_particle(document.replace_group(camera,view) && document.set_output_camera(document.artboard().id,camera), "Particle output camera");
    require_particle(document.upsert_animation_key(camera,std::string(kTransformPositionX),0,center.x-50,AnimationInterpolation::linear).has_value() &&
        document.upsert_animation_key(camera,std::string(kTransformPositionX),120,center.x+50,AnimationInterpolation::linear).has_value(), "Animated camera orbit");
  }
  generator.children = document.find_generate_modifier(system)->children;
  require_particle(document.replace_generate_modifier(system,generator), "Particle workload intent");
  auto world = *document.physics.physics_world(document.artboard().id);
  world.tick_rate = 60; world.start_frame = 0; world.origin = center;
  require_particle(document.physics.set_physics_world(world), "Particle workload metric clock");
  if (physical) {
    RigidBodyIntent body; body.owner = system; body.allow_sleep = false;
    require_particle(document.physics.set_rigid_body(body), "Physical particle population");
    body = {}; body.owner = particle_rectangle(document,{}, {center.x,center.y+260},1000,20);
    body.mode = RigidBodyMode::static_body;
    require_particle(document.physics.set_rigid_body(body), "Particle floor");
  }
  PhysicsForceIntent force; force.kind = ForceKind::acceleration;
  force.magnitude = physical ? 2 : .1; force.direction = {0,1}; force.targets = {{system}};
  if (!spatial) {
    const auto field = document.create_field(FieldKind::linear,particle_child(document));
    auto value = *document.find_field(field); value.transform.position = {center.x-400,center.y};
    require_particle(document.replace_field(field,value), "Particle Force Field");
    force.fields = {{field}};
  }
  require_particle(!document.physics.create_physics_force(particle_child(document),force).text().empty(), "Explicit particle Force target");
  // A static unrelated branch makes accidental reevaluation observable.
  (void)particle_rectangle(document,{}, {center.x-450,center.y-250},20,20);
  pin_particle_workload(document);
  return document;
}
double particle_p95(std::vector<double> values) {
  std::ranges::sort(values);
  return values.empty() ? 0 : values[std::size_t(std::ceil(values.size()*.95))-1];
}
} // namespace

void DesktopHarnessWindow::run_particle_stress(const QString& output) {
  using namespace vecto::core;
  smoke_ = true;
  bool passed = true;
  QJsonArray phases;
  QString error;
  auto& playback = PlaybackCache::instance(); const auto previous_mode = playback.preferences().mode;
  playback.set_mode(PlaybackCacheMode::off);
  try {
    require_particle(QDir().mkpath(output), "Particle evidence directory");
    canvas_->enable_motion_path_diagnostics();
    resize(1600,1000); apply_layout(); raise(); activateWindow();
    const auto wait_complete = [&] {
      QElapsedTimer wait; wait.start();
      while (editor_.frame.physics_pending() && wait.elapsed() < 120000) {
        QApplication::processEvents();
        if (editor_.frame.physics_pending()) QThread::msleep(1);
      }
      require_particle(!editor_.frame.physics_pending(), "Particle worker completion timeout");
      if (const auto warning = editor_.evaluation.evaluation_warning()) throw std::runtime_error(warning->detail);
    };
    for (int phase = 0; phase < 4; ++phase) {
      const bool physical = phase == 1 || phase == 2, spatial = phase == 3;
      const auto name = spatial ? "spatial-10000" : physical ? (phase == 1 ? "physical-1000-collisions" : "physical-1000-filtered") : "native-10000";
      const auto directory = output + "/" + name;
      require_particle(QDir().mkpath(directory), "Particle workload directory");
      const auto fixture = std::filesystem::path((directory + "/workload.vecto").toStdU16String());
      const auto document = particle_workload(physical,spatial,phase == 1);
      require_particle(DocumentCodec::write_atomic(fixture,document).ok && editor_.session.open(fixture).ok, "Open deterministic particle workload");
      editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive);
      sync_panels(); canvas_->fit_canvas(); wait_complete();
      require_particle(canvas_->width() >= 640 && canvas_->height() >= 360,
                       "Particle qualification requires a visible viewport of at least 640x360 logical pixels; use fresh settings");
      const auto before = editor_.frame.metrics();
      const auto memory_before = motion_path_private_bytes();
      std::vector<double> frame_ms,evaluation_ms,render_ms,wait_ms,prepare_ms,display_ms;
      std::size_t max_items{}, retained_bytes{};
      for (int frame = 0; frame < 120; ++frame) {
        QElapsedTimer whole; whole.start();
        require_particle(editor_.timeline.set_current_frame(frame,true).ok, "Particle playback sample");
        wait_complete();
        evaluation_ms.push_back(editor_.frame.metrics().last_duration_ms);
        QJsonObject sections; QElapsedTimer draw; draw.start();
        timeline_->transport()->refresh(); canvas_->submit_scene(&sections); QApplication::processEvents();
        render_ms.push_back(draw.nsecsElapsed()/1e6);
        wait_ms.push_back(sections.value("canvas_submit_present_wait").toDouble());
        const auto& render = canvas_->metrics().last_render_stages;
        if (render.enabled) { prepare_ms.push_back(render.prepare_ms); display_ms.push_back(render.display_ms); }
        frame_ms.push_back(whole.nsecsElapsed()/1e6);
        // Population verification/accounting is outside the measured presentation.
        std::unordered_set<std::uint32_t> identities;
        for (const auto& item : editor_.frame.scene().items) {
          if (item.particle_batch) for (const auto& instance : item.particle_batch->instances) identities.insert(instance.member_index);
          else if (item.particle_instance) identities.insert(item.member_index);
        }
        require_particle(identities.size() == std::size_t(physical ? 1000 : 10000), "Particle workload silently reduced population");
        max_items = std::max(max_items,editor_.frame.scene().items.size());
        retained_bytes = std::max(retained_bytes,particle_scene_retained_bytes(editor_.frame.scene()));
      }
      const auto after = editor_.frame.metrics();
      const auto memory_after = motion_path_private_bytes();
      QElapsedTimer seek; seek.start(); require_particle(editor_.timeline.set_current_frame(119,true).ok, "Cached particle seek"); wait_complete();
      const double cached_seek = seek.nsecsElapsed()/1e6;
      // Export requests the identical simulation sample at Final quality. Compare
      // pose/tint data outside timed playback; this is not a GPU pixel comparison.
      const auto preview = particle_presentation(editor_.frame.scene());
      const auto exported = editor_.evaluation.evaluate_final_for_export(editor_.session.document().mutation_revision());
      require_particle(exported.scene && !exported.warning && exported.scene->quality == EvaluationQuality::final,
                       "Particle Final export sample");
      require_particle(preview == particle_presentation(*exported.scene), "Viewport/export particle pose or tint mismatch");
      editor_.evaluation.request_evaluation_quality(EvaluationQuality::interactive);
      wait_complete();
      // Remove the tree's previous artboard focus before selecting the system;
      // hierarchy refresh intentionally preserves independently selected boards.
      object_manager_->tree()->clearSelection(); object_manager_->tree()->setCurrentIndex({});
      const auto system = document.generate_modifiers().front().id;
      require_particle(editor_.session.set_selection(system).ok, "Particle inspector evidence");
      sync_panels(); QApplication::processEvents(); wait_complete();
      require_particle(editor_.session.selection().primary==system, "Particle inspector selection was not retained");
      // QWidget::grab omits the embedded native Skia surface on X11. Capture
      // the presented window, including its viewport, outside measured frames.
      require_particle(screen()&&screen()->grabWindow(winId()).save(directory+"/desktop.png"),
                       "Particle desktop screenshot");
      const bool frame_gate = particle_p95(frame_ms) <= 1000./60;
      passed = passed && frame_gate && cached_seek <= 100;
      phases.append(QJsonObject{{"workload",name},{"samples",120},{"particles",physical ? 1000 : 10000},
           {"viewport_width",canvas_->width()},{"viewport_height",canvas_->height()},
           {"viewport_dpr",canvas_->devicePixelRatioF()},
          {"frame_p95_ms",particle_p95(frame_ms)},{"scene_evaluation_p95_ms",particle_p95(evaluation_ms)},
          {"render_submit_events_p95_ms",particle_p95(render_ms)},{"present_slot_wait_p95_ms",particle_p95(wait_ms)},
          {"render_prepare_p95_ms",particle_p95(prepare_ms)},{"render_display_p95_ms",particle_p95(display_ms)},
           {"render_stages_enabled",!prepare_ms.empty()},{"cached_seek_ms",cached_seek},{"frame_gate_passed",frame_gate},
           {"viewport_export_pose_tint_parity",true},
          {"max_scene_items",double(max_items)},{"max_scene_retained_bytes",double(retained_bytes)},
          {"private_bytes_before",double(memory_before)},{"private_bytes_after",double(memory_after)},
          {"source_path_evaluations",double(after.source_path_evaluations-before.source_path_evaluations)},
          {"path_cache_misses",double(after.path_misses-before.path_misses)},
          {"surface_allocations",double(after.surface_allocations-before.surface_allocations)}});
    }
  } catch (const std::exception& exception) {
    passed = false; error = QString::fromUtf8(exception.what());
    std::fprintf(stderr,"Particle desktop qualification: %s\n",exception.what());
  }
  playback.set_mode(previous_mode);
  QJsonObject report{{"passed",passed},{"error",error},{"phases",phases},{"fps",60},{"seed",424242},
      {"hardware",QSysInfo::machineHostName()},{"cpu_architecture",QSysInfo::currentCpuArchitecture()},
      {"kernel",QSysInfo::kernelVersion()},{"window_width",width()},{"window_height",height()},
      {"dpr",devicePixelRatioF()},{"screen_hz",screen()->refreshRate()},
      {"unmeasured","allocator churn, renderer GPU completion; solver/cold replay measured by particle integration --stress"}};
  QFile file(output+"/report.json");
  if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson()) <= 0) {
    passed = false; std::fprintf(stderr,"Particle qualification report could not be written\n");
  }
  QApplication::exit(passed ? 0 : 1);
}
} // namespace vecto_desktop
