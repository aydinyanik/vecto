#include "output_verification.hpp"
#include "output_verification_result.hpp"
#include <windows.h>
#include <array>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace vecto::application {
namespace {
struct Child final {
  HANDLE process{},thread{},job{};
  ~Child() {
    if(process && WaitForSingleObject(process,0)==WAIT_TIMEOUT) {
      TerminateProcess(process,1); WaitForSingleObject(process,5000);
    }
    if(thread) CloseHandle(thread);
    if(process) CloseHandle(process);
    if(job) CloseHandle(job);
  }
};
std::wstring quoted(const std::wstring& input) {
  std::wstring result=L"\""; std::size_t slashes{};
  for(auto c:input) {
    if(c==L'\\') { ++slashes; continue; }
    result.append(c==L'"'?slashes*2+1:slashes,L'\\'); slashes=0; result+=c;
  }
  result.append(slashes*2,L'\\'); result+=L'"'; return result;
}
std::filesystem::path verifier_executable() {
  std::vector<wchar_t> path(32768);
  const auto count=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
  if(!count || count>=path.size()) throw std::runtime_error("Could not locate output verifier runtime");
  const auto helper=std::filesystem::path(std::wstring(path.data(),count)).parent_path()/L"vecto-output-verify.exe";
  if(!std::filesystem::is_regular_file(helper))
    throw std::runtime_error("Output verifier runtime is missing; repair the Vecto installation");
  return helper;
}
}
image_io::DecodedImage verify_output_in_process(const std::filesystem::path& file,
    std::uint32_t width,std::uint32_t height,const core::RasterExportPreset& preset,std::stop_token stop,
    core::OutputColorProfile profile) {
  if(stop.stop_requested()) throw std::runtime_error("Output verification cancelled");
  const auto helper=verifier_executable();
  const auto preview=file.parent_path()/L"verified-preview.bin";
  const auto mode=std::filesystem::path(detail::output_verifier_mode(preset,profile)).wstring();
  const auto compression=preset.format==core::OutputFormat::png?std::to_wstring(preset.png_compression_level):
      preset.format==core::OutputFormat::exr?std::filesystem::path(std::string(core::exr_compression_name(preset.exr_compression))).wstring():L"-";
  const auto compression_level=preset.format==core::OutputFormat::exr?
      std::to_wstring(preset.exr_dwa_compression_level):L"-";
  auto command=quoted(helper.wstring())+L" "+quoted(file.wstring())+L" "+std::to_wstring(width)+L" "+
      std::to_wstring(height)+L" "+mode+L" "+compression+L" "+compression_level+L" "+quoted(preview.wstring());
  Child child;
  child.job=CreateJobObjectW(nullptr,nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_PROCESS_MEMORY;
  limits.ProcessMemoryLimit=256ULL*1024*1024; // Includes decoder scratch and preview; fail rather than overcommit.
  if(!child.job || !SetInformationJobObject(child.job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
    throw std::runtime_error("Could not create an owned output verification job");
  STARTUPINFOW startup{}; startup.cb=sizeof(startup); PROCESS_INFORMATION process{};
  if(!CreateProcessW(helper.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,
      nullptr,helper.parent_path().c_str(),&startup,&process))
    throw std::runtime_error("Output verifier could not start (Win32 error "+std::to_string(GetLastError())+")");
  child.process=process.hProcess; child.thread=process.hThread;
  if(!AssignProcessToJobObject(child.job,child.process) || ResumeThread(child.thread)==DWORD(-1))
    throw std::runtime_error("Output verifier process ownership could not be established");
  for(;;) {
    if(stop.stop_requested()) throw std::runtime_error("Output verification cancelled");
    const auto waited=WaitForSingleObject(child.process,25);
    if(waited==WAIT_OBJECT_0) break;
    if(waited!=WAIT_TIMEOUT) throw std::runtime_error("Output verifier wait failed");
  }
  DWORD exit{};
  if(!GetExitCodeProcess(child.process,&exit) || exit!=0) detail::throw_output_verifier_failure(preview);
  if(stop.stop_requested()) throw std::runtime_error("Output verification cancelled");
  return detail::read_output_verifier_result(preview,width,height,preset,profile);
}
} // namespace vecto::application
