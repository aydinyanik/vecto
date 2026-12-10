// Included inside the appearance inspector: shared selection and gesture scope.
void preview_gradient_edit(const core::ActionResult& result);

std::vector<core::AnimationPropertyAddress> appearance_compositing_addresses(std::string_view field) const;
void filter_stroke_targets(std::vector<core::AppearanceEntrySelection>& selected,const core::AppearanceProperties& properties);
void stream_selected(const core::AppearanceProperties& properties);
void edit_selected(const core::AppearanceProperties& properties);
