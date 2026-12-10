#include "motion_profile_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "../field_menu_command.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {
MotionProfileGesture::MotionProfileGesture(QWidget* owner, core::EditorServices& editor, Command command)
    : owner_(owner), editor_(editor), command_(std::move(command)),
      updates_(owner, [this](QPointF p) { apply(p); }) {}

MotionProfileGesture::~MotionProfileGesture() {
  updates_.discard();
  if (active() && valid_context()) (void)editor_.session.cancel_transaction();
}

bool MotionProfileGesture::valid_context() const {
  return editor_.session.transaction_active() && session_ == editor_.session.document_session_generation() &&
      artboard_ == editor_.session.active_artboard_id() && owners_ == editor_.session.selection().ordered &&
      selection_ == editor_.timeline.timeline_selection().keys;
}

bool MotionProfileGesture::begin(const MotionProfileControl& h, QPointF point) {
  if (active() || h.targets.empty()) return false;
  editor_.motion.end_motion_audition();
  tracks_.clear();
  for (const auto& target : h.targets) {
    const auto* track = editor_.session.document().find_container_animation_track(target.ref.track);
    if (!track) return false;
    tracks_.push_back(*track);
  }
  const auto result = editor_.timeline.begin_key_transaction("Adjust Procedural Motion");
  if (!result.ok) { command_(result); return false; }
  session_ = editor_.session.document_session_generation(); artboard_ = editor_.session.active_artboard_id();
  owners_ = editor_.session.selection().ordered; selection_ = editor_.timeline.timeline_selection().keys;
  control_ = h; origin_ = point; updates_.begin_gesture(); owner_->grabMouse();
  return true;
}

void MotionProfileGesture::move(QPointF p) { if (active()) updates_.offer(p); }

void MotionProfileGesture::finish(QPointF p) {
  if (!active()) return;
  updates_.flush(p);
  if (!active()) return;
  const bool valid = valid_context();
  updates_.discard(); control_.reset(); tracks_.clear();
  if (QWidget::mouseGrabber() == owner_) owner_->releaseMouse();
  if (valid) command_(editor_.session.commit_transaction());
}

void MotionProfileGesture::cancel() {
  if (!active()) return;
  updates_.discard();
  const bool owns_transaction = session_ == editor_.session.document_session_generation() && editor_.session.transaction_active();
  control_.reset(); tracks_.clear();
  if (QWidget::mouseGrabber() == owner_) owner_->releaseMouse();
  if (owns_transaction) command_(editor_.session.cancel_transaction());
}

void MotionProfileGesture::apply(QPointF point) {
  if (!active()) return;
  if (!valid_context()) { cancel(); return; }
  const auto& h = *control_;
  const auto delta = point - origin_;
  const double dt = delta.x() / h.pixels_per_frame / (h.last-h.first);
  std::vector<core::MotionCommands::MotionProfileEdit> edits;
  for (std::size_t i = 0; i < h.targets.size(); ++i) {
    const auto& target = h.targets[i];
    auto p = target.procedure; auto c = target.connection;
    if (h.kind == 5 || h.kind == 6) {
      if (h.kind == 5) c.left = std::clamp(c.left + dt, .05, c.right-core::kMotionConnectionGap);
      else c.right = std::clamp(c.right + dt, c.left+core::kMotionConnectionGap, .95);
      edits.push_back({target.ref, false, {}, c}); continue;
    }
    if (h.kind == 0) p.departure = std::clamp(p.departure + dt, .01, .98-p.arrival);
    if (h.kind == 1) p.arrival = std::clamp(p.arrival - dt, .01, .98-p.departure);
    if (h.kind == 2) {
      p.amount = std::clamp(p.amount+delta.x()/h.pixels_per_amount, 0.0, 3.0);
    }
    if (h.kind == 7) {
      if (dt != 0) {
        auto key = *std::ranges::find(tracks_[i].keys, target.ref.key, &core::AnimationKey::id);
        const double desired = core::animation_motion_feature_time(key, h.departure, p.peak_time) + dt;
        double lo = .1, hi = .9;
        for (int j = 0; j < 28; ++j) {
          p.peak_time = (lo+hi)/2;
          (h.departure ? key.departure_procedure : key.procedure) = p;
          if (core::animation_motion_feature_time(key, h.departure, p.peak_time) < desired) lo = p.peak_time;
          else hi = p.peak_time;
        }
        p.peak_time = (lo+hi)/2;
      }
    }
    if (h.kind == 3 && dt != 0) {
      auto track = tracks_[i];
      const auto index = static_cast<std::size_t>(std::ranges::find(track.keys, target.ref.key, &core::AnimationKey::id)-track.keys.begin());
      const auto rebound = core::animation_tail_extremum(track, index);
      if (rebound) {
        const double desired = rebound->x + dt*(h.last-h.first);
        double lo = 1, hi = 8, best = p.oscillations, error = std::numeric_limits<double>::infinity();
        for (int j = 0; j < 24; ++j) {
          p.oscillations = (lo+hi)/2;
          (h.departure ? track.keys[index].departure_procedure : track.keys[index].procedure) = p;
          const auto feature = core::animation_tail_extremum(track, index);
          if (!feature) { hi = p.oscillations; continue; }
          if (std::abs(feature->x-desired) < error) { error = std::abs(feature->x-desired); best = p.oscillations; }
          if (feature->x > desired) lo = p.oscillations; else hi = p.oscillations;
        }
        p.oscillations = best;
      } else p.oscillations = std::clamp(p.oscillations-dt*4, 1.0, 8.0);
    }
    if (h.kind == 4) p.tail = std::clamp(p.tail+dt, 0.0, 10.0);
    edits.push_back({target.ref, h.departure, p, {}});
  }
  const auto result = editor_.motion.stream_motion_profiles(edits);
  if (!result.ok) cancel();
  command_(result);
}

void MotionProfileGesture::reset(const MotionProfileControl& h) {
  std::vector<core::MotionCommands::MotionProfileEdit> edits;
  const core::AnimationProcedure defaults;
  const core::AnimationMotionConnection connection;
  for (const auto& t : h.targets) {
    auto p = t.procedure; auto c = t.connection;
    if (h.kind == 0) p.departure = std::min(defaults.departure, .98-p.arrival);
    if (h.kind == 1) p.arrival = std::min(defaults.arrival, .98-p.departure);
    if (h.kind == 2) p.amount = defaults.amount;
    if (h.kind == 7) p.peak_time = defaults.peak_time;
    if (h.kind == 3) p.oscillations = defaults.oscillations;
    if (h.kind == 4) p.tail = defaults.tail;
    if (h.kind == 5) c.left = std::clamp(connection.left, .05, c.right-core::kMotionConnectionGap);
    if (h.kind == 6) c.right = std::clamp(connection.right, c.left+core::kMotionConnectionGap, .95);
    const bool handoff = h.kind == 5 || h.kind == 6;
    edits.push_back({t.ref, h.departure, !handoff ? std::optional{p} : std::nullopt,
        handoff ? std::optional{c} : std::nullopt});
  }
  editor_.motion.end_motion_audition();
  auto result = editor_.timeline.begin_key_transaction("Reset Motion Handle");
  if (result.ok) {
    result = editor_.motion.stream_motion_profiles(edits);
    if (result.ok) result = editor_.session.commit_transaction();
    else (void)editor_.session.cancel_transaction();
  }
  command_(result);
}

void MotionProfileGesture::append_menu(QMenu& menu, const std::vector<MotionProfileControl>& controls,
                                       std::optional<std::size_t> hit) {
  if (active() || controls.empty()) return;
  const auto revision = editor_.session.document().mutation_revision();
  const auto session = editor_.session.document_session_generation();
  const auto selected = editor_.timeline.timeline_selection().keys;
  const auto owners = editor_.session.selection().ordered;
  const auto artboard = editor_.session.active_artboard_id();
  const auto append = [&](QMenu& destination, const MotionProfileControl& h) {
    auto* action = destination.addAction(QStringLiteral("Reset to Default"));
    QObject::connect(action, &QAction::triggered, owner_, [this, h, revision, session, selected, owners, artboard] {
      ui::run_field_menu_command(owner_, owner_, [this, h, revision, session, selected, owners, artboard] {
        if (active() || revision != editor_.session.document().mutation_revision() || session != editor_.session.document_session_generation() ||
            selected != editor_.timeline.timeline_selection().keys || owners != editor_.session.selection().ordered || artboard != editor_.session.active_artboard_id()) return;
        reset(h);
      });
    });
  };
  const auto title = [](const auto& h) { return motion_profile_control_label(h).section(QStringLiteral(". "),0,0); };
  if (hit) { menu.addSection(title(controls[*hit])); append(menu, controls[*hit]); }
  else for (const auto& h : controls) append(*menu.addMenu(title(h)), h);
}
} // namespace vecto::ui::windows
