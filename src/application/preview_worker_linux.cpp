#include "preview_worker.hpp"
#include "vecto/core/resource_budget.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace vecto::application {
namespace {
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

class Descriptor final {
 public:
  explicit Descriptor(int value = -1) noexcept : fd(value) {}
  ~Descriptor() { reset(); }
  Descriptor(const Descriptor&) = delete;
  Descriptor& operator=(const Descriptor&) = delete;
  void reset() noexcept { if (fd >= 0) close(fd); fd = -1; }
  int fd;
};

std::string read_text(const fs::path& path) {
  std::ifstream stream(path);
  std::stringstream text;
  text << stream.rdbuf();
  return text.str();
}

bool writable_text(const fs::path& path, std::string_view value) {
  std::ofstream stream(path);
  stream << value;
  stream.flush();
  return bool(stream);
}

std::size_t memory_stat(const fs::path& file, std::string_view key) {
  std::istringstream lines(read_text(file));
  std::string name; std::size_t value{};
  while (lines >> name >> value) if (name == key) return value;
  return 0;
}

// The nearest ancestor of this process's cgroup that delegates the memory controller
// to this user. Its children can be hard-capped without privileges.
fs::path delegated_memory_parent() {
  std::istringstream membership(read_text("/proc/self/cgroup"));
  std::string line;
  while (std::getline(membership, line)) {
    if (!line.starts_with("0::")) continue;
    const fs::path root = "/sys/fs/cgroup";
    for (auto path = root / fs::path(line.substr(3)).relative_path(); path != root && path.has_relative_path();
         path = path.parent_path()) {
      std::istringstream controllers(read_text(path / "cgroup.subtree_control"));
      std::string controller; bool memory{};
      while (controllers >> controller) memory = memory || controller == "memory";
      if (memory && access(path.c_str(), W_OK) == 0 && access((path / "cgroup.procs").c_str(), W_OK) == 0) return path;
    }
  }
  throw core::ResourceLimit("hard preview memory enforcement is unavailable (no delegated memory cgroup)");
}

// One child group per worker: owns kill and removal of exactly that group.
class WorkerGroup final {
 public:
  explicit WorkerGroup(std::size_t limit) {
    static std::atomic<unsigned> serial{};
    path = delegated_memory_parent() /
        ("vecto-preview-" + std::to_string(getpid()) + "-" + std::to_string(serial.fetch_add(1)));
    if (mkdir(path.c_str(), 0700) != 0)
      throw core::ResourceLimit("hard preview memory enforcement is unavailable (cgroup creation failed)");
    created = true;
    // No swap: the cap is resident memory, never deferred to disk.
    const bool swap_ok = !fs::exists(path / "memory.swap.max") || writable_text(path / "memory.swap.max", "0");
    if (!writable_text(path / "memory.max", std::to_string(limit)) || !swap_ok ||
        !writable_text(path / "memory.oom.group", "1"))
      throw core::ResourceLimit("hard preview memory enforcement is unavailable (cgroup limits rejected)");
    procs.fd = open((path / "cgroup.procs").c_str(), O_WRONLY | O_CLOEXEC);
    if (procs.fd < 0) throw core::ResourceLimit("hard preview memory enforcement is unavailable (cgroup join)");
  }
  ~WorkerGroup() {
    procs.reset();
    if (!created) return;
    kill_all();
    for (int attempt = 0; attempt < 200 && rmdir(path.c_str()) != 0 && errno == EBUSY; ++attempt)
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  WorkerGroup(const WorkerGroup&) = delete;
  WorkerGroup& operator=(const WorkerGroup&) = delete;
  void kill_all() const { (void)writable_text(path / "cgroup.kill", "1"); }
  [[nodiscard]] bool oom_killed() const { return memory_stat(path / "memory.events", "oom_kill") > 0; }
  [[nodiscard]] std::size_t peak() const {
    std::istringstream text(read_text(path / "memory.peak"));
    std::size_t value{};
    text >> value;
    return value;
  }
  fs::path path;
  Descriptor procs;
 private:
  bool created{};
};

class WorkerProcess final {
 public:
  pid_t pid{-1};
  ~WorkerProcess() { reap(); }
  int reap() {
    int status{};
    if (pid > 0) {
      // This exact child is owned until waitpid reaps it; its PID cannot be reused.
      kill(pid, SIGKILL);
      while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
      pid = -1;
    }
    return status;
  }
};

fs::path worker_executable() {
  const auto helper = fs::read_symlink("/proc/self/exe").parent_path() / "vecto-preview-worker";
  if (!fs::is_regular_file(helper)) throw std::runtime_error("Preview worker runtime is missing; repair the Vecto installation");
  return helper;
}

struct Channel final {
  int fd;
  std::stop_token stop;
  Clock::time_point deadline;
  void wait(short events) const {
    for (;;) {
      if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
      if (Clock::now() >= deadline) throw std::runtime_error("Preview worker timed out");
      pollfd entry{fd, events, 0};
      const auto ready = poll(&entry, 1, 25);
      if (ready > 0) return;
      if (ready < 0 && errno != EINTR) throw std::runtime_error("Preview worker channel failed");
    }
  }
  void send_all(std::span<const std::uint8_t> bytes) const {
    while (!bytes.empty()) {
      wait(POLLOUT);
      const auto sent = send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
      if (sent < 0 && (errno == EINTR || errno == EAGAIN)) continue;
      if (sent <= 0) throw std::runtime_error("Preview worker stopped reading its capture");
      bytes = bytes.subspan(static_cast<std::size_t>(sent));
    }
  }
  void receive_all(std::span<std::uint8_t> bytes) const {
    while (!bytes.empty()) {
      wait(POLLIN);
      const auto received = recv(fd, bytes.data(), bytes.size(), MSG_DONTWAIT);
      if (received < 0 && (errno == EINTR || errno == EAGAIN)) continue;
      if (received <= 0) throw std::runtime_error("Preview worker ended without a result");
      bytes = bytes.subspan(static_cast<std::size_t>(received));
    }
  }
};
} // namespace

PreviewResult run_preview_worker(const OutputSnapshot& capture, std::span<const PreviewTarget> targets,
    std::stop_token stop, std::size_t memory_limit) {
  validate_preview_transfer(capture);
  if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
  const auto helper = worker_executable();
  WorkerGroup group(memory_limit);
  std::array<int, 2> sockets{};
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()) != 0)
    throw std::runtime_error("Could not open the preview worker channel");
  Descriptor parent_end(sockets[0]), child_end(sockets[1]);
  Descriptor null_device(open("/dev/null", O_RDWR | O_CLOEXEC));
  if (null_device.fd < 0) throw std::runtime_error("Could not open the preview worker diagnostics sink");
  const auto helper_text = helper.string();
  std::array<char*, 2> argv{const_cast<char*>(helper_text.c_str()), nullptr};
  const auto parent = getpid();
  WorkerProcess child;
  child.pid = fork();
  if (child.pid < 0) throw std::runtime_error("Could not start the preview worker");
  if (child.pid == 0) {
    // Only async-signal-safe calls between fork and exec in the threaded desktop.
    // Join the capped group first: nothing the worker allocates escapes the cap.
    const rlimit core_dump{0, 0};
    if (write(group.procs.fd, "0", 1) != 1 || prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent ||
        setrlimit(RLIMIT_CORE, &core_dump) != 0 || dup2(child_end.fd, 0) < 0 || dup2(child_end.fd, 1) < 0 ||
        dup2(null_device.fd, 2) < 0)
      _exit(126);
    execv(argv[0], argv.data());
    _exit(127);
  }
  child_end.reset();
  null_device.reset();
  const Channel channel{parent_end.fd, stop, Clock::now() + std::chrono::minutes(3)};
  PreviewResult result;
  std::exception_ptr failure;
  try {
    write_preview_request([&](std::span<const std::uint8_t> bytes) { channel.send_all(bytes); }, capture, targets);
    shutdown(parent_end.fd, SHUT_WR);
    result = read_preview_result([&](std::span<std::uint8_t> bytes) { channel.receive_all(bytes); }, targets);
  } catch (const std::exception&) {
    failure = std::current_exception();
    if (stop.stop_requested()) group.kill_all();
  }
  int status{};
  // The worker exits after its reply; a stuck exit is bounded by the same deadline.
  while (child.pid > 0) {
    const auto done = waitpid(child.pid, &status, WNOHANG);
    if (done == child.pid) { child.pid = -1; break; }
    if (done < 0 && errno != EINTR) break;
    if (stop.stop_requested() || Clock::now() >= channel.deadline) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  if (child.pid > 0) {
    group.kill_all();
    status = child.reap();
  }
  // Reported before any rethrow: the kernel's account of this worker, not an estimate.
  result.worker_peak_bytes = group.peak();
  if (group.oom_killed())
    throw core::ResourceLimit("preview worker exceeded its " + std::to_string(memory_limit / (1024 * 1024)) + " MiB memory cap");
  if (failure) {
    if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
      try { std::rethrow_exception(failure); }
      catch (const core::ResourceLimit&) { throw; }
      catch (const std::exception& error) {
        throw std::runtime_error(std::string("Preview worker failed: ") + error.what());
      }
    }
    std::rethrow_exception(failure);
  }
  return result;
}
} // namespace vecto::application
