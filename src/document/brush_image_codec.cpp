#include "vecto/core/brush_image_codec.hpp"
#include "icc_profile_codec.hpp"
#include "vecto/text/brush_assets.h"

#include <algorithm>
#include <atomic>
#include <future>
#include <list>
#include <map>
#include <mutex>
#include <tuple>

namespace vecto::core {
namespace {
// Encoded text kept for reuse; images past the budget are re-encoded on demand.
constexpr std::size_t kEncodedCacheBytes = std::size_t(64) << 20;
using Key = std::tuple<std::uint64_t, std::uint32_t, std::uint32_t>;
struct Cache final {
  std::mutex mutex;
  std::list<Key> order;  // most recent first
  std::map<Key, std::pair<std::shared_ptr<const std::string>, std::list<Key>::iterator>> entries;
  std::size_t bytes{};
  std::atomic<std::size_t> encodes{};
};
Cache& cache() {
  static Cache value;
  return value;
}
Key key(const BrushTextureImage& image) { return {image.pixels.hash(), image.width, image.height}; }
bool encodable(const BrushTextureImage& image) {
  return !image.pixels.empty() && image.width && image.height &&
      image.pixels.size() == std::size_t(image.width) * image.height;
}
std::shared_ptr<const std::string> lookup(const Key& k) {
  auto& c = cache();
  const std::scoped_lock lock(c.mutex);
  const auto found = c.entries.find(k);
  if (found == c.entries.end()) return {};
  c.order.splice(c.order.begin(), c.order, found->second.second);
  return found->second.first;
}
std::shared_ptr<const std::string> encode(const BrushTextureImage& image) {
  std::uint8_t* bytes{};
  std::size_t length{};
  if (!vecto_png_encode_gray8(image.pixels.data(), image.width, image.height, &bytes, &length)) return {};
  std::vector<std::uint8_t> png(bytes, bytes + length);
  vecto_png_free(bytes, length);
  auto& c = cache();
  ++c.encodes;
  auto text = std::make_shared<const std::string>(icc_bytes_base64(png));
  const std::scoped_lock lock(c.mutex);
  const auto k = key(image);
  if (c.entries.contains(k) || text->size() > kEncodedCacheBytes) return text;
  c.order.push_front(k);
  c.entries.emplace(k, std::pair{text, c.order.begin()});
  c.bytes += text->size();
  while (c.bytes > kEncodedCacheBytes && c.order.size() > 1) {
    const auto victim = c.entries.find(c.order.back());
    c.bytes -= victim->second.first->size();
    c.entries.erase(victim);
    c.order.pop_back();
  }
  return text;
}
// Runs `work(i)` for every index, split across cores when there is more than one.
template<class Work> void each_parallel(std::size_t count, Work work) {
  if (count < 2) { for (std::size_t i = 0; i < count; ++i) work(i); return; }
  std::vector<std::future<void>> tasks;
  for (std::size_t i = 1; i < count; ++i) tasks.push_back(std::async(std::launch::async, work, i));
  work(0);
  for (auto& task : tasks) task.get();
}
}  // namespace

std::shared_ptr<const std::string> brush_image_png_base64(const BrushTextureImage& image) {
  if (!encodable(image)) return {};
  if (auto found = lookup(key(image))) return found;
  return encode(image);
}

void prepare_brush_image_png(const std::vector<const BrushTextureImage*>& images) {
  std::vector<const BrushTextureImage*> missing;
  for (const auto* image : images)
    if (image && encodable(*image) && !lookup(key(*image))) missing.push_back(image);
  each_parallel(missing.size(), [&](std::size_t i) { (void)encode(*missing[i]); });
}

bool decode_brush_image_png(std::vector<std::pair<std::string_view, BrushTextureImage*>>& jobs,
                            BrushImageDecodeState& state, std::string& error) {
  // Charge each new encoding once, before anything is allocated for it.
  std::vector<std::pair<std::string_view, BrushTextureImage*>> fresh;
  for (const auto& job : jobs) {
    if (state.decoded.contains(job.first) ||
        std::ranges::any_of(fresh, [&](const auto& other) { return other.first == job.first; })) continue;
    const std::size_t bytes = std::size_t(job.second->width) * job.second->height;
    if (bytes > kDecodedBrushImageBudget - state.bytes) {
      error = "Brush images exceed the " + std::to_string(kDecodedBrushImageBudget >> 20) +
          " MB decoded image limit";
      return false;
    }
    state.bytes += bytes;
    fresh.push_back(job);
  }
  std::atomic<bool> ok{true};
  each_parallel(fresh.size(), [&](std::size_t i) {
    auto& [text, image] = fresh[i];
    const auto png = icc_bytes_from_base64(text);
    std::uint32_t width{}, height{};
    if (!png || !vecto_png_size(png->data(), png->size(), &width, &height) ||
        width != image->width || height != image->height) { ok = false; return; }
    std::vector<std::uint8_t> pixels(std::size_t(width) * height);
    if (!vecto_png_decode_gray8(png->data(), png->size(), pixels.data(), pixels.size())) { ok = false; return; }
    image->pixels = std::move(pixels);
  });
  if (!ok) { error = "Brush image is not a valid grayscale PNG of its stated size"; return false; }
  for (const auto& [text, image] : fresh) state.decoded.emplace(text, image->pixels);
  for (auto& [text, image] : jobs) {
    const auto& pixels = state.decoded.at(text);
    if (pixels.size() != std::size_t(image->width) * image->height) {
      error = "Brush image is not a valid grayscale PNG of its stated size"; return false;
    }
    image->pixels = pixels;
  }
  return true;
}

std::size_t brush_image_png_encode_count() noexcept { return cache().encodes; }

}  // namespace vecto::core
