#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/swatch.hpp"

#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtWidgets/QToolButton>

#include <functional>
#include <optional>
#include <vector>

namespace vecto::ui::windows {

// SWATCH-001 shared link presentation for every color control. The document
// stores link intent; controls show the swatch's current-frame value and name.
inline constexpr char kSwatchMimeType[] = "application/x-vecto-swatch";
inline constexpr char kSwatchLinkedKeyTip[] = "Animate the swatch or Make Unique";

struct SwatchLinkSummary final {
  enum class State { none, linked, mixed };
  State state{State::none};
  core::Uuid swatch;       // Linked: the common swatch.
  QString name;            // Linked: the swatch name.
  std::size_t uses{};      // Linked: the swatch's live use count.
  std::size_t linked{};    // Targets that are linked (any swatch).
  QString breakdown;       // Mixed: "2 linked to 'Red', 1 local".
};

[[nodiscard]] SwatchLinkSummary summarize_swatch_links(
    const core::Document& document, const std::vector<core::AnimationPropertyAddress>& addresses);
// Displayed value of a color field: a linked field shows its swatch at the current
// frame; otherwise the sampled value (as manual/context key controls read it).
[[nodiscard]] std::optional<core::Color> displayed_color_value(
    const core::EditorServices& editor, const core::AnimationPropertyAddress& address);
[[nodiscard]] QString swatch_display_name(const core::SwatchIntent& swatch);
// Whether a swatch (whole color or any component) has an animation track.
[[nodiscard]] bool swatch_animated(const core::Document& document, const core::Uuid& swatch);
[[nodiscard]] core::AnimationPropertyAddress swatch_color_address(const core::Uuid& swatch);

// Chain badge: shows the link; hover shows the broken chain and "Unlink from
// '<name>'"; clicking makes the controlled targets unique in one undo record.
class SwatchLinkBadge final : public QToolButton {
 public:
  using AddressProvider = std::function<std::vector<core::AnimationPropertyAddress>()>;
  explicit SwatchLinkBadge(QWidget* parent = nullptr);
  void configure(core::EditorServices& editor, AddressProvider addresses,
                 std::function<void()> changed, std::function<void(QString)> failed);
  // Adds Make Unique next to Reset to Default in the field's context menu.
  void attachFieldMenu(QWidget* field);
  // Swatch chips dropped on `field` apply to the controlled targets (Alt copies,
  // Ctrl+Alt links), one undo record per drop.
  void attachFieldDrop(QWidget* field);
  // Links the controlled targets to `swatch`.
  bool linkTo(const core::Uuid& swatch);
  // Ctrl+Alt sampling: links the controlled targets with the `source` color through its
  // Global swatch, or a new one that the source links to as well (one undo record).
  bool linkWithColor(const core::AnimationPropertyAddress& source);
  // Shows `message` through the configured warning path.
  void reportFailure(const QString& message) const;
  // Applies `swatch` to the controlled targets (flyout sampling): link or copy.
  bool apply(const core::Uuid& swatch, core::SwatchApplyMode mode);
  // New Global swatch from the first target's displayed value.
  bool createSwatch();
  // Updates visibility and tooltips; returns the current summary.
  const SwatchLinkSummary& refresh();
  [[nodiscard]] const SwatchLinkSummary& summary() const noexcept { return summary_; }
  [[nodiscard]] bool configured() const noexcept { return editor_ != nullptr; }
  [[nodiscard]] core::EditorServices* editor() const noexcept { return editor_; }
  void makeUnique();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  void update_icon();
  core::EditorServices* editor_{};
  AddressProvider addresses_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  SwatchLinkSummary summary_;
  bool hovered_{};
};

}  // namespace vecto::ui::windows
