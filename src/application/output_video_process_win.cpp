#include "output_video_process.hpp"
#include "vecto/application/video_runtime.hpp"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <string>

namespace vecto::application {
namespace {
struct Handle final {
  HANDLE value{};
  ~Handle() { reset(); }
  void reset(HANDLE next=nullptr) { if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); value=next; }
};
std::wstring wide(std::string_view value) {
  const auto count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),nullptr,0);
  if(!count) throw std::runtime_error("Invalid AV1 process argument");
  std::wstring result(count,L'\0'); MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),result.data(),count);
  return result;
}
std::wstring quote(std::wstring_view value) {
  std::wstring result=L"\""; unsigned slashes{};
  for(const auto c:value) {
    if(c==L'\\') { ++slashes; continue; }
    result.append(c==L'"'?slashes*2+1:slashes,L'\\'); slashes=0; result+=c;
  }
  result.append(slashes*2,L'\\'); result+=L'"'; return result;
}
// The capture stream is a named pipe so that its read end can be overlapped: a read then
// waits for data itself instead of polling. Polling an anonymous pipe delivered one child
// write (32 KiB from FFmpeg) per 25 ms wait, about 1.3 MB/s of raw frames.
constexpr DWORD kCaptureBufferBytes = 1024 * 1024;
bool create_capture_pipe(Handle& read_end, Handle& write_end, SECURITY_ATTRIBUTES& inheritable) {
  static std::atomic<unsigned> serial{};
  const std::wstring name = L"\\\\.\\pipe\\vecto-video-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
      std::to_wstring(serial.fetch_add(1));
  read_end.value = CreateNamedPipeW(name.c_str(),
      PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
      PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
      1, 0, kCaptureBufferBytes, 0, nullptr);
  if (read_end.value == INVALID_HANDLE_VALUE) return false;
  // The child's end stays synchronous: it is an ordinary standard output handle.
  write_end.value = CreateFileW(name.c_str(), GENERIC_WRITE, 0, &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  return write_end.value != INVALID_HANDLE_VALUE;
}
}
struct OutputVideoProcess::Impl final {
  Handle input,process,job;
  Handle read_ready; // manual-reset event of the capture stream's overlapped reads
  std::filesystem::path log;
  std::stop_token stop;
  ~Impl() { if(process.value) { TerminateProcess(process.value,1); WaitForSingleObject(process.value,INFINITE); } }
  void cancelled() const { if(stop.stop_requested()) throw std::runtime_error("AV1 render cancelled"); }
};
OutputVideoProcess::OutputVideoProcess(std::string_view tool,const std::vector<std::string>& arguments,
    const std::filesystem::path& log,std::stop_token stop,bool capture_output) : impl_(std::make_unique<Impl>()) {
  auto& s=*impl_; s.log=log; s.stop=stop; s.cancelled();
  const auto executable=video_executable(tool);
  if(!std::filesystem::is_regular_file(executable))
    throw std::runtime_error("Video runtime executable is missing: "+video_path(executable));
  auto command=quote(executable.wstring()); for(const auto& arg:arguments) command+=L" "+quote(wide(arg));
  SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
  Handle input,output,thread,null;
  if (capture_output) {
    s.read_ready.value = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!s.read_ready.value || !create_capture_pipe(s.input, input, security))
      throw std::runtime_error("Could not create external FFmpeg output stream");
  } else if (!CreatePipe(&input.value,&s.input.value,&security,0) || !SetHandleInformation(s.input.value,HANDLE_FLAG_INHERIT,0)) {
    throw std::runtime_error("Could not create AV1 input stream");
  }
  output.value=CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(output.value==INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open AV1 process log");
  if(capture_output) {
    null.value=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr);
    if(null.value==INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open external FFmpeg input");
  }
  s.job.value=CreateJobObjectW(nullptr,nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{}; limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if(!s.job.value || !SetInformationJobObject(s.job.value,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
    throw std::runtime_error("Could not contain the AV1 process");
  SIZE_T bytes{}; InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
  std::vector<std::uint8_t> storage(bytes); auto* attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  if(!InitializeProcThreadAttributeList(attributes,1,0,&bytes)) throw std::runtime_error("Could not initialize AV1 process handles");
  struct Cleanup { LPPROC_THREAD_ATTRIBUTE_LIST value; ~Cleanup(){DeleteProcThreadAttributeList(value);} } cleanup{attributes};
  HANDLE handles[]{input.value,output.value,null.value};
  if(!UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,
      (capture_output?3:2)*sizeof(HANDLE),nullptr,nullptr))
    throw std::runtime_error("Could not assign AV1 process handles");
  STARTUPINFOEXW startup{}; startup.StartupInfo.cb=sizeof(startup); startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput=capture_output?null.value:input.value;
  startup.StartupInfo.hStdOutput=capture_output?input.value:output.value; startup.StartupInfo.hStdError=output.value;
  startup.lpAttributeList=attributes;
  PROCESS_INFORMATION child{};
  if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,
      CREATE_NO_WINDOW|CREATE_SUSPENDED|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&child))
    throw std::runtime_error("Could not start AV1 encoder process");
  s.process.value=child.hProcess; thread.value=child.hThread;
  if(!AssignProcessToJobObject(s.job.value,s.process.value) || ResumeThread(thread.value)==DWORD(-1))
    throw std::runtime_error("Could not start contained AV1 process");
}
OutputVideoProcess::~OutputVideoProcess()=default;
std::size_t OutputVideoProcess::read(std::span<std::uint8_t> bytes,std::stop_token stop) {
  auto& s=*impl_;
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
  // The pipe ends (broken pipe) only after the child closed its end and everything it wrote
  // was read, so its last output is never dropped.
  const auto ended = [](DWORD error) { return error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF; };
  while(!bytes.empty()) {
    s.cancelled();
    if(stop.stop_requested()) throw std::runtime_error("Video decode cancelled");
    OVERLAPPED pending{};
    pending.hEvent = s.read_ready.value;
    const auto wanted = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), kCaptureBufferBytes));
    DWORD count{};
    if (ReadFile(s.input.value, bytes.data(), wanted, &count, &pending)) {
      if (count) return count;
      continue;
    }
    if (ended(GetLastError())) return 0;
    if (GetLastError() != ERROR_IO_PENDING) throw std::runtime_error("Cannot read external FFmpeg output");

    // The read is in flight: wake at once for data, and every 25 ms to notice cancellation
    // or the idle limit. A read given up is cancelled and reaped before its buffer is left.
    const auto abandon = [&] {
      CancelIoEx(s.input.value, &pending);
      GetOverlappedResult(s.input.value, &pending, &count, TRUE);
    };
    while (WaitForSingleObject(s.read_ready.value, 25) != WAIT_OBJECT_0) {
      if (s.stop.stop_requested()) { abandon(); s.cancelled(); }
      if (stop.stop_requested()) { abandon(); throw std::runtime_error("Video decode cancelled"); }
      if (std::chrono::steady_clock::now() >= deadline) { abandon(); throw std::runtime_error("External FFmpeg output timed out"); }
    }
    if (!GetOverlappedResult(s.input.value, &pending, &count, FALSE)) {
      if (ended(GetLastError())) return 0;
      throw std::runtime_error("Cannot read external FFmpeg output");
    }
    if (count) return count;
  }
  return 0;
}
void OutputVideoProcess::write(std::span<const std::uint8_t> bytes) {
  auto& s=*impl_;
  // Killing the reader also releases a blocked WriteFile when cancellation wins.
  std::stop_callback cancel(s.stop,[&s]{TerminateProcess(s.process.value,1);});
  while(!bytes.empty()) {
    s.cancelled(); DWORD count{};
    if(!WriteFile(s.input.value,bytes.data(),static_cast<DWORD>(std::min<std::size_t>(bytes.size(),1024*1024)),&count,nullptr) || !count) {
      s.cancelled(); throw std::runtime_error("AV1 encoder rejected the frame stream: "+video_process_text(s.log));
    }
    bytes=bytes.subspan(count);
  }
}
void OutputVideoProcess::finish() {
  auto& s=*impl_; s.input.reset();
  for(;;) {
    s.cancelled(); const auto result=WaitForSingleObject(s.process.value,25);
    if(result==WAIT_OBJECT_0) break;
    if(result!=WAIT_TIMEOUT) throw std::runtime_error("Could not wait for AV1 encoder");
  }
  DWORD status{};
  if(!GetExitCodeProcess(s.process.value,&status) || status) throw std::runtime_error("AV1 process failed: "+video_process_text(s.log));
  s.process.reset();
}
} // namespace vecto::application
