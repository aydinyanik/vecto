#pragma once
// The process's one CPU budget (AGENTS.md rule 18): the logical cores available to the process.
// The UI thread keeps one core; every other consumer leases from the rest, so the leases never
// add up to more than the cores: playback cache jobs (one core each while they run), CPU leases
// for codec and solver threads (PlaybackCache::reserve_cpus), the shared work pool (a core per
// worker while task groups have queued tasks) and external decode processes (the cores their
// threads keep busy).
//
// Priority: the background playback cache fill yields to everything else. Its jobs start only on
// cores that waiting pool task groups (demand) and foreground decode processes (deficit) do not
// still lack, and every released core goes to a foreground process's deficit first. Pool task
// groups are foreground whoever submits them (an export render, physics threads): a busy
// foreground pool user pauses the fill until its groups drain.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace vecto::core {

// Max-min fair share of `cores` for a consumer wanting `wanted` while the active `others` want
// theirs: requests below an equal split keep their size, the rest split what remains equally
// (rounded up: a budget grants only cores that are free, so a remainder does not stay idle).
// At least 1, at most `wanted`.
[[nodiscard]] unsigned fair_thread_share(unsigned cores, std::span<const unsigned> others, unsigned wanted);
// The cores an external decode process with `threads` decode threads keeps busy, rounded, at least
// 1. Measured (FFmpeg 8.1, H.264 1440x2560 to a raw pipe): about 0.6 core per decode thread plus
// 0.8 for its demuxer, raw encoder and pipe writes.
[[nodiscard]] unsigned process_cores(unsigned threads) noexcept;
// The most decode threads whose process_cores() fit in `cores` (at least 1).
[[nodiscard]] unsigned process_threads(unsigned cores) noexcept;

class ProcessThreads;

class CpuBudget final {
 public:
  // `cores`: the logical cores available (at least 1). Tests construct their own budgets.
  explicit CpuBudget(unsigned cores);
  ~CpuBudget();
  CpuBudget(const CpuBudget&) = delete;
  CpuBudget& operator=(const CpuBudget&) = delete;
  // The process budget, sized by available_cores() when first used.
  [[nodiscard]] static CpuBudget& shared();
  // Logical cores in this process's CPU affinity (Linux), else the hardware threads.
  [[nodiscard]] static unsigned available_cores() noexcept;

  [[nodiscard]] unsigned cores() const noexcept { return cores_; }
  // Cores the leases share: all but the UI thread's (at least one).
  [[nodiscard]] unsigned limit() const noexcept { return limit_; }
  [[nodiscard]] unsigned leased() const noexcept { return leased_.load(); }
  // The most cores leased at once since construction (diagnostic).
  [[nodiscard]] unsigned peak() const noexcept { return peak_.load(); }
  // Up to `wanted` of the cores free now, leaving `keep_free` of them free; 0 when none. Never
  // blocks and never leases beyond limit().
  [[nodiscard]] unsigned acquire(unsigned wanted, unsigned keep_free = 0) noexcept;
  // Returns cores: foreground process deficits take them first, the rest wakes waiting pools (one
  // waiter per core). Never call it while holding a mutex that a registered wake function takes.
  void release(unsigned count) noexcept;
  // Pool workers waiting for a core while tasks are queued (foreground demand). A drop does not
  // wake anyone: call notify() with it once no mutex a wake function takes is held.
  void add_demand(int delta) noexcept { demand_.fetch_add(unsigned(delta)); }
  [[nodiscard]] unsigned demand() const noexcept { return demand_.load(); }
  // Cores foreground decode processes run threads for but could not be charged yet.
  [[nodiscard]] unsigned deficit() const noexcept { return deficit_.load(); }
  // Cores background work (playback cache jobs and their decoders) leaves free.
  [[nodiscard]] unsigned background_reserve() const noexcept { return demand_.load() + deficit_.load(); }
  // Wakes waiters for `cores` that became usable without a release (demand or deficit dropped).
  void notify(unsigned cores) noexcept;
  // Registers a pool whose `waiting` threads wait for usable cores: release() and notify() call
  // `wake(cores)` (which locks the pool's mutex and wakes up to that many waiters) while `waiting`
  // is nonzero. A waiter increments `waiting` and then tries acquire() again under its mutex before
  // it blocks. The registration ends with the returned handle; `wake` and `waiting` must outlive it.
  [[nodiscard]] std::shared_ptr<void> watch(std::function<void(unsigned)> wake, const std::atomic<unsigned>& waiting);

  // A playback cache job runs on this thread from begin_job() to end_job(): the first external
  // process it starts or wakes runs its first thread on the job's core (lent once per job), and the
  // processes it used are parked when it ends (their FFmpeg idles on a full pipe until the next job).
  static void begin_job() noexcept;
  void end_job() noexcept;
  [[nodiscard]] static bool in_job() noexcept;

  // Running external processes and the threads they run and are charged for (diagnostic).
  struct ProcessUsage final { std::size_t processes{}; unsigned threads{}, charged{}, deficit{}; };
  [[nodiscard]] ProcessUsage processes() const;

 private:
  friend class ProcessThreads;
  struct Watcher final { std::function<void(unsigned)> wake; const std::atomic<unsigned>* waiting{}; };
  // Under process_mutex_: released cores go to foreground deficits first; returns those left.
  unsigned top_up(unsigned released) noexcept;
  void give_back(unsigned count) noexcept;  // under process_mutex_
  unsigned cores_{}, limit_{};
  std::atomic<unsigned> leased_{}, peak_{}, demand_{}, deficit_{};
  std::mutex watch_mutex_;
  std::vector<std::shared_ptr<Watcher>> watchers_;  // watch_mutex_
  mutable std::mutex process_mutex_;                 // taken before watch_mutex_
  std::vector<ProcessThreads*> running_;             // process_mutex_, oldest first
};

// The threads of one external process, which keeps its thread count from start to end.
// Foreground processes (any not started inside a playback cache job) take their max-min fair share
// of the leasable cores less one (for their caller's in-process work) among the active foreground
// processes, whatever is free: the cores they cannot be charged yet are their deficit, which
// background cache jobs leave free and released cores fill first. Background processes (cache
// lanes) take their fair share of the cores free now among the background processes, leaving the
// background reserve and one more core free; the job lends its own core to the first one. At least
// one thread runs. A parked process (idle, blocked on a full pipe) returns its cores; on waking it
// is charged again (a background one only what is free). Shares rebalance when a process starts
// again: on a seek, or when rebalance_wanted() asks a sequential reader to restart at a keyframe.
class ProcessThreads final {
 public:
  ProcessThreads(CpuBudget& budget, unsigned wanted) : budget_(budget), wanted_(wanted ? wanted : 1) {}
  ~ProcessThreads() { stop(); }
  ProcessThreads(const ProcessThreads&) = delete;
  ProcessThreads& operator=(const ProcessThreads&) = delete;
  // A process starts (ending a running one first); returns its decode thread count.
  unsigned start();
  // The process ended: its charge returns to the budget.
  void stop() noexcept;
  void set_active(bool active) noexcept;
  // Whether a restart now would change this running process's threads at least twofold and by two
  // or more cores: grow when cores came free, shrink when others are short of their share.
  [[nodiscard]] bool rebalance_wanted() const;
  [[nodiscard]] unsigned wanted() const noexcept { return wanted_; }
  [[nodiscard]] unsigned threads() const noexcept;
  [[nodiscard]] unsigned charged() const noexcept;
  [[nodiscard]] bool background() const noexcept;

 private:
  friend class CpuBudget;
  // Under the budget's process_mutex_: the cores a start now would run on (charged or owed).
  [[nodiscard]] unsigned share_now(bool background) const;
  void park() noexcept;
  CpuBudget& budget_;
  const unsigned wanted_;
  // budget_.process_mutex_
  unsigned threads_{}, cores_{}, charged_{}, owed_{}, lent_{};
  std::uint64_t job_{};  // the playback cache job using it (background); 0: foreground
  bool background_{}, running_{}, active_{true};
};

}  // namespace vecto::core
