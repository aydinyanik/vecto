#pragma once
#include <QtGui/QImage>
#include <functional>
#include <list>
#include <unordered_map>

namespace vecto::ui::windows {
// One bounded raster budget per canvas. Offscreen/old scales are evicted first.
class NodeGraphCardCache final {
 public:
  QImage* acquire(const void* key, QSize size, std::function<void()> invalidated);
  void erase(const void* key);
 private:
  struct Entry { QImage image; std::list<const void*>::iterator recent; std::function<void()> invalidated; };
  std::list<const void*> recent_;
  std::unordered_map<const void*, Entry> entries_;
  std::size_t bytes_{};
};
}
