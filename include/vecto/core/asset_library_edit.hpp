#pragma once
#include "vecto/core/action_result.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace vecto::core {
// A prepared, private directory becomes one visible library entry. Undo retains
// its bytes privately; placed documents own independent copies of their resources.
class AssetLibraryEdit final {
 public:
  AssetLibraryEdit(std::filesystem::path prepared, std::filesystem::path published);
  ~AssetLibraryEdit();
  AssetLibraryEdit(const AssetLibraryEdit&) = delete;
  AssetLibraryEdit& operator=(const AssetLibraryEdit&) = delete;
  [[nodiscard]] ActionResult replay(bool publish) const;
 private:
  struct Stamp {
    std::filesystem::path file;
    std::uintmax_t size{};
    std::filesystem::file_time_type time;
    std::string revision;
    friend bool operator==(const Stamp&, const Stamp&) = default;
  };
  static std::vector<Stamp> stamp(const std::filesystem::path&);
  std::filesystem::path prepared_, published_;
  std::vector<Stamp> expected_;
};
}  // namespace vecto::core
