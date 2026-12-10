#pragma once
// The running vecto-depth-worker: a child process with a two-way byte stream.
#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace vecto::application {
class DepthAiProcess final {
 public:
  // Starts the worker beside the running executable. Throws when it cannot start.
  explicit DepthAiProcess(const std::vector<std::filesystem::path>& arguments);
  ~DepthAiProcess();
  DepthAiProcess(const DepthAiProcess&) = delete;
  DepthAiProcess& operator=(const DepthAiProcess&) = delete;

  // Both block and throw once the stream ends. One thread may write while another reads.
  void write(std::span<const std::byte> bytes);
  void read(std::span<std::byte> bytes);
  // Ends this worker only. Blocked reads and writes then throw. Safe from any thread.
  void terminate() noexcept;

  struct Handles;

 private:
  std::unique_ptr<Handles> handles_;
};

// Reads one text after its tag (depth_ai_protocol.hpp). Throws on invalid data.
[[nodiscard]] std::string read_depth_ai_text(DepthAiProcess& process);
} // namespace vecto::application
