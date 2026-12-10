#include "barcode_runtime.hpp"
#include "vecto/core/barcode_options.hpp"

#include <zint.h>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace vecto::core {

bool barcode_height_rejected(const std::string& diagnostic) {
  auto lower = diagnostic;
  std::ranges::transform(lower, lower.begin(), [](unsigned char value) {
    return static_cast<char>(std::tolower(value));
  });
  return lower.find("height") != std::string::npos;
}

namespace {

BarcodeHeightRange measure_height(BarcodeRuntime& runtime, BarcodeIntent intent) {
  BarcodeHeightRange result;
  intent.height = 0;
  BarcodeRuntime::Symbol automatic(runtime, intent, false);
  if (automatic.failed() || barcode_height_rejected(automatic.diagnostic())) {
    return result;
  }
  double seed = automatic.get().height;
  if (intent.height_per_row) {
    double fixed = 0;
    int variable_rows = 0;
    for (int row = 0; row < automatic.get().rows; ++row) {
      const double height = automatic.get().row_height[row];
      if (height == 0) {
        ++variable_rows;
      } else {
        fixed += height;
      }
    }
    if (variable_rows) {
      seed = (seed - fixed) / variable_rows;
    }
  }
  seed = std::clamp(seed, result.minimum, result.maximum);
  const auto accepts = [&](double height) {
    intent.height = height;
    BarcodeRuntime::Symbol probe(runtime, intent, false);
    return !probe.failed() && !barcode_height_rejected(probe.diagnostic()) &&
        (intent.height_per_row || probe.get().height <= height + 0.001);
  };
  if (!accepts(seed)) {
    return result;
  }
  // Encode-only probes allocate no vector or raster buffer. They run once per
  // payload/settings combination, never on every height or module-size scrub.
  if (!accepts(result.minimum)) {
    double rejected = result.minimum;
    double accepted = seed;
    for (int step = 0; step < 24; ++step) {
      const double middle = (rejected + accepted) * 0.5;
      if (accepts(middle)) {
        accepted = middle;
      } else {
        rejected = middle;
      }
    }
    result.minimum = std::ceil(accepted * 100.0) / 100.0;
  }
  if (!accepts(result.maximum)) {
    double accepted = seed;
    double rejected = result.maximum;
    for (int step = 0; step < 24; ++step) {
      const double middle = (accepted + rejected) * 0.5;
      if (accepts(middle)) {
        accepted = middle;
      } else {
        rejected = middle;
      }
    }
    result.maximum = std::floor(accepted * 100.0) / 100.0;
  }
  if (result.minimum > result.maximum) {
    return {};
  }
  result.default_height = std::clamp(seed, result.minimum, result.maximum);
  result.resolved = true;
  return result;
}

}  // namespace

BarcodeHeightRange BarcodeRuntime::height_range(const BarcodeIntent& intent) {
  const auto* type = barcode_symbology(intent.symbology);
  if (!type || barcode_fixed_ratio(intent)) {
    return {};
  }
  auto key = barcode_encoder_intent(intent);
  key.height = 0;
  key.module_size = 1;
  key.show_text = false;
  key.small_text = false;
  key.bold_text = false;
  key.text_gap = 1;
  key.background_enabled = false;
  key.background = {};
  const std::lock_guard lock(height_mutex_);
  const auto found = std::ranges::find_if(height_cache_, [&](const auto& entry) {
    return entry.first == key;
  });
  if (found != height_cache_.end()) {
    // Least recently used order: a hit moves to the back.
    std::rotate(found, found + 1, height_cache_.end());
    return height_cache_.back().second;
  }
  const auto range = measure_height(*this, key);
  // This cache belongs to the lazily loaded runtime and disappears on unload.
  // The bound covers a document's distinct barcodes plus recent payload edits;
  // the geometry path only asks for a range when the encoder rejects a height.
  constexpr std::size_t capacity = 64;
  if (height_cache_.size() == capacity) {
    height_cache_.erase(height_cache_.begin());
  }
  height_cache_.emplace_back(std::move(key), range);
  return range;
}

BarcodeHeightRange barcode_height_range(const BarcodeIntent& intent) noexcept {
  try {
    return BarcodeRuntime::acquire()->height_range(intent);
  } catch (...) {
    // The evaluator owns the actionable missing-library/invalid-content diagnostic.
    return {};
  }
}

void fit_barcode_height(BarcodeIntent& intent) noexcept {
  if (intent.height == 0 || barcode_fixed_ratio(intent)) {
    return;
  }
  const auto range = barcode_height_range(intent);
  if (range.resolved) {
    intent.height = std::clamp(intent.height, range.minimum, range.maximum);
  }
}

double barcode_effective_height(const BarcodeIntent& intent) noexcept {
  const auto range = barcode_height_range(intent);
  if (!range.resolved) {
    return intent.height;
  }
  return intent.height == 0 ? range.default_height
      : std::clamp(intent.height, range.minimum, range.maximum);
}

}  // namespace vecto::core
