// API-001 isolated preview worker: one owned capture on stdin, one PNG and its
// same-capture sampled values on stdout. The launcher caps this whole process.
#include "preview_worker.hpp"
#include "../renderer/output_preview.hpp"
#include "vecto/application/output_memory.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/resource_budget.hpp"
#include <cerrno>
#include <exception>
#include <new>
#include <stdexcept>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {
using namespace vecto;
#ifdef _WIN32
int read_some(void* data, std::size_t size) { return _read(0, data, static_cast<unsigned>(size)); }
int write_some(const void* data, std::size_t size) { return _write(1, data, static_cast<unsigned>(size)); }
#else
ssize_t read_some(void* data, std::size_t size) { return read(0, data, size); }
ssize_t write_some(const void* data, std::size_t size) { return write(1, data, size); }
#endif

void receive(std::span<std::uint8_t> bytes) {
  while (!bytes.empty()) {
    const auto received = read_some(bytes.data(), bytes.size());
    if (received < 0 && errno == EINTR) continue;
    if (received <= 0) throw std::runtime_error("Preview capture ended early");
    bytes = bytes.subspan(static_cast<std::size_t>(received));
  }
}
void send(std::span<const std::uint8_t> bytes) {
  while (!bytes.empty()) {
    const auto sent = write_some(bytes.data(), bytes.size());
    if (sent < 0 && errno == EINTR) continue;
    if (sent <= 0) throw std::runtime_error("Preview result channel closed");
    bytes = bytes.subspan(static_cast<std::size_t>(sent));
  }
}

application::PreviewResult render(application::PreviewRequest& request) {
  auto& capture = request.capture;
  // Same ledger as the in-process path: GPU allocations and pixel/codec buffers are
  // admitted before allocation, within the process-wide cap the launcher enforces.
  capture.memory = std::make_shared<application::OutputMemory>(
      core::ResourceBudget(application::kPreviewWorkerMemoryLimit), capture.document);
  for (const auto& [key, pixels] : capture.images) capture.memory->pin(core::image_pixel_bytes(*pixels));
  for (const auto& [owner, fonts] : capture.fonts)
    for (const auto& blob : fonts.blobs) capture.memory->pin(blob->bytes.size());
  auto rendered = renderer::render_output_preview(capture, {});
  application::PreviewResult result;
  result.width = capture.size.width; result.height = capture.size.height;
  result.png = std::move(rendered.png);
  for (const auto& target : request.targets)
    result.values.push_back({target.owner, target.property,
        core::animation_base_value(rendered.sampled, target.owner, target.property)});
  return result;
}
} // namespace

int main() {
#ifdef _WIN32
  (void)_setmode(0, _O_BINARY);
  (void)_setmode(1, _O_BINARY);
#endif
  try {
    try {
      auto request = application::read_preview_request(receive);
      application::write_preview_result(send, render(request));
    } catch (const core::ResourceLimit& error) {
      application::write_preview_failure(send, true, error.what());
    } catch (const std::bad_alloc&) {
      application::write_preview_failure(send, true, "preview worker memory allocation refused");
    } catch (const std::exception& error) {
      application::write_preview_failure(send, false, error.what());
    }
    return 0;
  } catch (const std::exception&) {
    return 1; // The result channel itself failed; the launcher reports the exit.
  }
}
