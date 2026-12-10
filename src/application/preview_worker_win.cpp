#include "preview_worker.hpp"
#include "vecto/core/resource_budget.hpp"

#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <random>
#include <stdexcept>

namespace vecto::application {
namespace {
using Clock = std::chrono::steady_clock;

class Handle final {
 public:
  explicit Handle(HANDLE handle = nullptr) noexcept : value(handle) {}
  ~Handle() { reset(); }
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  void reset(HANDLE next = nullptr) noexcept {
    if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
    value = next;
  }
  HANDLE value;
};

std::filesystem::path worker_executable() {
  std::array<wchar_t, 32768> path{};
  const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
  if (!count || count >= path.size()) throw std::runtime_error("Could not locate preview worker runtime");
  const auto helper = std::filesystem::path(std::wstring(path.data(), count)).parent_path() / L"vecto-preview-worker.exe";
  if (!std::filesystem::is_regular_file(helper))
    throw std::runtime_error("Preview worker runtime is missing; repair the Vecto installation");
  return helper;
}

// Owns every process in this job; no inheritable job handle or breakaway permission.
class Worker final {
 public:
  explicit Worker(std::size_t memory_limit) : limit(memory_limit) {
    if (!limit || limit > kPreviewWorkerMemoryLimit) throw core::ResourceLimit("invalid preview worker memory cap");
    job.reset(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
        JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_JOB_MEMORY;
    limits.ProcessMemoryLimit = limit;
    limits.JobMemoryLimit = limit;
    if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
      throw core::ResourceLimit("hard preview memory enforcement is unavailable (Job-object limits rejected)");
    notifications.reset(CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1));
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT port{nullptr, notifications.value};
    if (!notifications.value || !SetInformationJobObject(job.value, JobObjectAssociateCompletionPortInformation,
        &port, sizeof(port)))
      throw core::ResourceLimit("hard preview memory enforcement is unavailable (Job-object notifications)");
  }
  ~Worker() {
    terminate();
    if (process.value) (void)WaitForSingleObject(process.value, INFINITE);
  }
  void terminate() const noexcept { if (job.value) (void)TerminateJobObject(job.value, 1); }
  void check_limit() {
    DWORD message{};
    ULONG_PTR key{};
    LPOVERLAPPED detail{};
    while (GetQueuedCompletionStatus(notifications.value, &message, &key, &detail, 0)) {
      exceeded = exceeded || message == JOB_OBJECT_MSG_PROCESS_MEMORY_LIMIT || message == JOB_OBJECT_MSG_JOB_MEMORY_LIMIT;
    }
    if (exceeded) limit_failure();
  }
  [[noreturn]] void limit_failure() const {
    throw core::ResourceLimit("preview worker exceeded its " + std::to_string(limit / (1024 * 1024)) + " MiB memory cap");
  }
  [[nodiscard]] std::size_t peak() const {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    if (!QueryInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr))
      throw std::runtime_error("Could not read preview worker memory accounting");
    return std::max(limits.PeakJobMemoryUsed, limits.PeakProcessMemoryUsed);
  }
  Handle job, notifications, process, thread;
 private:
  std::size_t limit;
  bool exceeded{};
};

// Parent uses overlapped I/O so both capture writes and result reads remain
// cancellable. Only the synchronous peer and NUL are inherited by the worker.
class Channel final {
 public:
  Channel(Worker& owner, std::stop_token token) : worker(owner), stop(token) {
    std::random_device random;
    auto name = L"\\\\.\\pipe\\VectoPreview-" + std::to_wstring(GetCurrentProcessId());
    for (int i = 0; i < 4; ++i) name += L"-" + std::to_wstring(random());
    parent.reset(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536, 0, nullptr));
    if (parent.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open the preview worker channel");
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    peer.reset(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, &security, OPEN_EXISTING, 0, nullptr));
    if (peer.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not connect the preview worker channel");
    event.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.value) throw std::runtime_error("Could not create the preview worker channel event");
    // The peer is already connected; this call must not leave a pending operation.
    OVERLAPPED connection{};
    connection.hEvent = event.value;
    if (!ConnectNamedPipe(parent.value, &connection)) {
      const auto error = GetLastError();
      if (error != ERROR_PIPE_CONNECTED) {
        if (error == ERROR_IO_PENDING) {
          DWORD transferred{};
          (void)CancelIoEx(parent.value, &connection);
          (void)GetOverlappedResult(parent.value, &connection, &transferred, TRUE);
        }
        throw std::runtime_error("Could not establish the preview worker channel");
      }
    }
  }
  void check() {
    if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
    if (Clock::now() >= deadline) throw std::runtime_error("Preview worker timed out");
    worker.check_limit();
  }
  template<bool Writing, class Byte> void transfer(std::span<Byte> bytes) {
    while (!bytes.empty()) {
      check();
      OVERLAPPED operation{};
      operation.hEvent = event.value;
      if (!ResetEvent(event.value)) throw std::runtime_error("Could not reset the preview worker channel event");
      const auto count = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 65536));
      BOOL started{};
      if constexpr (Writing) started = WriteFile(parent.value, bytes.data(), count, nullptr, &operation);
      else started = ReadFile(parent.value, bytes.data(), count, nullptr, &operation);
      if (!started && GetLastError() != ERROR_IO_PENDING)
        throw std::runtime_error("Preview worker channel closed before completing its transfer");
      DWORD transferred{};
      try {
        for (;;) {
          check();
          const auto ready = WaitForSingleObject(event.value, 25);
          if (ready == WAIT_OBJECT_0) break;
          if (ready != WAIT_TIMEOUT) throw std::runtime_error("Preview worker channel wait failed");
        }
        if (!GetOverlappedResult(parent.value, &operation, &transferred, FALSE) || !transferred)
          throw std::runtime_error("Preview worker channel ended early");
      } catch (...) {
        (void)CancelIoEx(parent.value, &operation);
        // Keep the OVERLAPPED and buffer alive until cancellation has completed.
        (void)GetOverlappedResult(parent.value, &operation, &transferred, TRUE);
        throw;
      }
      bytes = bytes.subspan(transferred);
    }
  }
  Handle parent, peer, event;
 private:
  Worker& worker; // run_preview_worker owns the job longer than the channel.
  std::stop_token stop;
  Clock::time_point deadline{Clock::now() + std::chrono::minutes(3)};
};

class Attributes final {
 public:
  Attributes(HANDLE* handles, std::size_t count, HANDLE& job) {
    SIZE_T bytes{};
    (void)InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
    storage.resize(bytes);
    list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(list, 2, 0, &bytes))
      throw core::ResourceLimit("hard preview memory enforcement is unavailable (process attributes)");
    initialized = true;
    if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, count * sizeof(HANDLE), nullptr, nullptr) ||
        !UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr)) {
      DeleteProcThreadAttributeList(list);
      initialized = false;
      throw core::ResourceLimit("hard preview memory enforcement is unavailable (atomic Job-object assignment)");
    }
  }
  ~Attributes() { if (initialized) DeleteProcThreadAttributeList(list); }
  Attributes(const Attributes&) = delete;
  Attributes& operator=(const Attributes&) = delete;
  LPPROC_THREAD_ATTRIBUTE_LIST list{};
 private:
  std::vector<std::uint8_t> storage;
  bool initialized{};
};

void start_worker(Worker& worker, Channel& channel, const std::filesystem::path& helper) {
  SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  Handle diagnostics(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
      &security, OPEN_EXISTING, 0, nullptr));
  if (diagnostics.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open the preview worker diagnostics sink");
  HANDLE handles[]{channel.peer.value, diagnostics.value};
  Attributes attributes(handles, std::size(handles), worker.job.value);
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = channel.peer.value;
  startup.StartupInfo.hStdOutput = channel.peer.value;
  startup.StartupInfo.hStdError = diagnostics.value;
  startup.lpAttributeList = attributes.list;
  PROCESS_INFORMATION child{};
  // The executable path cannot contain quotes and ends in .exe, not a backslash.
  auto command = L"\"" + helper.wstring() + L"\"";
  // Atomic assignment prevents an uncapped/orphan window even if the editor exits
  // during CreateProcess. No fallback to an uncontained launch on older systems.
  if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, helper.parent_path().c_str(),
      &startup.StartupInfo, &child))
    throw core::ResourceLimit("hard preview memory enforcement is unavailable (capped process creation; Win32 error " +
        std::to_string(GetLastError()) + ")");
  worker.process.reset(child.hProcess);
  worker.thread.reset(child.hThread);
  if (ResumeThread(worker.thread.value) == static_cast<DWORD>(-1))
    throw std::runtime_error("Could not start the capped preview worker");
  worker.thread.reset();
  channel.peer.reset();
}
} // namespace

PreviewResult run_preview_worker(const OutputSnapshot& capture, std::span<const PreviewTarget> targets,
    std::stop_token stop, std::size_t memory_limit) {
  validate_preview_transfer(capture);
  if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
  const auto helper = worker_executable();
  Worker worker(memory_limit);
  Channel channel(worker, stop);
  start_worker(worker, channel, helper);
  PreviewResult result;
  std::exception_ptr failure;
  try {
    write_preview_request([&](std::span<const std::uint8_t> bytes) { channel.transfer<true>(bytes); }, capture, targets);
    result = read_preview_result([&](std::span<std::uint8_t> bytes) { channel.transfer<false>(bytes); }, targets);
    for (;;) {
      channel.check();
      const auto state = WaitForSingleObject(worker.process.value, 25);
      if (state == WAIT_OBJECT_0) break;
      if (state != WAIT_TIMEOUT) throw std::runtime_error("Could not wait for the preview worker");
    }
  } catch (...) {
    failure = std::current_exception();
    if (WaitForSingleObject(worker.process.value, 0) != WAIT_OBJECT_0) worker.terminate();
    (void)WaitForSingleObject(worker.process.value, INFINITE);
  }
  if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
  worker.check_limit();
  DWORD status{};
  if (!GetExitCodeProcess(worker.process.value, &status)) throw std::runtime_error("Could not read preview worker exit status");
  // Limit notifications are advisory. Also recognize kernel allocation failures;
  // C++ allocation failures are carried explicitly by the worker's binary reply.
  if (status == 0xc0000017UL || status == 0xc000009aUL || status == 0xc000012dUL) worker.limit_failure();
  if (failure) std::rethrow_exception(failure);
  if (status != 0) throw std::runtime_error("Preview worker failed (exit " + std::to_string(status) + ")");
  result.worker_peak_bytes = worker.peak();
  return result;
}
} // namespace vecto::application
