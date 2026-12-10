#pragma once
#include <filesystem>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::application {
// Dedicated video subprocess adapter. Arguments are passed directly, never to a
// shell. A bounded row stream supplies stdin; destruction cancels and reaps it.
class OutputVideoProcess final {
 public:
  OutputVideoProcess(std::string_view tool,const std::vector<std::string>& arguments,
      const std::filesystem::path& log,std::stop_token, bool capture_output = false);
  ~OutputVideoProcess();
  void write(std::span<const std::uint8_t>);
  // Returns zero at EOF. Capture reads are cancellable and have a 30-second idle limit.
  std::size_t read(std::span<std::uint8_t>, std::stop_token = {});
  void finish();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
[[nodiscard]] std::string video_process_text(const std::filesystem::path&);
[[nodiscard]] inline std::string video_path(const std::filesystem::path& path) {
  const auto value=path.u8string(); return {reinterpret_cast<const char*>(value.data()),value.size()};
}
} // namespace vecto::application
