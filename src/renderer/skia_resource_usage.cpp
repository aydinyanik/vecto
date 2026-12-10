#include "skia_resource_usage.hpp"
#include "include/core/SkTraceMemoryDump.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <cstring>

namespace vecto::renderer {
namespace {
class SizeSum final : public SkTraceMemoryDump {
 public:
  void dumpNumericValue(const char*, const char* valueName, const char*, uint64_t value) override {
    if (std::strcmp(valueName, "size") == 0) bytes += value;
  }
  void setMemoryBacking(const char*, const char*, const char*) override {}
  void setDiscardableMemoryBacking(const char*, const SkDiscardableMemory&) override {}
  LevelOfDetail getRequestedDetails() const override { return kObjectsBreakdowns_LevelOfDetail; }
  bool shouldDumpWrappedObjects() const override { return false; }
  std::size_t bytes{};
};
}  // namespace

std::size_t skia_resource_bytes(const GrDirectContext& context) {
  SizeSum sum;
  context.dumpMemoryStatistics(&sum);
  return sum.bytes;
}
}  // namespace vecto::renderer
