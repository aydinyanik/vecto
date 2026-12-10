#pragma once
#include "numeric_field.hpp"

#include <optional>

namespace vecto::ui {

// Presentation of one Attributes-panel numeric row. The scrub step defaults to
// the arrow step; modifier scrubs use `fine`/`coarse` (default scrub / 10 and * 10).
struct NumericFieldSpec final {
  QString object_name{};      // left unset when empty
  QString accessible_name{};  // the row label when empty
  double minimum{};
  double maximum{};
  int decimals{2};
  double step{1};
  std::optional<double> fine{};
  std::optional<double> scrub{};
  std::optional<double> coarse{};
  std::optional<bool> keyboard_tracking{};  // left at the editor default when unset
  QString suffix{};                         // left unset when empty
  QString special_value_text{};             // shown at the minimum; left unset when empty
  bool wrapping{};
};

// Shared factory beside NumericField: the caller owns layout, bindings, keys and
// the edit transaction; this only applies the common editor configuration.
NumericField* make_numeric_field(const QString& label, double default_value,
                                        const NumericFieldSpec& spec, QWidget* parent);

}  // namespace vecto::ui
