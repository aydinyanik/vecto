#include "product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QTimer>

#include <utility>

// Spot Healing on the canvas. Dabs solve within a budget while the stroke paints, so the
// result follows the pen. Pen-up commits what the canvas shows, and the full-resolution
// solve finishes on the stroke's own worker and joins that undo step, so neither a large
// stroke nor Try Another ever stalls the UI.
namespace vecto::ui::windows {
namespace {
// An edit in progress holds its own copy of the document: try again after it ends.
constexpr int kRetryWhileEditingMs = 50;
}  // namespace

void ProductCanvas::finish_heal_stroke() {
  auto& gesture = *paint_field_gesture_;
  gesture.dabber->finish(gesture.pending_ops);
  gesture.raster->submit(std::exchange(gesture.pending_ops, {}));
  // A click has shown nothing yet, and an undo step needs a result to hold.
  gesture.raster->wait_for_publication();
  core::ActionResult result{true, {}};
  if (auto tiles = gesture.raster->take_published())
    result = editor_.paint_layers.stream_paint_layer_tiles(gesture.field, std::move(*tiles));
  if (result.ok) {
    result = editor_.session.commit_transaction();
  } else {
    (void)editor_.session.cancel_transaction();
  }
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return;
  }
  const auto* layer = editor_.session.document().raster.find_paint_layer(gesture.field);
  if (!layer) return;
  HealRun run;
  run.layer = gesture.field;
  run.base = std::move(gesture.heal_base);
  run.shown = layer->tiles;
  run.settings = std::move(gesture.heal_settings);
  run.format = gesture.heal_format;
  run.ops = gesture.raster->submitted();
  refine_heal_in_background(std::move(run), std::move(gesture.raster));
}

void ProductCanvas::refine_heal_in_background(HealRun run, std::unique_ptr<core::PaintStrokeWorker> worker) {
  const auto generation = ++heal_generation_;
  pending_heal_ = PendingHeal{std::move(run), std::move(worker), generation};
  pending_heal_->worker->finish_in_background([this, generation] {
    QMetaObject::invokeMethod(this, [this, generation] { apply_pending_heal(generation); }, Qt::QueuedConnection);
  });
}

void ProductCanvas::apply_pending_heal(std::uint64_t generation) {
  if (!pending_heal_ || pending_heal_->generation != generation) return;
  if (editor_.session.transaction_active()) {
    QTimer::singleShot(kRetryWhileEditingMs, this, [this, generation] { apply_pending_heal(generation); });
    return;
  }
  auto pending = std::move(*pending_heal_);
  pending_heal_.reset();
  auto tiles = pending.worker->take_finished();
  if (pending.worker->heal_found_no_sources()) {
    status_changed_(QStringLiteral("Nothing around the stroke to heal from. On an empty layer, turn on Sample All Layers"));
    return;
  }
  auto run = std::move(pending.run);
  const auto kept = tiles;
  // Undo or another edit reached the layer first: its pixels stand.
  if (!editor_.paint_layers.refine_paint_layer_tiles(run.layer, run.shown, std::move(tiles))) return;
  run.shown = kept;
  last_heal_ = std::move(run);
  submit_scene_and_overlays();
  changed_();
  if (paint_field_brush_changed()) paint_field_brush_changed()();
}

void ProductCanvas::settle_pending_heal() {
  if (!pending_heal_) return;
  // take_finished() inside waits for the worker; a transaction cannot be open here.
  apply_pending_heal(pending_heal_->generation);
}

bool ProductCanvas::can_try_another_heal() const {
  return last_heal_.has_value() || pending_heal_.has_value();
}

void ProductCanvas::try_another_heal() {
  settle_pending_heal();
  if (!last_heal_) {
    status_changed_(QStringLiteral("Heal something first: Try Another changes the last healed stroke"));
    return;
  }
  const auto* layer = editor_.session.document().raster.find_paint_layer(last_heal_->layer);
  if (!layer || layer->tiles != last_heal_->shown) {
    last_heal_.reset();
    status_changed_(QStringLiteral("The healed stroke has changed since: heal it again to try another result"));
    if (paint_field_brush_changed()) paint_field_brush_changed()();
    return;
  }
  auto run = std::move(*last_heal_);
  last_heal_.reset();
  ++run.settings.heal.variation;
  auto worker = std::make_unique<core::PaintStrokeWorker>(run.base, run.format, run.settings, [] {});
  worker->submit(run.ops);
  refine_heal_in_background(std::move(run), std::move(worker));
}

}  // namespace vecto::ui::windows
