#include "depth_ai_process.hpp"
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char** environ;

namespace vecto::application {
namespace {
namespace fs = std::filesystem;

fs::path worker_path() {
#ifdef __APPLE__
  std::uint32_t size{};
  _NSGetExecutablePath(nullptr, &size);
  std::string path(size, '\0');
  if (_NSGetExecutablePath(path.data(), &size) != 0) throw std::runtime_error("Cannot locate the Vecto executable");
  path.resize(path.find('\0'));
  return fs::canonical(path).parent_path() / "vecto-depth-worker";
#else
  return fs::read_symlink("/proc/self/exe").parent_path() / "vecto-depth-worker";
#endif
}
} // namespace

struct DepthAiProcess::Handles final {
  int socket{-1};
  pid_t process{-1};
  std::atomic_bool terminated{};
};

DepthAiProcess::DepthAiProcess(const std::vector<fs::path>& arguments) : handles_(std::make_unique<Handles>()) {
  std::array<int, 2> sockets{-1, -1};
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) != 0) throw std::runtime_error("Cannot connect the depth worker");
  fcntl(sockets[0], F_SETFD, FD_CLOEXEC);
  fcntl(sockets[1], F_SETFD, FD_CLOEXEC);
#ifdef __APPLE__
  const int on = 1;
  setsockopt(sockets[0], SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, sockets[1], STDIN_FILENO);
  posix_spawn_file_actions_adddup2(&actions, sockets[1], STDOUT_FILENO);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

  const auto helper = worker_path();
  std::vector<std::string> storage{helper.string()};
  for (const auto& argument : arguments) storage.push_back(argument.string());
  std::vector<char*> raw;
  for (auto& text : storage) raw.push_back(text.data());
  raw.push_back(nullptr);

  const int spawned = posix_spawn(&handles_->process, helper.c_str(), &actions, nullptr, raw.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(sockets[1]);
  if (spawned != 0) {
    close(sockets[0]);
    handles_->process = -1;
    throw std::runtime_error("Cannot start the depth worker: " + helper.string());
  }
  handles_->socket = sockets[0];
}

DepthAiProcess::~DepthAiProcess() {
  terminate();
  if (handles_->process > 0) {
    int status{};
    while (waitpid(handles_->process, &status, 0) < 0 && errno == EINTR) {
    }
  }
  if (handles_->socket >= 0) close(handles_->socket);
}

void DepthAiProcess::write(std::span<const std::byte> bytes) {
#ifdef MSG_NOSIGNAL
  constexpr int flags = MSG_NOSIGNAL;
#else
  constexpr int flags = 0;
#endif
  while (!bytes.empty()) {
    const auto sent = send(handles_->socket, bytes.data(), bytes.size(), flags);
    if (sent < 0 && errno == EINTR) continue;
    if (sent <= 0) throw std::runtime_error("The depth worker stopped");
    bytes = bytes.subspan(std::size_t(sent));
  }
}

void DepthAiProcess::read(std::span<std::byte> bytes) {
  while (!bytes.empty()) {
    const auto received = recv(handles_->socket, bytes.data(), bytes.size(), 0);
    if (received < 0 && errno == EINTR) continue;
    if (received <= 0) throw std::runtime_error("The depth worker stopped");
    bytes = bytes.subspan(std::size_t(received));
  }
}

void DepthAiProcess::terminate() noexcept {
  if (handles_->terminated.exchange(true)) return;
  if (handles_->process > 0) kill(handles_->process, SIGKILL);
  if (handles_->socket >= 0) shutdown(handles_->socket, SHUT_RDWR);
}
} // namespace vecto::application
