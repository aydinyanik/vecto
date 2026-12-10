#include "vecto/application/output_memory.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_codec.hpp"
#include <limits>
#include <utility>

namespace vecto::application {
OutputMemory::OutputMemory(core::ResourceBudget budget, const core::Document& document)
    : budget_(std::move(budget)), capture_(budget_.reserve(8U * 1024 * 1024, "capture admission")),
      scene_(budget_.reserve(0, "scene")) {
  // Matches the isolated preview worker's document transfer limit.
  try { intent_bytes_ = core::DocumentCodec::encoded_size(document, 256U * 1024 * 1024); }
  catch (const std::length_error&) { throw core::ResourceLimit("capture intent extent"); }
  // COW capture plus sampled intent: charged independently of the live document.
  capture_.resize(sizeof(core::Document) * 2 + intent_bytes_ * 2, "capture intent");
}
void OutputMemory::pin(std::size_t bytes) {
  if (bytes > std::numeric_limits<std::size_t>::max() - capture_.bytes())
    throw core::ResourceLimit("capture resources");
  capture_.resize(capture_.bytes() + bytes, "capture resources");
}
core::ResourceBudget::Lease OutputMemory::reserve(std::size_t bytes, const char* stage) const {
  return budget_.reserve(bytes, stage);
}
void OutputMemory::scene(std::size_t bytes) { scene_.resize(bytes, "evaluated scene"); }
} // namespace vecto::application
