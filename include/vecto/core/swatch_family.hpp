#pragma once
// Swatch family (SWATCH-001..003): swatches and groups, their links to colors and gradients, swatch
// library origins and recent colors.

#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

class Document;
struct AnimationPropertyAddress;
struct DocumentSwatches;
struct GradientStop;
struct SwatchGroupIntent;
struct SwatchIntent;
struct SwatchLibrarySource;
struct ColorValueIntent;
using Color = ColorValueIntent;
enum class SwatchType : std::uint8_t;

// Document's swatch family, reached as `document.swatches`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class SwatchFamily final {
public:
  explicit SwatchFamily(Document& document) noexcept : document_(document) {}
  SwatchFamily(const SwatchFamily&) = delete;
  SwatchFamily& operator=(const SwatchFamily&) = delete;
  // SWATCH-001 document swatch resources. Every mutation validates first and
  // commits in full. Swatch value edits invalidate exactly the linked owners.
  [[nodiscard]] const DocumentSwatches& swatches() const noexcept;
  [[nodiscard]] const SwatchIntent* find_swatch(const Uuid&) const noexcept;
  [[nodiscard]] const SwatchGroupIntent* find_swatch_group(const Uuid&) const noexcept;
  // Assigns a fresh id when empty; returns the id, or empty on rejection.
  [[nodiscard]] Uuid create_swatch(SwatchIntent);
  [[nodiscard]] Uuid create_swatch_group(std::string name);
  [[nodiscard]] bool rename_swatch(const Uuid&, std::string name);
  [[nodiscard]] bool rename_swatch_group(const Uuid&, std::string name);
  // SWATCH-003 library origin (nonvisual metadata).
  [[nodiscard]] bool set_swatch_source(const Uuid&, std::optional<SwatchLibrarySource>);
  [[nodiscard]] bool set_swatch_group_collapsed(const Uuid&, bool collapsed);
  [[nodiscard]] Uuid duplicate_swatch(const Uuid&);
  // Moves into `group` (empty: ungrouped) before the index-th swatch of that group.
  [[nodiscard]] bool move_swatch(const Uuid&, const Uuid& group, std::size_t index);
  [[nodiscard]] bool reorder_swatches(const std::vector<Uuid>& order);
  // Base value edit; links keep their references and record the resolved value.
  [[nodiscard]] bool set_swatch_color(const Uuid&, Color);
  // Leaving Global makes every use local with its resolved value. A finite
  // `frame` resolves animated swatches as displayed there; NaN uses base values.
  [[nodiscard]] bool set_swatch_type(const Uuid&, SwatchType,
                                     double frame = std::numeric_limits<double>::quiet_NaN());
  // Uses become local with their resolved values (at `frame`, as above);
  // swatch tracks are removed.
  [[nodiscard]] bool delete_swatches(const std::vector<Uuid>&,
                                     double frame = std::numeric_limits<double>::quiet_NaN());
  // Members are deleted with the group, or kept ungrouped.
  [[nodiscard]] bool delete_swatch_group(const Uuid&, bool delete_members);
  // Links every linkable target to a global swatch; returns the number linked.
  [[nodiscard]] std::size_t link_swatch(const Uuid& swatch,
                                        const std::vector<AnimationPropertyAddress>& targets);
  // Make Unique: linked targets become local with the value resolved at `frame`
  // (NaN: the swatch base value).
  [[nodiscard]] std::size_t unlink_swatch(const std::vector<AnimationPropertyAddress>& targets,
                                          double frame = std::numeric_limits<double>::quiet_NaN());
  // Relinks every use of `from` to the global swatch `to`.
  [[nodiscard]] std::size_t replace_swatch(const Uuid& from, const Uuid& to);
  // SWATCH-002 gradient swatches. Stop edits keep stop ids; removing an animated
  // stop is refused; removed stops drop their color links.
  [[nodiscard]] bool set_swatch_stops(const Uuid&, std::vector<GradientStop> stops);
  // Links gradient fields (or Fill/Stroke colors mapped by gradient_apply_field;
  // a solid Fill becomes linear) to a global gradient swatch; returns the count.
  [[nodiscard]] std::size_t link_gradient_swatch(const Uuid& swatch,
                                                 const std::vector<AnimationPropertyAddress>& targets);
  // Make Unique: linked gradient fields become local with the stops resolved at
  // `frame` (NaN: the swatch base stops).
  [[nodiscard]] std::size_t unlink_gradient_swatch(const std::vector<AnimationPropertyAddress>& targets,
                                                   double frame = std::numeric_limits<double>::quiet_NaN());
  // Recomputes every gradient link's last resolved stops from swatch base values.
  void refresh_gradient_link_values();
  // Recent colors are nonvisual document metadata: no evaluation revision.
  void note_recent_color(Color);
  void set_recent_colors(std::vector<Color>);
  [[nodiscard]] DocumentSwatches& mutable_swatches();

private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  // Writable element for a resource Document::mutable_find located (detaches the swatch store).
  [[nodiscard]] SwatchIntent* mutable_resource(const SwatchIntent* found);
  [[nodiscard]] SwatchGroupIntent* mutable_resource(const SwatchGroupIntent* found);
  Document& document_;
};

}  // namespace vecto::core
