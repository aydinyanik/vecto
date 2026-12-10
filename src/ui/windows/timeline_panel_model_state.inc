// The document revision is a cheap dirty hint, not the track-row schema. Keep a
// single snapshot of the visible model so unrelated authored edits retain rows.
// A row shares an unchanged track with the remembered model, so a model check
// copies only the tracks an edit changed.
struct TrackRowState {
  std::shared_ptr<const core::AnimationTrack> track;
  QString component_label;
  friend bool operator==(const TrackRowState& left, const TrackRowState& right) {
    return left.component_label == right.component_label &&
        (left.track == right.track || *left.track == *right.track);
  }
};
struct OwnerRowState {
  core::Uuid id;
  std::optional<core::Uuid> parent;
  QString label;
  friend bool operator==(const OwnerRowState&, const OwnerRowState&) = default;
};
// SWATCH-001: an animated swatch's track, shown under each in-scope object using
// it (a linked row) or, with no users, under the Swatches row (empty owner).
struct SwatchTrackRowState {
  core::Uuid owner;
  core::AnimationTrack track;
  QString label;
  bool material{};
  friend bool operator==(const SwatchTrackRowState&, const SwatchTrackRowState&) = default;
};
std::vector<SwatchTrackRowState> swatch_track_rows() const;
QTreeWidgetItem* add_swatch_track_item(QTreeWidgetItem& parent, const SwatchTrackRowState& row);
struct TrackModelContent {
  std::vector<TrackRowState> tracks;
  std::vector<OwnerRowState> owners;
  std::vector<SwatchTrackRowState> swatch_rows;
  friend bool operator==(const TrackModelContent&, const TrackModelContent&) = default;
};

TrackModelContent track_model_content() const;

// A changed visible model is returned in `changed_content` for update_key_rows.
bool track_model_changed(bool ignore_tangent_revision = false,
                         std::optional<TrackModelContent>* changed_content = nullptr);

void remember_track_model(std::optional<TrackModelContent> content = std::nullopt);

// Applies a model whose rows are unchanged and only keys differ by refilling the
// changed tracks' key cells. Returns false when rows must be rebuilt.
bool update_key_rows(TrackModelContent content);
