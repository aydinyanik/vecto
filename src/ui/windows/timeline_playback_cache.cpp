#include "timeline_playback_cache.hpp"
#include "attribute_tooltips.hpp"
#include "fx_bake_jobs.hpp"
#include "ui_theme.hpp"
#include "ui_theme_colors.hpp"
#include "ui_theme_palette.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "visible_timer.hpp"
#include <optional>
#include <utility>

namespace vecto::ui::windows {

QToolButton* playback_cache_button(core::EditorServices& editor, QWidget* parent) {
  initialize_playback_cache_preferences();
  auto* button = new MenuButton(parent); button->setObjectName("timelinePlaybackCache");
  button->setText(QStringLiteral("Cache")); button->setAccessibleName(QStringLiteral("Playback cache"));
  button->setPopupMode(QToolButton::InstantPopup);
  button->setFixedWidth(button->fontMetrics().horizontalAdvance(QStringLiteral("Cache: Building")) + 42);
  auto* menu = new QMenu(button); button->setMenu(menu);
  auto* modes = new QActionGroup(menu); modes->setExclusive(true);
  const QStringList names{QStringLiteral("Off"), QStringLiteral("Vectors + Effects"), QStringLiteral("Full Frames")};
  for (int i = 0; i < names.size(); ++i) {
    auto* action = menu->addAction(names[i]); action->setCheckable(true); action->setData(i); modes->addAction(action);
    action->setObjectName(QStringLiteral("playbackCacheMode%1").arg(i));
    QObject::connect(action, &QAction::triggered, button, [i] { set_playback_cache_mode(static_cast<core::PlaybackCacheMode>(i)); });
  }
  menu->addSeparator();
  // Full Frames resolution: the viewport at its zoom, or the active artboard at its
  // output resolution (rendered like export, so Output reuses HQ frames).
  menu->setToolTipsVisible(true);
  auto* resolutions = new QActionGroup(menu); resolutions->setExclusive(true);
  const std::pair<QString, QString> resolution_items[]{
      {QStringLiteral("Canvas Zoom Resolution"), QStringLiteral("Full Frames cache the viewport at the current zoom; zooming or panning rebuilds them.")},
      {QStringLiteral("Output Resolution"), QStringLiteral("Full Frames cache the active artboard at its render setting's output resolution with the export "
          "renderer. Zoom and pan keep them, other artboards stay paused during playback, and with HQ on Output reuses them.")}};
  for (int i = 0; i < 2; ++i) {
    auto* action = menu->addAction(resolution_items[i].first); action->setToolTip(resolution_items[i].second);
    action->setCheckable(true); action->setData(i); resolutions->addAction(action);
    action->setObjectName(QStringLiteral("playbackCacheResolution%1").arg(i));
    QObject::connect(action, &QAction::triggered, button, [i] {
      set_playback_cache_resolution(static_cast<core::PlaybackCacheResolution>(i));
    });
  }
  menu->addSeparator();
  auto* during_playback = menu->addAction(QStringLiteral("Cache During Playback"));
  during_playback->setObjectName("timelinePlaybackCacheDuringPlayback");
  during_playback->setToolTip(attribute_tooltip(QStringLiteral("timelinePlaybackCacheDuringPlayback")));
  during_playback->setCheckable(true);
  QObject::connect(during_playback, &QAction::toggled, button, [](bool enabled) { set_playback_cache_fill_during_playback(enabled); });
  auto* fill = menu->addAction(QStringLiteral("Cache Playback Range"));
  fill->setObjectName("playbackCacheFill");
  QObject::connect(fill, &QAction::triggered, button, [&editor] {
    const auto range = editor.timeline.preview_playback() ? editor.timeline.preview_timeline() : editor.timeline.active_timeline();
    editor.timeline.cache_playback_range(range.playback_start, range.playback_end);
  });
  auto* cancel = menu->addAction(QStringLiteral("Cancel Caching"));
  cancel->setObjectName("playbackCacheCancel");
  QObject::connect(cancel, &QAction::triggered, button, [&editor] { editor.timeline.cancel_playback_caching(); });
  auto* clear = menu->addAction(QStringLiteral("Clear Playback Cache"));
  clear->setObjectName("playbackCacheClear");
  QObject::connect(clear, &QAction::triggered, button, [&editor] {
    if (const auto session = editor.timeline.playback_session()) core::PlaybackCache::instance().clear(session->id);
  });
  const auto sync = [button, modes, resolutions, during_playback, fill, cancel, &editor] {
    const auto preferences = core::PlaybackCache::instance().preferences();
    const auto mode = preferences.mode;
    for (auto* action : modes->actions()) action->setChecked(action->data().toInt() == int(mode));
    for (auto* action : resolutions->actions()) action->setChecked(action->data().toInt() == int(preferences.resolution));
    resolutions->setEnabled(mode == core::PlaybackCacheMode::full_frames);
    { const QSignalBlocker block(during_playback); during_playback->setChecked(preferences.fill_during_playback); }
    during_playback->setEnabled(mode != core::PlaybackCacheMode::off);
    const auto session = editor.timeline.playback_session();
    fill->setEnabled(mode != core::PlaybackCacheMode::off && editor.session.document_open());
    cancel->setEnabled(session && (session->building || session->rendering));
    const auto status = mode == core::PlaybackCacheMode::off ? QStringLiteral("Off") :
        session && (session->building || session->rendering) ? QStringLiteral("Building") :
        session && session->budget_limited ? QStringLiteral("Partial") :
        session && session->idle_suspended ? QStringLiteral("Paused") : QStringLiteral("Idle");
    button->setText(QStringLiteral("Cache: %1").arg(status));
    // Publish only changes: the poll must not resend tooltip events every tick.
    if (const auto tip = playback_cache_status(editor.timeline.playback_context()); tip != button->toolTip()) {
      button->setToolTip(tip); button->setAccessibleDescription(tip);
    }
  };
  QObject::connect(menu, &QMenu::aboutToShow, button, sync);
  QObject::connect(menu, &QMenu::triggered, button, sync);
  // A hidden status button has nothing to show; menu opening syncs it directly.
  auto* timer = new QTimer(button); timer->setInterval(250);
  QObject::connect(timer, &QTimer::timeout, button, sync); run_while_visible(timer, button); sync();
  return button;
}

QPushButton* playback_quality_button(QWidget* parent) {
  initialize_playback_cache_preferences();
  auto* button = new QPushButton(QStringLiteral("HQ"), parent);
  button->setObjectName(QStringLiteral("timelinePlaybackCacheQuality"));
  button->setAccessibleName(QStringLiteral("High quality playback cache"));
  button->setToolTip(QStringLiteral("High quality cache: cached frames render at Final quality, like export.\n"
      "Off: cache at Interactive playback quality (faster to build, lower quality)."));
  button->setCheckable(true);
  button->setChecked(core::PlaybackCache::instance().preferences().high_quality);
  QObject::connect(button, &QPushButton::toggled, button, [](bool enabled) { set_playback_cache_high_quality(enabled); });
  return button;
}

bool playback_cache_ram_full(const core::EditorServices& editor) {
  const auto session = editor.timeline.playback_session();
  if (!session || !session->budget_limited) return false;
  const auto metrics = core::PlaybackCache::instance().metrics();
  // Within 3% of the budget: the remaining room cannot hold another frame.
  return metrics.ram_limit && metrics.ram >= metrics.ram_limit - metrics.ram_limit / 33;
}
// Cached frames use the theme accent; Slate's bright accent is too intense for a
// long, always-visible strip, so it uses a calmer steel blue.
QColor cached_frame_color(const QWidget& widget) {
  if (effective_ui_theme(&widget) == UiTheme::Slate) return QColor("#4A78A8");
  return theme_color(QColor("#a47e49"), &widget);
}

namespace {

// Frames whose 3D particle simulation is kept but which render again: per theme, a color that
// fits it and stands apart from its cached frames (the theme accent) and the strip.
QColor kept_simulation_color(const QWidget& widget, const QColor& cached) {
  switch (effective_ui_theme(&widget)) {
    case UiTheme::Dark: return QColor("#5e9be0");      // blue beside the gold
    case UiTheme::Light:
    case UiTheme::LatteAmber: return QColor("#3a6ea5");  // ink blue beside warm accents
    case UiTheme::Midnight: return QColor("#4fd6c8");  // aqua beside the periwinkle accent
    case UiTheme::Ocean: return QColor("#6aa8ff");     // sky blue beside the teal accent
    case UiTheme::Orchid: return QColor("#ff6fae");    // rose beside the lilac accent
    case UiTheme::Sky: return QColor("#c9562b");       // coral beside the blue accent
    case UiTheme::Slate: return QColor("#f2b84b");     // amber beside the blue accent
    case UiTheme::NeutralDark: return QColor("#5b9bea");  // its selection blue, brighter
    case UiTheme::Custom: break;
  }
  const bool blue_accent = cached.hslHue() >= 180 && cached.hslHue() <= 260 && cached.hslSaturationF() > .3f;
  return QColor(blue_accent ? "#f2b84b" : "#5b9bea");
}
// Interaction trace (docs/workflows/interaction-trace.md): the cached runs this strip shows.
void trace_coverage(const std::vector<core::PlaybackCoverageRun>& runs) {
  if (!core::interaction_trace_enabled()) return;
  static constexpr const char* kStates[]{"missing", "vectors", "resident", "disk", "previous_view", "simulation"};
  std::string text;
  for (const auto& run : runs) {
    if (!text.empty()) text += ',';
    text += std::to_string(run.first) + "-" + std::to_string(run.last) + ":" + kStates[std::size_t(run.state)];
  }
  core::interaction_trace("COVERAGE", "runs=%s", text.empty() ? "none" : text.c_str());
}
std::optional<std::pair<std::int32_t, std::int32_t>> cached_preview_span(const core::EditorServices& editor) {
  auto& cache = core::PlaybackCache::instance();
  auto context = editor.timeline.playback_context(); context.quality = cache.quality(); context.frame = 0;
  const auto range = editor.timeline.preview_playback() ? editor.timeline.preview_timeline() : editor.timeline.active_timeline();
  const auto playhead = editor.timeline.current_frame();
  std::optional<std::pair<std::int32_t, std::int32_t>> span;
  for (const auto& run : cache.coverage_runs(context, range.playback_start, range.playback_end)) {
    if (run.state != core::PlaybackCoverage::resident) continue;
    if (run.first <= playhead && playhead <= run.last) { span = {run.first, run.last}; break; }
    if (!span && run.first == range.playback_start) span = {run.first, run.last};
  }
  if (span && span->first == range.playback_start && span->second == range.playback_end) return {};
  return span;
}
}  // namespace
bool can_trim_preview_range_to_cache(const core::EditorServices& editor) { return bool(cached_preview_span(editor)); }
core::ActionResult trim_preview_range_to_cache(core::EditorServices& editor) {
  const auto span = cached_preview_span(editor);
  if (!span) return {false, "No shorter run of cached frames to trim the preview range to"};
  auto result = editor.timeline.set_preview_range(span->first, span->second);
  if (result.ok && !editor.timeline.preview_playback()) result = editor.timeline.set_preview_playback(true);
  return result;
}

void TimelinePlaybackCoverage::paint(QPainter& painter, const core::EditorServices& editor, QRect rect, QWidget& widget,
                                     std::pair<std::uint64_t,std::uint64_t> particle_replay) {
  MotionPathUiStageScope stage("coverage.context");
  auto& cache = core::PlaybackCache::instance(); auto context = editor.timeline.playback_context();
  // The strip describes cached playback at the cache quality (Final with High
  // Quality); lower-quality live drafts never masquerade as cached frames.
  context.quality = cache.quality();
  context.frame = 0; // Coverage identity is independent of the moving playhead.
  const auto range = editor.timeline.preview_timeline(); const auto revision = cache.metrics().revision;
  const auto identity = context.key(core::PlaybackCacheKind::frame, cache.view(context));
  stage.next("coverage.query");
  if (identity != identity_ || revision != revision_ || range.playback_start != first_ || range.playback_end != last_) {
    first_ = range.playback_start; last_ = range.playback_end; revision_ = revision; identity_ = identity;
    runs_ = cache.coverage_runs(context, first_, last_);
    trace_coverage(runs_);
    stage.next("coverage.description");
    std::uint64_t vectors{}, resident{}, disk{}, previous_view{}, simulation{};
    for (const auto& run : runs_) {
      auto& count = run.state == core::PlaybackCoverage::resident ? resident : run.state == core::PlaybackCoverage::disk ? disk :
          run.state == core::PlaybackCoverage::previous_view ? previous_view :
          run.state == core::PlaybackCoverage::simulation ? simulation : vectors;
      count += std::int64_t(run.last) - run.first + 1;
    }
    description_ = QStringLiteral("%1. Coverage: %2 vectors; %3 vectors + effects / display-resident; %4 disk-only; %5 retained for a previous view; %6 with kept 3D particle simulations. Solid: resident. Dotted: vectors retained; the current view may still need evaluation or rendering. Hatched: disk. Second color (blue in Dark and Neutral Dark): the frame renders again without replaying its 3D particle simulation. Gaps render on demand.")
        .arg(playback_cache_status(context)).arg(qulonglong(vectors)).arg(qulonglong(resident)).arg(qulonglong(disk)).arg(qulonglong(previous_view))
        .arg(qulonglong(simulation));

  }
  stage.next("coverage.paint");
  painter.fillRect(rect, theme_color(QColor("#292d2b"), &widget));
  const auto x = [&](double frame) { return rect.left() + (frame-first_) / std::max(1.0, double(last_)-first_) * std::max(1, rect.width()); };
  // A selected FX Baker shows its stored frames instead: solid baked, dotted stale, gaps missing.
  const auto& selected = editor.session.selected_effect();
  const auto* baker = selected && editor.session.document_open() ? editor.session.document().effects.effect_entries(selected->definition, selected->effect) : nullptr;
  if (baker && std::ranges::any_of(*baker, [&](const auto& e) { return e.id == selected->effect && e.type == core::EffectType::fx_baker; })) {
    const auto generation = FxBakeJobs::instance().generation() + editor.session.document().mutation_revision();
    if (baker_generation_ != generation || baker_effect_ != selected->effect.text()) {
      baker_generation_ = generation; baker_effect_ = selected->effect.text();
      baker_states_ = FxBakeJobs::instance().frame_states(editor, *selected);
      std::size_t counts[3]{};
      for (const auto& [frame, state] : baker_states_) ++counts[std::size_t(state)];
      baker_description_ = QStringLiteral("FX Baker: %1 baked, %2 stale, %3 missing frames. Solid: baked. Dotted: stale, computed live. Gaps: not baked.")
          .arg(counts[1]).arg(counts[2]).arg(counts[0]);
    }
    for (std::size_t i = 0; i < baker_states_.size();) {
      // One run per span of consecutive frames in the same state, like the cache coverage.
      const auto [first, state] = baker_states_[i];
      auto last = first;
      while (++i < baker_states_.size() && baker_states_[i].second == state && baker_states_[i].first == last + 1) ++last;
      if (state == FxBakeFrameState::missing) continue;
      const int left = std::max(rect.left(), int(std::ceil(x(double(first) - 0.5))));
      const int right = std::min(rect.right()+1, int(std::floor(x(double(last) + 0.5))));
      if (right <= left) continue;
      QBrush brush(cached_frame_color(widget));
      if (state == FxBakeFrameState::stale) brush.setStyle(Qt::Dense4Pattern);
      painter.fillRect(QRect(left, rect.top(), right-left, rect.height()), brush);
    }
    status_description_ = baker_description_;
    return;
  }
  const auto cached = cached_frame_color(widget);
  const auto simulation = kept_simulation_color(widget, cached);
  for (const auto& run : runs_) {
    // A pixel is ready only when its entire frame interval is covered. This
    // intentionally leaves subpixel gaps instead of exaggerating completeness.
    const int left = std::max(rect.left(), int(std::ceil(x(run.first - 0.5))));
    const int right = std::min(rect.right()+1, int(std::floor(x(run.last + 0.5))));
    if (right <= left) continue;
    QBrush brush(run.state == core::PlaybackCoverage::simulation ? simulation : cached);
    if (run.state == core::PlaybackCoverage::disk) brush.setStyle(Qt::BDiagPattern);
    if (run.state == core::PlaybackCoverage::vectors || run.state == core::PlaybackCoverage::previous_view) brush.setStyle(Qt::Dense4Pattern);
    painter.fillRect(QRect(left, rect.top(), right-left, rect.height()), brush);
  }
  QString tip=description_;
  if(particle_replay.second) {
    const double fraction=std::clamp(double(particle_replay.first)/double(particle_replay.second),0.,1.);
    // Replay progress belongs to the accessible status; never obscure playback residency.
    tip+=QStringLiteral("\n3D particles: %1% (%2 / %3 simulation ticks complete). %4")
        .arg(int(fraction*100)).arg(qulonglong(particle_replay.first)).arg(qulonglong(particle_replay.second))
        .arg(particle_replay.first==particle_replay.second?QStringLiteral("Finishing the image."):
            QStringLiteral("Replaying simulation; the previous image remains visible."));
  }
  widget.setProperty("particleReplayCompleted",qulonglong(particle_replay.first));
  widget.setProperty("particleReplayTarget",qulonglong(particle_replay.second));
  status_description_=tip;

}

QString TimelinePlaybackCoverage::description() const { return status_description_; }

}  // namespace vecto::ui::windows
