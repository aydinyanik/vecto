#pragma once
#include "vecto/core/resource_budget.hpp"
#include <cstddef>

namespace vecto::core { class Document; struct EvaluatedScene; }
namespace vecto::application {
// Admission shared by the editor-side capture and every stage of its worker.
// The intent charge is an estimate; scene accounting excludes evaluator scratch.
// Keep these distinctions explicit when reporting a physical-memory qualification.
class OutputMemory final {
 public:
  OutputMemory(core::ResourceBudget, const core::Document&);
  void pin(std::size_t bytes);
  void scene(std::size_t bytes);
  [[nodiscard]] core::ResourceBudget::Lease reserve(std::size_t bytes, const char* stage) const;
  [[nodiscard]] const core::ResourceBudget& budget() const noexcept { return budget_; }
  [[nodiscard]] std::size_t intent_bytes() const noexcept { return intent_bytes_; }
 private:
  core::ResourceBudget budget_;
  core::ResourceBudget::Lease capture_;
  core::ResourceBudget::Lease scene_;
  std::size_t intent_bytes_{};
};
} // namespace vecto::application
