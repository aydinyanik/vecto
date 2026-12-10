#pragma once

#include "vecto/core/barcode.hpp"

#include <filesystem>
#include <memory>
#include <mutex>
#include <utility>
#include <string>

struct zint_symbol;

namespace vecto::core {

// True when an encoder diagnostic refers to the bar height (non-compliant or
// out of range), the only case where the height range must be measured.
[[nodiscard]] bool barcode_height_rejected(const std::string& diagnostic);

// Open document sessions and active evaluations own leases. History caches keep
// only converted paths, never a library lease or library-owned allocation.
class BarcodeRuntime final {
 public:
  explicit BarcodeRuntime(const std::filesystem::path& library = {});
  [[nodiscard]] static std::shared_ptr<BarcodeRuntime> acquire();
  ~BarcodeRuntime();
  [[nodiscard]] BarcodeHeightRange height_range(const BarcodeIntent& intent);
  BarcodeRuntime(const BarcodeRuntime&) = delete;
  BarcodeRuntime& operator=(const BarcodeRuntime&) = delete;

  class Symbol final {
   public:
    Symbol(BarcodeRuntime& runtime, const BarcodeIntent& intent, bool vector_output = true);
    ~Symbol();
    Symbol(const Symbol&) = delete;
    Symbol& operator=(const Symbol&) = delete;
    [[nodiscard]] const zint_symbol& get() const noexcept { return *symbol_; }
    [[nodiscard]] const std::string& diagnostic() const noexcept { return diagnostic_; }
    [[nodiscard]] bool failed() const noexcept { return failed_; }

   private:
    BarcodeRuntime& runtime_;
    zint_symbol* symbol_{};
    std::string diagnostic_;
    bool failed_{};
  };

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::mutex height_mutex_;
  std::vector<std::pair<BarcodeIntent, BarcodeHeightRange>> height_cache_;
};

}  // namespace vecto::core
