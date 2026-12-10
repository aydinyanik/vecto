#pragma once
#include <stop_token>

namespace vecto::core { class Document; }
namespace vecto::cli {
struct RenderPlan;
struct Options;
[[nodiscard]] int render_document(core::Document,const RenderPlan&,const Options&,std::stop_token);
}
