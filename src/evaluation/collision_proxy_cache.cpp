#include "vecto/core/physics_evaluation.hpp"
#include "vecto/geometry/collision_proxy.hpp"
#include <algorithm>
#include <deque>

namespace vecto::core {
struct CollisionProxyCache::Impl {
  struct Entry {
    std::vector<CanonicalPath> regions;
    double units{}, tolerance{};
    CollisionShapeMode mode{};
    geometry::CollisionProxy proxy;
    std::size_t bytes{};
  };
  std::deque<Entry> entries;
  std::uint64_t builds{};
  std::size_t bytes{};
};
CollisionProxyCache::CollisionProxyCache() : impl_(std::make_unique<Impl>()) {}
CollisionProxyCache::~CollisionProxyCache() = default;
std::uint64_t CollisionProxyCache::builds() const noexcept { return impl_->builds; }
std::size_t CollisionProxyCache::retained_bytes() const noexcept {return impl_->bytes;}
bool CollisionProxyCache::build(CollisionBody& body,const std::vector<CanonicalPath>& regions,
    double units,std::string& diagnostic,std::stop_token stop) {
  if(stop.stop_requested()) {diagnostic="Collision construction cancelled";return false;}
  const auto found=std::ranges::find_if(impl_->entries,[&](const auto& entry){
    return entry.units==units && entry.tolerance==body.intent.collision_tolerance &&
        entry.mode==body.intent.collision_shape && entry.regions==regions;
  });
  if(found!=impl_->entries.end()) {
    body.pieces=found->proxy.pieces;diagnostic=found->proxy.diagnostic;
    auto entry=std::move(*found);impl_->entries.erase(found);impl_->entries.push_back(std::move(entry));
    return diagnostic.empty();
  }
  auto proxy=geometry::build_collision_proxy(regions,body.intent.collision_tolerance,units,body.intent.collision_shape,stop);
  if(proxy.cancelled) {diagnostic="Collision construction cancelled";return false;}
  ++impl_->builds;body.pieces=proxy.pieces;diagnostic=proxy.diagnostic;
  std::size_t bytes=sizeof(Impl::Entry)+regions.size()*sizeof(CanonicalPath)+proxy.diagnostic.size();
  for(const auto& path:regions) bytes+=path.elements.size()*sizeof(PathElement)+
      path.cubic_sources.size()*sizeof(CubicSourceSpan);
  for(const auto& piece:proxy.pieces) bytes+=sizeof(piece)+piece.size()*sizeof(Point);
  constexpr std::size_t budget=16*1024*1024;
  while(!impl_->entries.empty() && (impl_->bytes+bytes>budget || impl_->entries.size()>=512)) {
    impl_->bytes-=impl_->entries.front().bytes;impl_->entries.pop_front();
  }
  if(bytes<=budget) {
    impl_->entries.push_back({regions,units,body.intent.collision_tolerance,body.intent.collision_shape,std::move(proxy),bytes});
    impl_->bytes+=bytes;
  }
  return diagnostic.empty();
}
} // namespace vecto::core
