#include "output_verification.hpp"
#include "output_verification_result.hpp"

#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <thread>

namespace vecto::application {
namespace {
class VerificationChild final {
 public:
  pid_t pid{-1};
  ~VerificationChild() {
    if (pid <= 0) return;
    // This exact child is owned until waitpid reaps it; its PID cannot be reused.
    kill(pid, SIGKILL);
    while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
  }
};

std::filesystem::path verifier_executable() {
  const auto helper = std::filesystem::read_symlink("/proc/self/exe").parent_path() /
                      "vecto-output-verify";
  if (!std::filesystem::is_regular_file(helper))
    throw std::runtime_error("Output verifier runtime is missing; repair the Vecto installation");
  return helper;
}
}

image_io::DecodedImage verify_output_in_process(const std::filesystem::path& file,
    std::uint32_t width, std::uint32_t height, const core::RasterExportPreset& preset,
    std::stop_token stop, core::OutputColorProfile profile) {
  if (stop.stop_requested()) throw std::runtime_error("Output verification cancelled");
  const auto helper = verifier_executable();
  const auto preview = file.parent_path() / "verified-preview.bin";
  const auto compression=preset.format==core::OutputFormat::png ? std::to_string(preset.png_compression_level) :
      preset.format==core::OutputFormat::exr ? std::string(core::exr_compression_name(preset.exr_compression)) : "-";
  const auto compression_level=preset.format==core::OutputFormat::exr ?
      std::to_string(preset.exr_dwa_compression_level) : "-";
  const std::array<std::string, 8> arguments{
      helper.string(), file.string(), std::to_string(width), std::to_string(height),
      detail::output_verifier_mode(preset, profile), compression,compression_level,preview.string()};
  std::array<char*, 9> argv{};
  for (std::size_t i = 0; i < arguments.size(); ++i)
    argv[i] = const_cast<char*>(arguments[i].c_str());
  const auto parent = getpid();
  VerificationChild child;
  child.pid = fork();
  if (child.pid < 0) throw std::runtime_error("Could not start output verifier");
  if (child.pid == 0) {
    // Only async-signal-safe operations between fork and exec in the threaded app.
    // RLIMIT_AS counts reserved library/thread mappings, unlike Windows private
    // commit. 256 MiB starves codec initialization on this 64-core Linux host.
    // Pixel buffers remain scanline-bounded independently of this address cap.
    constexpr rlim_t budget = 1024ULL * 1024 * 1024;
    const rlimit memory{budget, budget};
    const rlimit core_dump{0, 0};
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent ||
        setrlimit(RLIMIT_AS, &memory) != 0 || setrlimit(RLIMIT_CORE, &core_dump) != 0)
      _exit(126);
    execv(argv[0], argv.data());
    _exit(127);
  }
  int status{};
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
  for (;;) {
    if (stop.stop_requested()) throw std::runtime_error("Output verification cancelled");
    if (std::chrono::steady_clock::now() >= deadline)
      throw std::runtime_error("Output verification timed out");
    const auto completed = waitpid(child.pid, &status, WNOHANG);
    if (completed == child.pid) { child.pid = -1; break; }
    if (completed < 0 && errno != EINTR) throw std::runtime_error("Output verifier wait failed");
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) detail::throw_output_verifier_failure(preview);
  if (stop.stop_requested()) throw std::runtime_error("Output verification cancelled");
  return detail::read_output_verifier_result(preview, width, height, preset, profile);
}
} // namespace vecto::application
