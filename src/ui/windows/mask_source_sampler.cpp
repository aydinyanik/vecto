#include "mask_source_sampler.hpp"
#include "canvas_image_region.hpp"
#include "fx_source_picker.hpp"
#include "image_link_job.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/cryptomatte.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QTimer>
#include <algorithm>
#include <cctype>
#include <map>
#include <memory>

namespace vecto::ui::windows {
namespace {

// What hovering or clicking an image means for a new Mask: a Cryptomatte layer image (or
// any pass of a render whose file also holds one) assigns that layer with the object under
// the pointer picked; other artwork assigns itself as before.
struct CryptomatteTarget {
  core::Uuid layer;
  std::vector<std::string> mattes;
};

class CryptomatteSampling final {
 public:
  explicit CryptomatteSampling(core::EditorServices& editor) : editor_(editor) {}

  std::optional<CryptomatteTarget> at(QWidget* scope, QPoint global, const std::optional<core::Uuid>& hovered) {
    const auto region = canvas_image_at(scope, global, 1);
    if (!region || !region->pixels || !region->owner || !hovered) return std::nullopt;
    // The hovered reference is the image or the group the canvas selects for it.
    const auto& document = editor_.session.document();
    bool inside = false;
    for (std::optional<core::Uuid> node = region->owner; node && !inside; node = document.parent_of(*node))
      inside = *node == *hovered;
    if (!inside) return std::nullopt;
    if (const auto* layer = core::cryptomatte_image(*region->pixels))
      return CryptomatteTarget{*region->owner, pick(*layer->data(), region->x, region->y)};
    const auto layer = sibling_layer(*region->owner);
    if (!layer) return std::nullopt;
    CryptomatteTarget target{*layer, {}};
    // The layer of a hidden pass decodes once a Mask reads it: the previewing Mask's published
    // matte scene then carries its ranks, on the same pixel grid as the render's other passes.
    const auto& selection = editor_.session.selection();
    if (selection.primary)
      if (const auto published = editor_.masks.cryptomatte_layer(editor_.frame.scene(), *selection.primary);
          published && published->data->width == region->pixels->width &&
          published->data->height == region->pixels->height)
        target.mattes = pick(*published->data, region->x, region->y);
    return target;
  }

 private:
  static std::vector<std::string> pick(const core::CryptomatteData& data, int x, int y) {
    const auto id = data.pick(std::uint32_t(std::max(0, x)), std::uint32_t(std::max(0, y)));
    return id ? std::vector<std::string>{data.name_of(*id)} : std::vector<std::string>{};
  }

  // An image of the same file whose pass is a Cryptomatte layer, preferring an object layer.
  std::optional<core::Uuid> sibling_layer(const core::Uuid& image_id) {
    const auto& document = editor_.session.document();
    const auto* image = document.raster.find_image(image_id);
    if (!image || image->pass.empty() || image->locator.empty()) return std::nullopt;
    auto found = layers_.find(image->locator);
    if (found == layers_.end()) {
      std::vector<std::string> names;
      for (const auto& pass : document_image_passes(document, *image))
        if (pass.kind == "cryptomatte") names.push_back(pass.name);
      found = layers_.emplace(image->locator, std::move(names)).first;
    }
    std::optional<core::Uuid> best;
    int best_rank = -1;
    for (const auto& candidate : document.raster.images()) {
      if (candidate.locator != image->locator ||
          std::ranges::find(found->second, candidate.pass) == found->second.end())
        continue;
      std::string lower = candidate.pass;
      std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
      const int rank = lower.find("object") != std::string::npos ? 2 : lower.find("mesh") != std::string::npos ? 1 : 0;
      if (rank > best_rank) { best = candidate.id; best_rank = rank; }
    }
    return best;
  }

  core::EditorServices& editor_;
  std::map<std::string, std::vector<std::string>> layers_;  // Cryptomatte pass names by file.
};

}  // namespace

void start_mask_source_sampler(core::EditorServices& editor, QWidget* parent,
                               std::function<void()> changed, std::function<void(QString)> failed) {
  struct State {
    bool previewing{}, invert{};
    std::optional<core::Uuid> hovered;
    std::optional<CryptomatteTarget> cryptomatte;
    QPointer<ObjectReferencePicker> picker;
    std::unique_ptr<CryptomatteSampling> sampling;
  };
  auto state = std::make_shared<State>();
  state->sampling = std::make_unique<CryptomatteSampling>(editor);
  const auto cancel = [&editor, state] {
    if (state->previewing) { (void)editor.session.cancel_transaction(); state->previewing = false; }
  };
  const auto same = [](const std::optional<CryptomatteTarget>& a, const std::optional<CryptomatteTarget>& b) {
    return a.has_value() == b.has_value() && (!a || (a->layer == b->layer && a->mattes == b->mattes));
  };
  // The picker outlives the inspector that started it: sample through the window.
  QPointer<QWidget> scope = parent->window();
  auto* picker = make_fx_source_picker(editor, parent->window(), "AddMaskSourceSampler", "Mask Source",
      &core::EffectProperties::mask_source,
      [&editor, state, cancel, changed, failed, scope](const core::EffectProperties& patch) {
        cancel();
        auto source = patch.mask_source.value_or(std::nullopt);
        const auto cryptomatte = scope ? state->sampling->at(scope, TabletInput::cursor_position(), source) : std::nullopt;
        std::optional<std::vector<std::string>> mattes;
        if (cryptomatte) { source = cryptomatte->layer; mattes = cryptomatte->mattes; }
        const auto result = editor.masks.set_source(source, cryptomatte ? std::nullopt : patch.branch_source, false,
            state->picker && state->picker->samplingModifiers().testFlag(Qt::ControlModifier), std::move(mattes));
        if (!result.ok) failed(QString::fromStdString(result.message));
        changed();
      }, true, [&editor, state, cancel, changed, same, scope](const core::EffectProperties& patch) {
        auto source = patch.mask_source.value_or(std::nullopt);
        const bool invert = state->picker && state->picker->samplingModifiers().testFlag(Qt::ControlModifier);
        auto cryptomatte = source && scope ? state->sampling->at(scope, TabletInput::cursor_position(), source) : std::nullopt;
        if (source == state->hovered && invert == state->invert && same(cryptomatte, state->cryptomatte)) return;
        cancel();
        state->hovered = source; state->invert = invert; state->cryptomatte = cryptomatte;
        std::optional<std::vector<std::string>> mattes;
        if (cryptomatte) { source = cryptomatte->layer; mattes = cryptomatte->mattes; }
        if (source)
          state->previewing = editor.masks.set_source(source, cryptomatte ? std::nullopt : patch.branch_source, true,
                                                      invert, std::move(mattes)).ok;
        changed();
      });
  state->picker = picker;
  picker->hide();
  picker->setPickingChanged([picker, cancel, changed](bool enabled) {
    if (enabled) return;
    cancel(); changed(); picker->deleteLater();
  });
  QTimer::singleShot(0, picker, [picker] { picker->arm(); });
}
} // namespace vecto::ui::windows
