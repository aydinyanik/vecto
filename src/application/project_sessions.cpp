#include "vecto/application/project_sessions.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::application {
using namespace core;

struct ProjectSessions::State {
  struct Project {
    DocumentSession document{Document::make_new()};
    TimelineSession timeline;
    ToolSession tools;
    EvaluationSettings settings;
    std::vector<Uuid> rest_bindings;
    Project() {
      document.saved_document = document.document;
      timeline.current_frame = document.document.timeline().playback_start;
    }
  };
  EditorCore& editor;
  std::vector<std::unique_ptr<Project>> projects{1}; // Active state lives in editor.
  std::size_t active{};
  explicit State(EditorCore& value) : editor(value) {}
};

ProjectSessions::ProjectSessions(EditorCore& editor) : state_(std::make_unique<State>(editor)) {}
ProjectSessions::~ProjectSessions() = default;
std::size_t ProjectSessions::count() const { return state_->projects.size(); }
std::size_t ProjectSessions::active() const { return state_->active; }
const DocumentSession& ProjectSessions::session(std::size_t index) const {
  return index == state_->active ? state_->editor.session_ : state_->projects.at(index)->document;
}

ActionResult ProjectSessions::activate(std::size_t index) {
  auto& state = *state_;
  auto& editor = state.editor;
  if (index >= count()) return {false, "Project is no longer open"};
  if (index == state.active) return {true, {}};
  if (editor.session_.transaction || editor.session_.text_edit)
    return {false, "Finish the active edit before switching projects"};

  // Drain publications before moving their source; queued UI callbacks can only
  // adopt the new generation after this synchronous switch completes.
  auto& evaluator = editor.evaluation_.evaluator();
  evaluator.cancel_playback_caching();
  const auto generation = editor.session_.document_session_generation + 1;
  const auto history_revision = editor.session_.history_revision + 1;
  auto previous = std::make_unique<State::Project>();
  previous->settings = editor.evaluation_.settings();
  previous->rest_bindings = evaluator.rest_bindings();
  editor.timeline_.playing = false;
  editor.timeline_.preview_playback = false;
  previous->document = std::move(editor.session_);
  previous->timeline = std::move(editor.timeline_);
  // Installed fonts belong to the machine, not the project; the shared evaluator
  // also keeps its font generation across projects.
  auto fonts = std::move(editor.tools_.fonts);
  const auto font_status = editor.tools_.font_status;
  auto font_error = std::move(editor.tools_.font_error);
  const auto font_generation = editor.tools_.font_generation;
  previous->tools = std::move(editor.tools_);
  auto next = std::move(state.projects[index]);
  state.projects[state.active] = std::move(previous);
  state.active = index;
  editor.session_ = std::move(next->document);
  editor.timeline_ = std::move(next->timeline);
  editor.tools_ = std::move(next->tools);
  editor.tools_.fonts = std::move(fonts);
  editor.tools_.font_status = font_status;
  editor.tools_.font_error = std::move(font_error);
  editor.tools_.font_generation = font_generation;
  editor.session_.document_session_generation = generation;
  editor.session_.history_revision = history_revision;
  editor.session_.view_document_frame = nullptr;
  editor.timeline_.playing = false;
  editor.timeline_.preview_playback = false;
  editor.timeline_.keyframe_commit_feedback.reset();
  editor.evaluation_.graph_viewport_preview.reset();
  ++editor.evaluation_.graph_viewport_generation;
  editor.evaluation_.set_quality(next->settings.quality);
  editor.evaluation_.set_view_scale(next->settings.view_scale);
  editor.evaluation_.set_playback_view(next->settings.playback_view);
  editor.evaluation_.set_canvas_isolation(std::move(next->settings.canvas_isolation));
  evaluator.set_editor_camera({});
  evaluator.set_rest_bindings(std::move(next->rest_bindings));
  evaluator.invalidate_playback_cache();
  // Even two projects opened from the same file must not share revision caches.
  evaluator.prune_to(Document(false));
  editor.repair_session_artboard();
  editor.evaluate();
  return {true, {}};
}

ActionResult ProjectSessions::create() {
  auto project = std::make_unique<State::Project>();
  project->document.default_transparency_background = state_->editor.session_.default_transparency_background;
  project->document.view_settings = {project->document.default_transparency_background};
  project->document.saved_view_settings = project->document.view_settings;
  state_->projects.push_back(std::move(project));
  const auto result = activate(count() - 1);
  if (!result.ok) state_->projects.pop_back();
  return result;
}

ActionResult ProjectSessions::erase(std::size_t index) {
  if (index >= count() || count() == 1) return {false, "Cannot close this project"};
  if (index == active()) {
    const auto result = activate(index == 0 ? 1 : index - 1);
    if (!result.ok) return result;
  }
  state_->projects.erase(state_->projects.begin() + static_cast<std::ptrdiff_t>(index));
  if (state_->active > index) --state_->active;
  return {true, {}};
}
}  // namespace vecto::application
