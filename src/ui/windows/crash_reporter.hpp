#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {

// Reports for crashes nobody can reproduce. Each running Vecto keeps a marker and
// its recent actions in files the operating system writes back even if the process
// is killed; a crash adds a report with the signal, the stack and those actions.
// The next start finds markers of sessions that are gone without a clean exit.
class CrashReporter final {
 public:
  struct Ending {
    bool crashed{};                  // false: ended without a report, e.g. killed for memory
    std::filesystem::path report;    // the crash report, or the saved actions
    std::vector<std::string> actions;  // oldest first
  };
  // Collects sessions that ended without a clean exit, then starts this one.
  static std::vector<Ending> start(const std::filesystem::path& directory, std::string_view build);
  // Remembers an action for a later report.
  static void record(std::string_view action) noexcept;
  // A clean exit: this session needs no report.
  static void finish() noexcept;
};

// Whether a process with this ID is still running (for records left by ended launches).
// With `written_ms` (when the record was written, ms since the Unix epoch), a process
// that started after it reuses the ID and does not count, where the platform tells.
bool process_running(int pid, long long written_ms = 0);

}  // namespace vecto::ui::windows
