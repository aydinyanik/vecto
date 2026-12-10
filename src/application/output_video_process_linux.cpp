#include "output_video_process.hpp"
#include "vecto/application/video_runtime.hpp"
#include <sys/socket.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <signal.h>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace vecto::application {
namespace {
// PR_SET_PDEATHSIG belongs to the thread that forks, not to this process: when that thread
// ends, the child is killed. A retained decoder outlives the job thread that happened to
// start its process, and its next read would find the process dead with an empty log. Every
// child is therefore forked from this one thread, which lives until the application exits,
// so the signal still means what it is for: never leave a process behind this application.
class ForkThread final {
 public:
  // `child` runs in the forked child, may use only async-signal-safe calls and never returns.
  pid_t fork_with(const std::function<void()>& child) {
    const std::lock_guard one_at_a_time(calls_);
    std::unique_lock lock(mutex_);
    child_ = &child;
    done_ = false;
    wake_.notify_all();
    finished_.wait(lock, [this] { return done_; });
    return pid_;
  }

 private:
  void run(std::stop_token stop) {
    std::unique_lock lock(mutex_);
    while (wake_.wait(lock, stop, [this] { return child_ != nullptr; })) {
      const auto* child = std::exchange(child_, nullptr);
      pid_ = fork();
      if (pid_ == 0) {
        (*child)();
        _exit(127);
      }
      done_ = true;
      finished_.notify_all();
    }
  }
  std::mutex calls_, mutex_;
  std::condition_variable_any wake_;
  std::condition_variable_any finished_;
  const std::function<void()>* child_{};
  pid_t pid_{-1};
  bool done_{};
  std::jthread thread_{[this](std::stop_token stop) { run(stop); }};  // last: starts once the members above exist
};
ForkThread& fork_thread() {
  static ForkThread thread;
  return thread;
}
// A process killed by a signal writes nothing to its log: never report an empty failure.
std::string process_failure(int status, const std::filesystem::path& log) {
  auto detail = video_process_text(log);
  if (!detail.empty()) return detail;
  if (WIFSIGNALED(status)) return "ended by signal " + std::to_string(WTERMSIG(status));
  return "exit code " + std::to_string(WEXITSTATUS(status));
}
}  // namespace

struct OutputVideoProcess::Impl final {
  pid_t pid{-1};
  int input{-1};
  std::filesystem::path log;
  std::string name;
  std::stop_token stop;
  ~Impl() {
    if(input>=0) close(input);
    if(pid>0) { kill(pid,SIGKILL); while(waitpid(pid,nullptr,0)<0 && errno==EINTR) {} }
  }
  void cancelled() const { if(stop.stop_requested()) throw std::runtime_error("AV1 render cancelled"); }
};
OutputVideoProcess::OutputVideoProcess(std::string_view tool,const std::vector<std::string>& arguments,
    const std::filesystem::path& log,std::stop_token stop,bool capture_output) : impl_(std::make_unique<Impl>()) {
  auto& s=*impl_; s.log=log; s.stop=stop; s.cancelled();
  const auto executable=video_executable(tool);
  s.name=executable.filename().string();
  if(access(executable.c_str(),X_OK)!=0)
    throw std::runtime_error("Video runtime executable is missing or not executable: "+executable.string());
  std::vector<std::string> values{executable.string()}; values.insert(values.end(),arguments.begin(),arguments.end());
  std::vector<char*> argv; for(auto& value:values) argv.push_back(value.data()); argv.push_back(nullptr);
  const int output=open(log.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
  if(output<0) throw std::runtime_error("Could not open AV1 process log");
  int pair[2]{};
  if(socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)!=0) {
    close(output); throw std::runtime_error("Could not create AV1 input stream");
  }
  const auto parent=getpid();
  s.pid=fork_thread().fork_with([&] {
    // Only async-signal-safe operations between fork and exec in the UI process.
    if(prctl(PR_SET_PDEATHSIG,SIGKILL)!=0 || getppid()!=parent) _exit(126);
    if(capture_output) {
      const int null=open("/dev/null",O_RDONLY);
      if(null<0 || dup2(null,STDIN_FILENO)<0 || dup2(pair[1],STDOUT_FILENO)<0) _exit(126);
      close(null);
    } else if(dup2(pair[1],STDIN_FILENO)<0 || dup2(output,STDOUT_FILENO)<0) _exit(126);
    if(dup2(output,STDERR_FILENO)<0) _exit(126);
    close(pair[0]); close(pair[1]); close(output);
    execv(argv.front(),argv.data()); _exit(127);
  });
  close(pair[1]); close(output); s.input=pair[0];
  if(s.pid<0) throw std::runtime_error("Could not start AV1 encoder process");
  if(fcntl(s.input,F_SETFL,O_NONBLOCK)<0) throw std::runtime_error("Could not configure AV1 input stream");
}
OutputVideoProcess::~OutputVideoProcess()=default;
std::size_t OutputVideoProcess::read(std::span<std::uint8_t> bytes,std::stop_token stop) {
  auto& s=*impl_;
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
  while(!bytes.empty()) {
    s.cancelled();
    if(stop.stop_requested()) throw std::runtime_error("Video decode cancelled");
    const auto count=recv(s.input,bytes.data(),bytes.size(),0);
    if(count>=0) return static_cast<std::size_t>(count);
    if(errno==EINTR) continue;
    if(errno!=EAGAIN && errno!=EWOULDBLOCK)
      throw std::runtime_error("Cannot read external FFmpeg output: "+std::generic_category().message(errno));
    if(std::chrono::steady_clock::now()>=deadline) throw std::runtime_error("External FFmpeg output timed out");
    pollfd fd{s.input,POLLIN,0}; poll(&fd,1,25);
  }
  return 0;
}
void OutputVideoProcess::write(std::span<const std::uint8_t> bytes) {
  auto& s=*impl_;
  while(!bytes.empty()) {
    s.cancelled();
    const auto count=send(s.input,bytes.data(),bytes.size(),MSG_NOSIGNAL);
    if(count>0) { bytes=bytes.subspan(static_cast<std::size_t>(count)); continue; }
    if(count<0 && errno==EINTR) continue;
    if(count<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) {
      pollfd fd{s.input,POLLOUT,0}; poll(&fd,1,50); continue;
    }
    throw std::runtime_error("AV1 encoder rejected the frame stream: "+video_process_text(s.log));
  }
}
void OutputVideoProcess::finish() {
  auto& s=*impl_;
  if(s.input>=0) { close(s.input); s.input=-1; }
  int status{};
  while(s.pid>0) {
    s.cancelled();
    const auto result=waitpid(s.pid,&status,WNOHANG);
    if(result==s.pid) { s.pid=-1; break; }
    if(result<0 && errno!=EINTR) throw std::runtime_error("Could not wait for AV1 encoder");
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  if(!WIFEXITED(status) || WEXITSTATUS(status)!=0)
    throw std::runtime_error("Video process "+s.name+" failed: "+process_failure(status,s.log));
}
} // namespace vecto::application
