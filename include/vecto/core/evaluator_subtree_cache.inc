  // Subtree and root-modifier cache entries; included inside RectangleEvaluator.
  struct SubtreeCacheEntry final {
    AffineTransform parent_matrix;
    std::uint64_t structural_fingerprint{};
    // Shared with the entries of the ancestors and the branches that reference
    // them, so a hit never copies items.
    std::vector<DrawItemRun> runs;
    std::vector<ManipulationProxy> manipulation_proxies;
    // Every node and item in the subtree evaluates the same under a translated
    // parent, so a hit under a translated parent is moved, not re-evaluated.
    bool translatable{};
    // The branch's deterministic warning, repeated on each hit.
    std::optional<EvaluationWarning> warning;
    // Unique per stored result (see RootModifierCacheEntry).
    std::uint64_t generation{};
    EvaluatedOccurrences occurrences{};
    // The node's spatial world when the occurrences place 3D roles. A 2D shift cannot
    // carry a depth or 3D rotation change, so a hit checks it (cached_occurrence_world).
    std::optional<SpatialMatrix> occurrence_world;
  };
  // Root-level modifiers (childless deformers and generators on the artboard) act on every root
  // item. Their output is reused while each root child delivers the same stored branch (by entry
  // generation, unmoved), no root child or modifier changed, and the view inputs agree.
  struct RootModifierCacheEntry final {
    std::string document;
    std::vector<std::pair<Uuid, std::uint64_t>> inputs;
    std::vector<Uuid> modifiers;
    AffineTransform board;
    EvaluationQuality quality{};
    double view_scale{};
    bool outline_consumes_hidden{};
    std::optional<EvaluationWarning> warning_before, warning_after;
    std::vector<DrawItem> output;
  };
  std::unordered_map<Uuid, RootModifierCacheEntry> root_modifier_cache_;
  // Per-copy walks of a Cloner source whose Clone-space layers read only Data Source rows
  // (data-sources.md 9.7), by the copy's final ordinal. They stay valid under the same parent
  // and walk until a node of the source's subtree or a Field it reads changes (or a cache reset).
  struct CloneMemberCacheEntry final {
    AffineTransform parent_matrix;
    std::optional<Uuid> owner_override;
    bool include_hidden{};
    bool paint_visible{};
    struct Member final {
      std::uint64_t ordinal{};
      std::vector<DrawItem> items;
    };
    std::unordered_map<std::uint64_t, Member> members;
  };
  struct CloneMemberRequest final {
    Uuid source;
    AffineTransform parent_matrix;
    const CloneSpaceChain* link{};
    std::optional<Uuid> owner_override;
    bool include_hidden{};
    bool paint_visible{};
  };
  // Parallel root walks share the cache; copies of an evaluator start with their own lock.
  struct CloneMemberLock final {
    std::mutex mutex;
    CloneMemberLock() = default;
    CloneMemberLock(const CloneMemberLock&) {}
    CloneMemberLock& operator=(const CloneMemberLock&) { return *this; }
  };
  std::unordered_map<Uuid, CloneMemberCacheEntry> clone_member_cache_;
  CloneMemberLock clone_member_lock_;
  // The copy's items: reused, or walked and kept when `walk` reports them storable (no new warning).
  [[nodiscard]] std::vector<DrawItem> clone_member_items(const CloneMemberRequest& request,
      const std::function<std::vector<DrawItem>(bool& storable)>& walk);
  // Drops the entries whose source subtree holds a `changed` node or reads a changed Field.
  void prune_clone_members(const Document& document, const std::function<bool(const Uuid&)>& changed,
                           bool any_field_changed);
  std::uint64_t subtree_generation_{};
  // Subtrees evaluated as parallel tasks (parallel_walk.hpp) only read the caches; each task
  // records its cache writes in order, replayed after the join. Null `writes`: write directly.
  friend struct ParallelWalkWrites;
  SubtreeCacheEntry& subtree_entry(const Uuid& node, ParallelWalkWrites* writes);
  void drop_subtree_entry(const Uuid& node, ParallelWalkWrites* writes);
  // Nodes that left the document (deleted, undone) are never visited again; a structural
  // edit drops their entries so the cache stays bounded by the document.
  void drop_removed_subtrees(const Document& document);
 public:
  [[nodiscard]] std::size_t subtree_cache_entries() const noexcept { return subtree_cache_.size(); }
 private:
  [[nodiscard]] std::uint64_t next_subtree_generation() noexcept;
  void replay_parallel_writes(ParallelWalkWrites& writes);
  // Path cache access for both: a hit is marked used (or recorded); a built entry is inserted (or
  // recorded, and the recorded copy returned).
  [[nodiscard]] const CacheEntry* find_path_entry(const ContentFingerprint& key, ParallelWalkWrites* writes);
  const CacheEntry& store_path_entry(const ContentFingerprint& key, std::string owner, ContentFingerprint group,
      std::size_t bytes, CacheEntry entry, std::size_t group_limit, ParallelWalkWrites* writes);
  struct PerspectiveRigCacheEntry final {
    AffineTransform parent_matrix;
    std::uint64_t structural_fingerprint{};
    std::vector<DrawItem> items;
    std::vector<ManipulationProxy> manipulation_proxies;
    std::vector<PerspectivePlaneMapping> planes;
  };
