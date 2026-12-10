#include "motion_path_evidence_platform.hpp"

namespace vecto::ui::windows {

double motion_path_private_bytes() {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX counters{};
  counters.cb = sizeof(counters);
  return K32GetProcessMemoryInfo(GetCurrentProcess(),
      reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))
      ? static_cast<double>(counters.PrivateUsage) : -1.0;
#else
  // Private resident pages, not Windows private commit. Report the distinction.
  QFile file(QStringLiteral("/proc/self/smaps_rollup"));
  if (!file.open(QIODevice::ReadOnly)) return -1.0;
  double kib = 0.0;
  for (const auto& line : file.readAll().split('\n')) {
    if (!line.startsWith("Private_Clean:") && !line.startsWith("Private_Dirty:") &&
        !line.startsWith("Private_Hugetlb:")) continue;
    bool ok = false;
    const auto value = line.mid(line.indexOf(':') + 1).simplified().split(' ').front().toDouble(&ok);
    if (!ok) return -1.0;
    kib += value;
  }
  return kib * 1024.0;
#endif
}

}  // namespace vecto::ui::windows

#ifndef _WIN32
namespace vecto::ui::windows {

QImage externally_composed_native_widget(QWidget& widget) {
  return widget.screen()->grabWindow(widget.winId()).toImage();
}

}  // namespace vecto::ui::windows
#endif

namespace vecto::ui::windows {

QJsonObject motion_path_process_resources() {
  QJsonObject result;
#ifdef _WIN32
  DWORD handles{};
  result.insert("process_handles", GetProcessHandleCount(GetCurrentProcess(), &handles)
      ? static_cast<double>(handles) : -1.0);
#elif defined(Q_OS_LINUX)
  const QDir descriptors(QStringLiteral("/proc/self/fd"));
  result.insert("open_file_descriptors", descriptors.exists()
      ? descriptors.entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot).size() : -1);
#endif
#ifdef __GLIBC__
  // Aggregate allocator state, not an allocation-event counter. Sample outside
  // interaction timings; mapped blocks and arena in-use bytes are separate.
  const auto heap = mallinfo2();
  result.insert("heap_arena_bytes", static_cast<double>(heap.arena));
  result.insert("heap_in_use_bytes", static_cast<double>(heap.uordblks));
  result.insert("heap_free_bytes", static_cast<double>(heap.fordblks));
  result.insert("heap_mapped_bytes", static_cast<double>(heap.hblkhd));
#endif
  return result;
}

QJsonObject motion_path_platform_metadata(const QWidget& widget) {
  return {{"os", QSysInfo::prettyProductName()}, {"architecture", QSysInfo::currentCpuArchitecture()},
      {"qt", QString::fromLatin1(qVersion())}, {"logical_cpus", QThread::idealThreadCount()},
      {"window_width", widget.width()}, {"window_height", widget.height()},
      {"window_active", widget.isActiveWindow()},
      {"window_exposed", widget.windowHandle() && widget.windowHandle()->isExposed()},
      {"device_pixel_ratio", widget.devicePixelRatioF()},
      {"screen_refresh_hz", widget.screen()->refreshRate()},
#ifdef _WIN32
      {"presenter", "Ganesh/Vulkan/Win32"}, {"private_bytes_kind", "Windows private commit"}
#else
      {"presenter", "Ganesh/Vulkan/X11 FIFO"}, {"private_bytes_kind", "Linux private resident pages"}
#endif
  };
}

}  // namespace vecto::ui::windows
