#include "crash_reporter.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <process.h>
#else
#include <cerrno>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace vecto::ui::windows {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t kActions = 64, kActionBytes = 120, kKeptReports = 20;
constexpr std::array<char, 8> kMagic{'V', 'E', 'C', 'T', 'O', 'B', 'C', '1'};

// Mapped onto a file, so the operating system writes it back even when the
// process is killed and no handler runs.
struct Breadcrumbs {
  std::array<char, 8> magic;
  std::uint32_t next;
  char actions[kActions][kActionBytes];
};

// Everything a crash handler touches is prepared before any crash.
struct Session {
  Breadcrumbs* crumbs{};
  fs::path marker, crumbs_file;
  std::string header;
  std::string report_path;
  char terminate_message[512]{};
  // The first crashing thread writes the report; any other waits for it to end the process.
  std::atomic<bool> handling{};
#ifdef _WIN32
  std::wstring report_wpath, dump_wpath;
  HANDLE file{INVALID_HANDLE_VALUE}, mapping{};
#endif
};
Session session;
static_assert(std::atomic<bool>::is_always_lock_free, "the crash handlers need a lock-free flag");

std::tm local_now() {
  const auto now = std::time(nullptr);
  std::tm value{};
#ifdef _WIN32
  localtime_s(&value, &now);
#else
  localtime_r(&now, &value);
#endif
  return value;
}

int process_id() {
#ifdef _WIN32
  return _getpid();
#else
  return int(getpid());
#endif
}

bool process_alive(int pid) {
#ifdef _WIN32
  const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
  if (!process) return false;
  DWORD code = 0;
  const bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
  CloseHandle(process);
  return alive;
#else
  return kill(pid, 0) == 0 || errno == EPERM;
#endif
}

std::vector<std::string> read_actions(const fs::path& file) {
  Breadcrumbs crumbs{};
  std::ifstream stream(file, std::ios::binary);
  if (!stream.read(reinterpret_cast<char*>(&crumbs), sizeof crumbs) || crumbs.magic != kMagic) return {};
  std::vector<std::string> actions;
  for (auto i = crumbs.next - std::min<std::uint32_t>(crumbs.next, kActions); i < crumbs.next; ++i) {
    const auto& slot = crumbs.actions[i % kActions];
    actions.emplace_back(slot, strnlen(slot, kActionBytes));
  }
  return actions;
}

// Keeps the newest reports; session names begin with their start time.
void prune(const fs::path& directory) {
  std::vector<fs::path> reports;
  std::error_code error;
  for (const auto& entry : fs::directory_iterator(directory, error)) {
    const auto name = entry.path().filename().string();
    if (name.ends_with(".crash.txt") || name.ends_with(".ended.txt") || name.ends_with(".dmp")) reports.push_back(entry.path());
  }
  std::ranges::sort(reports);
  for (std::size_t i = 0; i + kKeptReports < reports.size(); ++i) fs::remove(reports[i], error);
}

bool map_breadcrumbs(const fs::path& file) {
#ifdef _WIN32
  session.file = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (session.file == INVALID_HANDLE_VALUE) return false;
  session.mapping = CreateFileMappingW(session.file, nullptr, PAGE_READWRITE, 0, DWORD(sizeof(Breadcrumbs)), nullptr);
  void* view = session.mapping ? MapViewOfFile(session.mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Breadcrumbs)) : nullptr;
#else
  const int fd = open(file.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return false;
  void* view = ftruncate(fd, sizeof(Breadcrumbs)) == 0
      ? mmap(nullptr, sizeof(Breadcrumbs), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
  close(fd);
  if (view == MAP_FAILED) view = nullptr;
#endif
  if (!view) return false;
  session.crumbs = static_cast<Breadcrumbs*>(view);
  session.crumbs->magic = kMagic;
  session.crumbs->next = 0;
  return true;
}

void unmap_breadcrumbs() {
  if (!session.crumbs) return;
#ifdef _WIN32
  UnmapViewOfFile(session.crumbs);
  CloseHandle(session.mapping);
  CloseHandle(session.file);
  session.file = INVALID_HANDLE_VALUE;
#else
  munmap(session.crumbs, sizeof(Breadcrumbs));
#endif
  session.crumbs = nullptr;
}

void on_terminate() {
  const auto keep = [](const char* text) { std::snprintf(session.terminate_message, sizeof session.terminate_message, "%s", text); };
  if (const auto current = std::current_exception()) {
    try {
      std::rethrow_exception(current);
    } catch (const std::exception& error) {
      keep(error.what());
    } catch (...) {
      keep("an exception that is not a std::exception");
    }
  } else {
    keep("std::terminate without an exception");
  }
  std::abort();
}

#ifdef _WIN32
void put(HANDLE file, const char* text, std::size_t size) {
  DWORD written = 0;
  WriteFile(file, text, DWORD(size), &written, nullptr);
}
void put(HANDLE file, const char* text) { put(file, text, std::strlen(text)); }

void write_report(EXCEPTION_POINTERS* pointers) {
  const HANDLE file = CreateFileW(session.report_wpath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  char line[256];
  put(file, session.header.data(), session.header.size());
  if (pointers) {
    std::snprintf(line, sizeof line, "Exception: 0x%08lX at %p\n", static_cast<unsigned long>(pointers->ExceptionRecord->ExceptionCode),
                  pointers->ExceptionRecord->ExceptionAddress);
    put(file, line);
  }
  if (session.terminate_message[0]) {
    put(file, "Message: ");
    put(file, session.terminate_message);
    put(file, "\n");
  }
  put(file, "\nStack (newest first; the .dmp beside this file has the full state):\n");
  void* frames[64];
  const auto count = CaptureStackBackTrace(0, 64, frames, nullptr);
  for (USHORT i = 0; i < count; ++i) {
    HMODULE module{};
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(frames[i]), &module))
      GetModuleFileNameA(module, name, MAX_PATH);
    std::snprintf(line, sizeof line, "%s+0x%llx\n", name,
                  static_cast<unsigned long long>(static_cast<char*>(frames[i]) - reinterpret_cast<char*>(module)));
    put(file, line);
  }
  put(file, "\nLast actions (oldest first):\n");
  if (session.crumbs)
    for (auto i = session.crumbs->next - std::min<std::uint32_t>(session.crumbs->next, kActions); i < session.crumbs->next; ++i) {
      const auto& slot = session.crumbs->actions[i % kActions];
      put(file, slot, strnlen(slot, kActionBytes));
      put(file, "\n");
    }
  CloseHandle(file);
  const HANDLE dump = CreateFileW(session.dump_wpath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (dump == INVALID_HANDLE_VALUE) return;
  MINIDUMP_EXCEPTION_INFORMATION exception{GetCurrentThreadId(), pointers, FALSE};
  MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump,
                    MINIDUMP_TYPE(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory), pointers ? &exception : nullptr,
                    nullptr, nullptr);
  CloseHandle(dump);
}

LONG WINAPI on_exception(EXCEPTION_POINTERS* pointers) {
  if (!session.handling.exchange(true)) write_report(pointers);
  else Sleep(5000);  // bounded, in case the report writer itself failed
  return EXCEPTION_EXECUTE_HANDLER;
}

// Runtime failures that skip the exception filter are raised into it.
constexpr DWORD kRuntimeFailure = 0xE0564543;  // 'VEC'
void raise_runtime_failure(const char* what) {
  if (!session.terminate_message[0]) std::snprintf(session.terminate_message, sizeof session.terminate_message, "%s", what);
  RaiseException(kRuntimeFailure, EXCEPTION_NONCONTINUABLE, 0, nullptr);
}

void install_handlers() {
  SetUnhandledExceptionFilter(on_exception);
  std::signal(SIGABRT, [](int) { raise_runtime_failure("abort"); });
  _set_invalid_parameter_handler([](const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
    raise_runtime_failure("invalid parameter passed to a C runtime function");
  });
  _set_purecall_handler([] { raise_runtime_failure("pure virtual function call"); });
  std::set_terminate(on_terminate);
}
#else
void put(int fd, const char* text, std::size_t size) {
  while (size) {
    const auto written = ::write(fd, text, size);
    if (written <= 0) return;
    text += written;
    size -= std::size_t(written);
  }
}
void put(int fd, const char* text) { put(fd, text, std::strlen(text)); }

const char* signal_name(int signal) {
  switch (signal) {
    case SIGSEGV: return "SIGSEGV (invalid memory access)";
    case SIGBUS: return "SIGBUS (invalid memory access)";
    case SIGILL: return "SIGILL (illegal instruction)";
    case SIGFPE: return "SIGFPE (arithmetic error)";
    case SIGABRT: return "SIGABRT (abort)";
    default: return "signal";
  }
}

// Only async-signal-safe calls, apart from backtrace(), loaded before any crash.
void write_report(int signal, const void* address) {
  const int fd = open(session.report_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return;
  put(fd, session.header.data(), session.header.size());
  put(fd, "Signal: ");
  put(fd, signal_name(signal));
  if (address) {
    char hex[2 + 2 * sizeof(std::uintptr_t) + 1] = "0x";
    auto value = reinterpret_cast<std::uintptr_t>(address);
    for (std::size_t i = 0; i < 2 * sizeof value; ++i, value <<= 4)
      hex[2 + i] = "0123456789abcdef"[(value >> (8 * sizeof value - 4)) & 0xf];
    put(fd, "\nAddress: ");
    put(fd, hex, sizeof hex - 1);
  }
  if (session.terminate_message[0]) {
    put(fd, "\nMessage: ");
    put(fd, session.terminate_message);
  }
  put(fd, "\n\nStack (newest first; tools/symbolize_crash.py adds names and lines):\n");
  void* frames[64];
  backtrace_symbols_fd(frames, backtrace(frames, 64), fd);
  put(fd, "\nLast actions (oldest first):\n");
  if (session.crumbs)
    for (auto i = session.crumbs->next - std::min<std::uint32_t>(session.crumbs->next, kActions); i < session.crumbs->next; ++i) {
      const auto& slot = session.crumbs->actions[i % kActions];
      put(fd, slot, strnlen(slot, kActionBytes));
      put(fd, "\n");
    }
  close(fd);
}

void on_signal(int signal, siginfo_t* info, void*) {
  // Only a fault the kernel raised has an address; abort() and kill() do not.
  if (!session.handling.exchange(true)) write_report(signal, info && info->si_code > 0 ? info->si_addr : nullptr);
  else sleep(5);  // bounded, in case the report writer itself failed
  // SA_RESETHAND restored the default action: the process ends as it would have.
  raise(signal);
}

// A requested stop (logout, shutdown, kill) is not a crash: the next start stays quiet.
void on_stop(int signal) {
  unlink(session.marker.c_str());
  unlink(session.crumbs_file.c_str());
  raise(signal);
}

void install_handlers() {
  static std::array<char, 1 << 16> alternate_stack;
  stack_t stack{};
  stack.ss_sp = alternate_stack.data();
  stack.ss_size = alternate_stack.size();
  sigaltstack(&stack, nullptr);
  void* warm[1];
  backtrace(warm, 1);
  struct sigaction action{};
  action.sa_sigaction = on_signal;
  sigemptyset(&action.sa_mask);
  action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
  for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(signal, &action, nullptr);
  struct sigaction stop{};
  stop.sa_handler = on_stop;
  sigemptyset(&stop.sa_mask);
  stop.sa_flags = SA_RESETHAND;
  for (const int signal : {SIGTERM, SIGHUP, SIGINT}) sigaction(signal, &stop, nullptr);
  std::set_terminate(on_terminate);
}
#endif
}  // namespace

std::vector<CrashReporter::Ending> CrashReporter::start(const fs::path& directory, std::string_view build) {
  std::error_code error;
  fs::create_directories(directory, error);
  std::vector<Ending> endings;
  std::vector<fs::path> markers;
  for (const auto& entry : fs::directory_iterator(directory, error))
    if (entry.path().extension() == ".running") markers.push_back(entry.path());
  std::ranges::sort(markers);
  for (const auto& marker : markers) {
    const auto id = marker.stem().string();
    const auto dash = id.rfind('-');
    if (dash == std::string::npos || process_alive(std::atoi(id.c_str() + dash + 1))) continue;
    Ending ending;
    const auto crumbs = directory / (id + ".breadcrumbs");
    ending.actions = read_actions(crumbs);
    ending.report = directory / (id + ".crash.txt");
    ending.crashed = fs::exists(ending.report, error);
    if (!ending.crashed) {
      ending.report = directory / (id + ".ended.txt");
      std::ifstream header(marker);
      std::ofstream out(ending.report);
      out << header.rdbuf() << "Ended without a clean exit or a crash report: the system may have stopped it, for example when memory ran out.\n"
          << "\nLast actions (oldest first):\n";
      for (const auto& action : ending.actions) out << action << '\n';
    }
    fs::remove(marker, error);
    fs::remove(crumbs, error);
    endings.push_back(std::move(ending));
  }
  prune(directory);

  const auto now = local_now();
  char id[64];
  std::snprintf(id, sizeof id, "%04d%02d%02d-%02d%02d%02d-%d", now.tm_year + 1900, now.tm_mon + 1, now.tm_mday, now.tm_hour,
                now.tm_min, now.tm_sec, process_id());
  session.marker = directory / (std::string(id) + ".running");
  session.crumbs_file = directory / (std::string(id) + ".breadcrumbs");
  session.header = "Vecto crash report\nBuild: " + std::string(build) + "\nSession: " + id + "\n";
  session.report_path = (directory / (std::string(id) + ".crash.txt")).string();
#ifdef _WIN32
  session.report_wpath = (directory / (std::string(id) + ".crash.txt")).wstring();
  session.dump_wpath = (directory / (std::string(id) + ".dmp")).wstring();
#endif
  std::ofstream(session.marker) << "Build: " << build << "\nSession: " << id << '\n';
  map_breadcrumbs(session.crumbs_file);
  install_handlers();
  std::atexit([] { CrashReporter::finish(); });  // exit() from a library or a lost display connection
  return endings;
}

void CrashReporter::record(std::string_view action) noexcept {
  auto* crumbs = session.crumbs;
  if (!crumbs || action.empty()) return;
  constexpr std::size_t kStamp = 9;  // "HH:MM:SS "
  const auto now = local_now();
  auto& slot = crumbs->actions[crumbs->next % kActions];
  std::snprintf(slot, kActionBytes, "%02d:%02d:%02d %.*s", now.tm_hour, now.tm_min, now.tm_sec,
                int(std::min(action.size(), kActionBytes - kStamp - 1)), action.data());
  ++crumbs->next;
}

void CrashReporter::finish() noexcept {
  if (session.marker.empty()) return;
  unmap_breadcrumbs();
  std::error_code error;
  fs::remove(session.marker, error);
  fs::remove(session.crumbs_file, error);
  session.marker.clear();
}

bool process_running(int pid, long long written_ms) {
  if (!process_alive(pid)) return false;
#ifdef _WIN32
  if (written_ms <= 0) return true;
  const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
  if (!process) return true;
  FILETIME created{}, exited{}, kernel{}, user{};
  const bool known = GetProcessTimes(process, &created, &exited, &kernel, &user);
  CloseHandle(process);
  if (!known) return true;
  // FILETIME counts 100 ns from 1601; 11644473600000 ms separate it from the Unix epoch.
  const auto ticks = (static_cast<unsigned long long>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
  const auto started_ms = static_cast<long long>(ticks / 10000ULL) - 11644473600000LL;
  return started_ms <= written_ms + 1000;
#else
  (void)written_ms;
  return true;
#endif
}

}  // namespace vecto::ui::windows
