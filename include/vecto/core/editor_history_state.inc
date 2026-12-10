void restore(const Snapshot& snapshot, bool selection_only = false);
// `changed` (an undo/redo step's history_step_changes) lets the evaluator keep its caches.
void restore(const SnapshotState& snapshot, const Document* document, const std::vector<Uuid>* changed = nullptr);
// Every node an undo (or redo) of `entry` changes, when the displayed document is that step's
// other end and its change log covers the step; otherwise nullopt.
[[nodiscard]] std::optional<std::vector<Uuid>> history_step_changes(const HistoryEntry& entry, bool undo) const;
void push_selection_history(Snapshot before);
void push_history(std::string label, Snapshot before,
                  const std::vector<Uuid>& moved_owners = {});
[[nodiscard]] HistoryEntry make_history_entry(std::string label, Snapshot before);
void record_keyframe_insertions(const HistoryEntry&, const std::vector<Uuid>&);
[[nodiscard]] SnapshotState snapshot_state() const;
[[nodiscard]] Snapshot snapshot(bool selection_only = false) const;
[[nodiscard]] std::shared_ptr<const Document> retained_history_document(const Document&) const;
