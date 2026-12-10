#pragma once
#include <cstddef>
#include <string>
#include <string_view>

namespace vecto::core { class Document; }
namespace vecto::application { struct OutputJobSummary; }
namespace vecto::cli {
struct RenderPlan;
[[nodiscard]] std::string inspection_json(const core::Document&);
[[nodiscard]] std::string plan_json(const RenderPlan&);
[[nodiscard]] std::string summary_json(const application::OutputJobSummary&,int exit_code);
[[nodiscard]] std::string progress_json(std::string_view phase,std::size_t completed,std::size_t total);
void print_inspection(const core::Document&,bool json);
void print_plan(const RenderPlan&,bool json);
}
