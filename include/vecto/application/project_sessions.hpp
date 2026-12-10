#pragma once

#include "vecto/core/action_result.hpp"
#include <cstddef>
#include <memory>

namespace vecto::core { class EditorCore; struct DocumentSession; }
namespace vecto::application {

// Borrows the window's stable editor. Inactive projects retain intent/history,
// not workers or evaluated caches. Switching invalidates the published scene.
class ProjectSessions final {
 public:
  explicit ProjectSessions(core::EditorCore& editor);
  ~ProjectSessions();
  ProjectSessions(const ProjectSessions&) = delete;
  ProjectSessions& operator=(const ProjectSessions&) = delete;
  [[nodiscard]] std::size_t count() const;
  [[nodiscard]] std::size_t active() const;
  // The active project's session lives in the editor; others are retained here.
  [[nodiscard]] const core::DocumentSession& session(std::size_t index) const;
  core::ActionResult create();
  core::ActionResult activate(std::size_t index);
  // Caller owns save/discard confirmation. The final project cannot be erased.
  core::ActionResult erase(std::size_t index);
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}  // namespace vecto::application
