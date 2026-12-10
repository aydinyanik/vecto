#pragma once

#include "include/core/SkData.h"
#include "include/core/SkMilestone.h"
#include "include/core/SkString.h"
#include "include/gpu/ganesh/GrContextOptions.h"
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::renderer {

// Persistent Ganesh shader and pipeline cache. Ganesh stores each program's
// compiled backend shaders (SPIR-V on Vulkan, bytecode on D3D12) and the Vulkan
// pipeline cache blob here; a later launch on the same device and driver loads
// them instead of compiling. Without a directory it is an in-memory cache only.
// Every Ganesh context in the process shares it, so load/store are thread-safe.
class GpuShaderCache final : public GrContextOptions::PersistentCache {
 public:
  // New programs are not stored past this size; existing keys still update.
  static constexpr std::size_t maximum_bytes = 64U << 20;

  // Set once by the application before the first Ganesh context is created.
  void set_directory(std::filesystem::path directory) {
    const std::scoped_lock lock(mutex_);
    if (device_.empty()) directory_ = std::move(directory);
  }

  // Blobs are only valid for the device and driver that produced them. The
  // first context binds the cache; a context on another device gets null.
  PersistentCache* for_device(const std::string& device_tag) {
    const std::scoped_lock lock(mutex_);
    if (device_.empty()) {
      device_ = device_tag;
      read_locked();
    }
    return device_ == device_tag ? this : nullptr;
  }

  sk_sp<SkData> load(const SkData& key) override {
    const std::scoped_lock lock(mutex_);
    const auto found = entries_.find(as_string(key));
    if (found == entries_.end()) { ++stats_.misses; return nullptr; }
    ++stats_.hits;
    return found->second;
  }

  void store(const SkData& key, const SkData& data, const SkString& /*description*/) override {
    const std::scoped_lock lock(mutex_);
    auto name = as_string(key);
    const auto found = entries_.find(name);
    const auto replaced = found == entries_.end() ? std::size_t{} : name.size() + found->second->size();
    if (found == entries_.end() && bytes_ + name.size() + data.size() > maximum_bytes) return;
    bytes_ = bytes_ - replaced + name.size() + data.size();
    entries_[std::move(name)] = SkData::MakeWithCopy(data.data(), data.size());
    ++stats_.stores;
    dirty_ = true;
  }

  [[nodiscard]] bool dirty() const {
    const std::scoped_lock lock(mutex_);
    return dirty_ && !file_.empty();
  }

  // Atomically replaces the cache file with the current entries. File I/O runs
  // without blocking load/store, so callers may save off the UI thread.
  bool save() {
    const std::scoped_lock save_lock(save_mutex_);
    std::vector<std::pair<std::string, sk_sp<SkData>>> snapshot;
    std::filesystem::path file;
    {
      const std::scoped_lock lock(mutex_);
      if (!dirty_ || file_.empty()) return true;
      snapshot.assign(entries_.begin(), entries_.end());
      file = file_;
      dirty_ = false;
    }
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    auto temporary = file;
    temporary += ".tmp" + std::to_string(std::random_device{}());
    bool written = false;
    {
      std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
      put(out, magic); put(out, version); put(out, static_cast<std::uint32_t>(snapshot.size()));
      for (const auto& [key, data] : snapshot) {
        put(out, static_cast<std::uint32_t>(key.size()));
        put(out, static_cast<std::uint32_t>(data->size()));
        out.write(key.data(), static_cast<std::streamsize>(key.size()));
        out.write(static_cast<const char*>(data->data()), static_cast<std::streamsize>(data->size()));
      }
      written = static_cast<bool>(out.flush());
    }
    if (written) std::filesystem::rename(temporary, file, error);
    if (!written || error) {
      std::filesystem::remove(temporary, error);
      const std::scoped_lock lock(mutex_);
      dirty_ = true;
      return false;
    }
    return true;
  }

  struct Stats {
    std::uint64_t hits{}, misses{}, stores{}, loaded_entries{};
  };
  [[nodiscard]] Stats stats() const {
    const std::scoped_lock lock(mutex_);
    return stats_;
  }

 private:
  static constexpr std::uint32_t magic = 0x43534756;  // "VGSC"
  static constexpr std::uint32_t version = 1;

  static std::string as_string(const SkData& data) {
    return {static_cast<const char*>(data.data()), data.size()};
  }
  static void put(std::ostream& out, std::uint32_t value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
  }
  static bool get(std::istream& in, std::uint32_t& value) {
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&value), sizeof(value)));
  }

  void read_locked() {
    if (directory_.empty()) return;
    std::string name = "ganesh-" + device_ + "-m" + std::to_string(SK_MILESTONE) + ".bin";
    for (auto& c : name)
      if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '.') c = '_';
    file_ = directory_ / name;
    std::ifstream in(file_, std::ios::binary);
    std::uint32_t header{}, format{}, count{};
    if (!in || !get(in, header) || !get(in, format) || !get(in, count) || header != magic || format != version) return;
    std::unordered_map<std::string, sk_sp<SkData>> entries;
    std::size_t bytes{};
    for (std::uint32_t i = 0; i < count; ++i) {
      std::uint32_t key_size{}, data_size{};
      if (!get(in, key_size) || !get(in, data_size) || bytes + key_size + data_size > maximum_bytes) return;
      std::string key(key_size, '\0');
      auto data = SkData::MakeUninitialized(data_size);
      if (!in.read(key.data(), key_size) ||
          !in.read(static_cast<char*>(data->writable_data()), data_size)) return;
      bytes += key_size + data_size;
      entries[std::move(key)] = std::move(data);
    }
    entries_ = std::move(entries);
    bytes_ = bytes;
    stats_.loaded_entries = entries_.size();
  }

  mutable std::mutex mutex_;
  std::mutex save_mutex_;
  std::filesystem::path directory_, file_;
  std::string device_;
  std::unordered_map<std::string, sk_sp<SkData>> entries_;
  std::size_t bytes_{};
  bool dirty_{};
  Stats stats_;
};

// Process-wide and intentionally never destroyed: worker-thread contexts may
// outlive static destruction order.
inline GpuShaderCache& gpu_shader_cache() {
  static auto* cache = new GpuShaderCache;
  return *cache;
}

inline GrContextOptions ganesh_context_options(const std::string& device_tag) {
  GrContextOptions options;
  options.fPersistentCache = gpu_shader_cache().for_device(device_tag);
  options.fShaderCacheStrategy = GrContextOptions::ShaderCacheStrategy::kBackendBinary;
  return options;
}

}  // namespace vecto::renderer
