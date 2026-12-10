#include "vecto/core/evaluation_session.hpp"
#include "vecto/application/histogram.hpp"
#include "vecto/core/physics_evaluation.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>

namespace vecto::core {

EvaluationSession::EvaluationSession() {
  evaluator_.retain_barcode_runtime_ = true;
}
EvaluationSession::~EvaluationSession() = default;

RectangleEvaluator& EvaluationSession::evaluator() {
  if (worker_.wait_idle() && continuous()) ++continuous_waits_;
  (void)adopt();
  return evaluator_;
}

bool EvaluationSession::set_quality(EvaluationQuality quality) {
  if (settings_.quality == quality) return false;
  settings_.quality = quality;
  if (worker_.idle()) evaluator_.set_quality(quality);
  return true;
}

bool EvaluationSession::set_view_scale(double scale) {
  if (!std::isfinite(scale) || scale <= 0.0 || settings_.view_scale == scale) return false;
  settings_.view_scale = scale;
  if (worker_.idle()) (void)evaluator_.set_view_scale(scale);
  return true;
}

bool EvaluationSession::set_fx_stage_preview(std::vector<FxStagePreviewSource> sources) {
  if (settings_.fx_stage_preview == sources) return false;
  settings_.fx_stage_preview = std::move(sources);
  if (worker_.idle()) evaluator_.set_fx_stage_preview(settings_.fx_stage_preview);
  return true;
}

bool EvaluationSession::set_material_channel_preview(std::vector<MaterialChannelRequest> requests) {
  if (settings_.material_channel_preview == requests) return false;
  settings_.material_channel_preview = std::move(requests);
  if (worker_.idle()) evaluator_.set_material_channel_preview(settings_.material_channel_preview);
  return true;
}

bool EvaluationSession::set_graph_channel_view(const Uuid& object, GraphChannelView view) {
  auto& views = settings_.graph_channel_views;
  const auto found = views.find(object);
  if (view.main()) {
    if (found == views.end()) return false;
    views.erase(found);
  } else {
    if (found != views.end() && found->second == view) return false;
    views.insert_or_assign(object, std::move(view));
  }
  if (worker_.idle()) evaluator_.set_graph_channel_views(views);
  return true;
}

bool EvaluationSession::set_canvas_isolation(CanvasIsolation isolation) {
  if (settings_.canvas_isolation == isolation) return false;
  settings_.canvas_isolation = std::move(isolation);
  if (worker_.idle()) evaluator_.set_canvas_isolation(settings_.canvas_isolation);
  return true;
}

bool EvaluationSession::include_canvas_isolation_roots(const std::vector<Uuid>& roots) {
  if (!settings_.canvas_isolation.active() || roots.empty()) return false;
  auto isolation = settings_.canvas_isolation;
  for (const auto& root : roots)
    if (std::ranges::find(isolation.roots, root) == isolation.roots.end())
      isolation.roots.push_back(root);
  return set_canvas_isolation(std::move(isolation));
}

bool EvaluationSession::set_playback_view(std::string view) {
  if (worker_.idle()) {
    settings_.playback_view = applied_playback_view_ = view;
    // A histogram that appeared over a cached interaction-only scene needs a complete one.
    evaluator_.set_stage_inspection(vecto::application::HistogramService::instance().watching());
    return evaluator_.set_playback_view(std::move(view));
  }
  if (settings_.playback_view == view) return false;
  settings_.playback_view = std::move(view);
  return true;  // the next job applies it
}

void EvaluationSession::defer_playback_retention() {
  if (worker_.idle()) evaluator_.defer_playback_retention();
  else defer_retention_.store(true);
}

void EvaluationSession::apply(const EvaluationSettings& settings) {
  if (defer_retention_.exchange(false)) evaluator_.defer_playback_retention();
  evaluator_.set_quality(settings.quality);
  evaluator_.set_canvas_isolation(settings.canvas_isolation);
  evaluator_.set_fx_stage_preview(settings.fx_stage_preview);
  evaluator_.set_material_channel_preview(settings.material_channel_preview);
  evaluator_.set_graph_channel_views(settings.graph_channel_views);
  (void)evaluator_.set_view_scale(settings.view_scale);
  // Only a changed view: the playback cache retires range work keyed to an older one.
  if (settings.playback_view != applied_playback_view_)
    (void)evaluator_.set_playback_view(applied_playback_view_ = settings.playback_view);
}

FrameSnapshot EvaluationSession::snapshot(std::optional<EvaluationWarning> warning, bool editor_warning) {
  FrameSnapshot result;
  result.generation = ++generation_;
  result.scene = evaluator_.scene();
  result.corner_pins = SceneCornerPins(result.scene);
  if (const auto* sampled = evaluator_.frame_document()) result.sampled = *sampled;
  if (const auto* scope = evaluator_.frame_scope()) result.scope = *scope;
  result.totals = evaluator_.totals();
  result.quality = evaluator_.quality();
  if (const auto* camera = evaluator_.editor_camera()) result.camera = std::make_shared<const EditorCameraView>(*camera);
  result.rig_chains = evaluator_.rig_chains();
  result.constraint_tags = evaluator_.object_constraints().tags;
  result.physics_pending = evaluator_.physics_pending();
  result.optical_flow_pending = evaluator_.optical_flow_pending();
  if (const auto context = evaluator_.playback_context(); context.session_id != 0)
    result.rendered_state = context.evaluation + '|' + std::to_string(context.session_id) + ':' +
        std::to_string(context.source) + ':' + std::to_string(context.publication) + '@' +
        std::to_string(std::bit_cast<std::uint64_t>(context.frame));
  result.physics_definitions = evaluator_.shared_physics_definitions();
  result.physics_meshes = evaluator_.physics_meshes();
  result.physics_motors = evaluator_.physics_motors();
  result.physics_constraints = evaluator_.physics_constraints();
  result.physics_clone_poses = evaluator_.physics_clone_poses();
  result.physics_masses = evaluator_.physics_masses();
  result.graph_evaluation = evaluator_.graph_evaluation();
  result.warning = std::move(warning);
  result.editor_warning = editor_warning;
  return result;
}

void EvaluationSession::publish(FrameSnapshot snapshot) {
  std::function<void()> callback;
  {
    const std::scoped_lock lock(published_mutex_);
    // The UI never saw the replaced frame, so this one's damage does not cover what it changed.
    snapshot.skipped = published_ != nullptr || snapshot.skipped;
    published_ = std::make_unique<FrameSnapshot>(std::move(snapshot));
    callback = on_published_;
  }
  if (callback) callback();
}

bool EvaluationSession::adopt() {
  std::unique_ptr<FrameSnapshot> latest;
  {
    const std::scoped_lock lock(published_mutex_);
    latest = std::move(published_);
  }
  if (!latest) return false;
  if (latest->skipped) {
    latest->scene.full_redraw = true;
    latest->scene.dirty_region.reset();
    latest->scene.dirty_item_indices.clear();
  }
  // Move-assign into the stable objects: references into frame_ stay valid with the new content.
  frame_.generation = latest->generation;
  frame_.scene = std::move(latest->scene);
  frame_.corner_pins = std::move(latest->corner_pins);
  if (latest->sampled) {
    if (frame_.sampled) *frame_.sampled = std::move(*latest->sampled);
    else frame_.sampled = std::move(latest->sampled);
  } else frame_.sampled.reset();
  frame_.scope = std::move(latest->scope);
  frame_.totals = latest->totals;
  frame_.quality = latest->quality;
  frame_.camera = std::move(latest->camera);
  frame_.rig_chains = std::move(latest->rig_chains);
  frame_.constraint_tags = std::move(latest->constraint_tags);
  frame_.physics_pending = latest->physics_pending;
  frame_.optical_flow_pending = latest->optical_flow_pending;
  frame_.rendered_state = std::move(latest->rendered_state);
  frame_.physics_definitions = std::move(latest->physics_definitions);
  frame_.physics_meshes = std::move(latest->physics_meshes);
  frame_.physics_motors = std::move(latest->physics_motors);
  frame_.physics_constraints = std::move(latest->physics_constraints);
  frame_.physics_clone_poses = std::move(latest->physics_clone_poses);
  frame_.physics_masses = std::move(latest->physics_masses);
  frame_.graph_evaluation = std::move(latest->graph_evaluation);
  frame_.warning = latest->warning;
  frame_.skipped = latest->skipped;
  if (latest->editor_warning) evaluation_warning = std::move(latest->warning);
  (void)image_defects.record(frame_.scene);
  return true;
}

void EvaluationSession::set_published_callback(std::function<void()> callback) {
  (void)worker_.wait_idle();
  const std::scoped_lock lock(published_mutex_);
  on_published_ = std::move(callback);
}

void EvaluationSession::run(const Job& job, bool editor_warning) {
  const auto settings = settings_;
  worker_.run([&] {
    apply(settings);
    auto warning = job(evaluator_);
    publish(snapshot(std::move(warning), editor_warning));
  });
  (void)adopt();
}

void EvaluationSession::post(Job job) {
  worker_.post([this, settings = settings_, job = std::move(job)] {
    apply(settings);
    auto warning = job(evaluator_);
    publish(snapshot(std::move(warning), true));
  });
}

std::optional<EvaluationWarning> EvaluationSession::run_candidate(const Job& job, const Job& restore) {
  std::optional<EvaluationWarning> warning;
  const auto settings = settings_;
  std::unique_ptr<FrameSnapshot> prepared;
  worker_.run([&] {
    apply(settings);
    try {
      warning = job(evaluator_);
      if (!warning) prepared = std::make_unique<FrameSnapshot>(snapshot({}, true));
      else (void)restore(evaluator_);
    } catch (...) {
      (void)restore(evaluator_);
      throw;
    }
  });
  if (!warning) {
    // Allocate before publication. This synchronous compound needs no callback:
    // its caller performs one shell refresh, after committing intent and history.
    {
      const std::scoped_lock lock(published_mutex_);
      prepared->skipped = published_ != nullptr;
      published_ = std::move(prepared);
    }
    (void)adopt();
  }
  return warning;
}

}  // namespace vecto::core
