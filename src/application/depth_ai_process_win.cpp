#include "depth_ai_process.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <string>

namespace vecto::application {
namespace {
namespace fs = std::filesystem;

fs::path worker_path() {
  std::wstring path(32768, L'\0');
  const auto count = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
  if (count == 0 || count >= path.size()) throw std::runtime_error("Cannot locate the Vecto executable");
  path.resize(count);
  return fs::path(path).parent_path() / L"vecto-depth-worker.exe";
}

void close_handle(HANDLE& handle) noexcept {
  if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
  handle = nullptr;
}
} // namespace

struct DepthAiProcess::Handles final {
  HANDLE job{}, process{}, input{}, output{};
  std::atomic_bool terminated{};
};

DepthAiProcess::DepthAiProcess(const std::vector<fs::path>& arguments) : handles_(std::make_unique<Handles>()) {
  SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE child_input{}, child_output{}, child_error{};
  if (!CreatePipe(&child_input, &handles_->input, &inherit, 0) || !CreatePipe(&handles_->output, &child_output, &inherit, 0)) {
    throw std::runtime_error("Cannot connect the depth worker");
  }
  SetHandleInformation(handles_->input, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(handles_->output, HANDLE_FLAG_INHERIT, 0);
  child_error = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);

  // The worker cannot outlive Vecto, even after a crash.
  handles_->job = CreateJobObjectW(nullptr, nullptr);
  if (handles_->job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(handles_->job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
  }

  const auto helper = worker_path();
  std::wstring command = L"\"" + helper.wstring() + L"\"";
  for (const auto& argument : arguments) command += L" \"" + argument.wstring() + L"\"";

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = child_input;
  startup.hStdOutput = child_output;
  startup.hStdError = child_error;
  PROCESS_INFORMATION info{};
  const BOOL started = CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                      nullptr, nullptr, &startup, &info);
  close_handle(child_input);
  close_handle(child_output);
  close_handle(child_error);
  if (!started) {
    close_handle(handles_->input);
    close_handle(handles_->output);
    close_handle(handles_->job);
    throw std::runtime_error("Cannot start the depth worker");
  }
  if (handles_->job) AssignProcessToJobObject(handles_->job, info.hProcess);
  ResumeThread(info.hThread);
  CloseHandle(info.hThread);
  handles_->process = info.hProcess;
}

DepthAiProcess::~DepthAiProcess() {
  terminate();
  if (handles_->process) WaitForSingleObject(handles_->process, INFINITE);
  close_handle(handles_->process);
  close_handle(handles_->input);
  close_handle(handles_->output);
  close_handle(handles_->job);
}

void DepthAiProcess::write(std::span<const std::byte> bytes) {
  while (!bytes.empty()) {
    DWORD written{};
    const auto chunk = DWORD(std::min<std::size_t>(bytes.size(), 1U << 26));
    if (!WriteFile(handles_->input, bytes.data(), chunk, &written, nullptr) || written == 0) {
      throw std::runtime_error("The depth worker stopped");
    }
    bytes = bytes.subspan(written);
  }
}

void DepthAiProcess::read(std::span<std::byte> bytes) {
  while (!bytes.empty()) {
    DWORD received{};
    const auto chunk = DWORD(std::min<std::size_t>(bytes.size(), 1U << 26));
    if (!ReadFile(handles_->output, bytes.data(), chunk, &received, nullptr) || received == 0) {
      throw std::runtime_error("The depth worker stopped");
    }
    bytes = bytes.subspan(received);
  }
}

void DepthAiProcess::terminate() noexcept {
  if (handles_->terminated.exchange(true)) return;
  if (handles_->process) TerminateProcess(handles_->process, 1);
}
} // namespace vecto::application
