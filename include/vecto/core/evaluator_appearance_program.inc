using EvaluatedAppearanceProgram = EvaluatedSharedVector<EvaluatedAppearanceEntry>;

struct DrawItem;
// Topmost evaluated base appearance entry painted at `world` (Fill interior or
// Stroke coverage), or null when the item has no resolved appearance hit. `world` is
// a pick point of the item (pick_scene_item: its Corner Pins already undone).
[[nodiscard]] const EvaluatedAppearanceEntry* hit_appearance_entry(
    const DrawItem& item, Point world, double view_tolerance = 0.0) noexcept;
