// Render-settings commits rebase main history lazily: each commit appends its
// edit to session_.render_rebase_log, and a history snapshot replays the edits logged
// after its render_epoch when restored. Only snapshots at the current epoch
// share documents with new history entries, so a document has one epoch.
// At history_limit edits, checkpoint retained snapshots and clear the log.
[[nodiscard]] std::uint64_t render_rebase_epoch() const noexcept {
  return session_.render_rebase_base + session_.render_rebase_log.size();
}
void log_render_rebase(const RenderSettingsEdit&);
// The snapshot document with every later render-settings edit applied;
// `storage` receives the rebased copy when edits are pending.
[[nodiscard]] const Document* rebased_history_document(const HistorySnapshot&,
                                                       std::optional<Document>& storage) const;
