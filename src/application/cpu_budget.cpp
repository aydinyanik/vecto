#include "vecto/core/cpu_budget.hpp"

#include <algorithm>
#include <thread>
#include <utility>
#if defined(__linux__)
#include <sched.h>
#endif

namespace vecto::core {
namespace {
// Tenths of a core: an FFmpeg decode thread keeps about 0.6 busy, the process's other work 0.8.
constexpr unsigned kThreadTenths = 6, kProcessTenths = 8;
// The playback cache job running on this thread: its id, and whether its core is still free to lend.
struct JobContext final { std::uint64_t id{}; bool lendable{}; };
thread_local JobContext job_context;
std::atomic<std::uint64_t> next_job{};
}  // namespace

unsigned fair_thread_share(unsigned cores, std::span<const unsigned> others, unsigned wanted) {
  wanted = std::max(1u, wanted);
  std::vector<unsigned> wants(others.begin(), others.end());
  wants.push_back(wanted);
  std::ranges::sort(wants);
  // Water filling: the smallest requests that fit an equal split of what is left keep their size.
  // The split rounds up: the budget grants only free cores, so a remainder is not left idle.
  unsigned left = std::max(1u, cores);
  for (std::size_t i = 0; i < wants.size(); ++i) {
    const auto rest = unsigned(wants.size() - i);
    const auto share = (left + rest - 1) / rest;
    if (wants[i] > share) return std::clamp(share, 1u, wanted);
    left -= wants[i];
  }
  return wanted;
}

unsigned process_cores(unsigned threads) noexcept {
  return std::max(1u, (kProcessTenths + kThreadTenths * threads + 5) / 10);
}

unsigned process_threads(unsigned cores) noexcept {
  unsigned threads = 1;
  while (process_cores(threads + 1) <= cores) ++threads;
  return threads;
}

CpuBudget::CpuBudget(unsigned cores) : cores_(std::max(1u, cores)), limit_(std::max(1u, cores_ - 1)) {}
CpuBudget::~CpuBudget() = default;

CpuBudget& CpuBudget::shared() {
  static CpuBudget budget(available_cores());
  return budget;
}

unsigned CpuBudget::available_cores() noexcept {
#if defined(__linux__)
  cpu_set_t set;
  CPU_ZERO(&set);
  if (sched_getaffinity(0, sizeof set, &set) == 0)
    if (const int count = CPU_COUNT(&set); count > 0) return unsigned(count);
#endif
  return std::max(1u, std::thread::hardware_concurrency());
}

unsigned CpuBudget::acquire(unsigned wanted, unsigned keep_free) noexcept {
  auto current = leased_.load();
  for (;;) {
    const auto free = limit_ > current ? limit_ - current : 0u;
    const auto count = std::min(wanted, free > keep_free ? free - keep_free : 0u);
    if (!count) return 0;
    if (leased_.compare_exchange_weak(current, current + count)) {
      auto peak = peak_.load();
      while (peak < current + count && !peak_.compare_exchange_weak(peak, current + count)) {}
      return count;
    }
  }
}

unsigned CpuBudget::top_up(unsigned released) noexcept {
  unsigned taken{};
  for (auto* process : running_) {
    if (!process->owed_ || !process->active_) continue;
    // One core stays free for the caller's in-process work, as when the process started.
    const auto got = acquire(process->owed_, 1);
    if (!got) break;
    process->charged_ += got;
    process->owed_ -= got;
    deficit_ -= got;
    taken += got;
  }
  return released > taken ? released - taken : 0;
}

void CpuBudget::release(unsigned count) noexcept {
  if (!count) return;
  leased_.fetch_sub(count);
  auto left = count;
  if (deficit_.load()) {
    const std::scoped_lock lock(process_mutex_);
    left = top_up(count);
  }
  notify(left);
}

void CpuBudget::give_back(unsigned count) noexcept {
  if (!count) return;
  leased_.fetch_sub(count);
  notify(top_up(count));
}

void CpuBudget::notify(unsigned cores) noexcept {
  if (!cores) return;
  // A waiter counts itself before trying acquire() again, and this reads its count after the
  // cores became usable (both sequentially consistent): it either sees them or is woken here.
  const std::scoped_lock lock(watch_mutex_);
  for (const auto& watcher : watchers_)
    if (watcher->waiting->load()) watcher->wake(cores);
}

std::shared_ptr<void> CpuBudget::watch(std::function<void(unsigned)> wake, const std::atomic<unsigned>& waiting) {
  auto watcher = std::make_shared<Watcher>(Watcher{std::move(wake), &waiting});
  {
    const std::scoped_lock lock(watch_mutex_);
    watchers_.push_back(watcher);
  }
  return std::shared_ptr<void>(watcher.get(), [this, watcher](void*) {
    const std::scoped_lock lock(watch_mutex_);
    std::erase(watchers_, watcher);
  });
}

void CpuBudget::begin_job() noexcept { job_context = {++next_job, true}; }

bool CpuBudget::in_job() noexcept { return job_context.id != 0; }

void CpuBudget::end_job() noexcept {
  const auto id = std::exchange(job_context, {}).id;
  if (!id) return;
  const std::scoped_lock lock(process_mutex_);
  for (auto* process : running_)
    if (process->job_ == id && process->active_) {
      process->active_ = false;
      process->park();
    }
}

CpuBudget::ProcessUsage CpuBudget::processes() const {
  const std::scoped_lock lock(process_mutex_);
  ProcessUsage usage{running_.size(), 0, 0, 0};
  for (const auto* process : running_) {
    usage.threads += process->threads_;
    usage.charged += process->charged_;
    usage.deficit += process->owed_;
  }
  return usage;
}

unsigned ProcessThreads::share_now(bool background) const {
  std::vector<unsigned> others;
  for (const auto* other : budget_.running_)
    if (other != this && other->active_ && other->background_ == background) others.push_back(process_cores(other->wanted_));
  const auto want = process_cores(wanted_);
  // Foreground: the fair share of the leasable cores less one for the caller's in-process work.
  if (!background) return fair_thread_share(budget_.limit_ > 1 ? budget_.limit_ - 1 : 1, others, want);
  // Background: the fair share of the cores free now (with this process's own), leaving the
  // background reserve and one more core free; a lent core comes on top.
  const auto fair = fair_thread_share(budget_.limit_, others, want);
  const auto own = running_ && active_ ? charged_ : 0u;
  const auto leased = budget_.leased_.load() - std::min(budget_.leased_.load(), own);
  const auto free = budget_.limit_ > leased ? budget_.limit_ - leased : 0u;
  const auto keep = 1 + budget_.background_reserve();
  const auto lent = running_ && active_ ? lent_ : unsigned(job_context.lendable);
  return std::min(fair, (free > keep ? free - keep : 0u) + lent);
}

unsigned ProcessThreads::start() {
  stop();
  const std::scoped_lock lock(budget_.process_mutex_);
  job_ = job_context.id;
  background_ = job_ != 0;
  if (background_) {
    cores_ = share_now(true);
    lent_ = job_context.lendable && cores_ ? 1 : 0;
    if (lent_) job_context.lendable = false;
    charged_ = budget_.acquire(cores_ - lent_, 1 + budget_.background_reserve());
    cores_ = charged_ + lent_;
    owed_ = 0;
  } else {
    cores_ = share_now(false);
    charged_ = budget_.acquire(cores_, 1);
    owed_ = cores_ - charged_;
    budget_.deficit_ += owed_;
    lent_ = 0;
  }
  threads_ = std::min(wanted_, process_threads(std::max(1u, cores_)));
  running_ = true;
  budget_.running_.push_back(this);
  if (!active_) park();
  return threads_;
}

void ProcessThreads::park() noexcept {
  budget_.deficit_ -= owed_;
  const auto dropped = std::exchange(owed_, 0u);
  if (lent_ && job_ == job_context.id) job_context.lendable = true;  // the job's core returns to the job
  lent_ = 0;
  budget_.give_back(std::exchange(charged_, 0u));
  budget_.notify(dropped);
}

void ProcessThreads::stop() noexcept {
  const std::scoped_lock lock(budget_.process_mutex_);
  if (!running_) return;
  std::erase(budget_.running_, this);
  park();
  threads_ = cores_ = 0;
  running_ = false;
}

void ProcessThreads::set_active(bool active) noexcept {
  const std::scoped_lock lock(budget_.process_mutex_);
  if (active_ == active) return;
  active_ = active;
  if (!running_) return;
  if (!active) { park(); return; }
  // Waking: charged again for the cores its threads run on, a background process only what is free.
  if (background_) {
    if (job_context.id) job_ = job_context.id;
    lent_ = job_context.lendable && cores_ ? 1 : 0;
    if (lent_) job_context.lendable = false;
    charged_ = budget_.acquire(cores_ - lent_, 1 + budget_.background_reserve());
  } else {
    charged_ = budget_.acquire(cores_, 1);
    owed_ = cores_ - charged_;
    budget_.deficit_ += owed_;
  }
}

bool ProcessThreads::rebalance_wanted() const {
  const std::scoped_lock lock(budget_.process_mutex_);
  if (!running_ || !active_) return false;
  const auto now = std::max(1u, share_now(background_));
  const auto current = std::max(1u, cores_);
  return (now >= 2 * current && now >= current + 2) || (current >= 2 * now && current >= now + 2);
}

unsigned ProcessThreads::threads() const noexcept {
  const std::scoped_lock lock(budget_.process_mutex_);
  return threads_;
}

unsigned ProcessThreads::charged() const noexcept {
  const std::scoped_lock lock(budget_.process_mutex_);
  return charged_;
}

bool ProcessThreads::background() const noexcept {
  const std::scoped_lock lock(budget_.process_mutex_);
  return background_;
}

}  // namespace vecto::core
