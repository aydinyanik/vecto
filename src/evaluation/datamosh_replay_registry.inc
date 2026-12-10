// Included in the evaluator namespace by datamosh_evaluator.inc.
struct DatamoshCursor final {
  Document document;
  std::shared_ptr<RectangleEvaluator> evaluator;
};
// One replay cursor per replay key, shared by every stream and draw. Draws on any
// thread serialize on the mutex; the last clean source frame serves sibling streams.
struct DatamoshReplay final {
  std::mutex mutex;
  std::shared_ptr<DatamoshCursor> cursor;
  std::optional<double> time;
  Uuid board;
};
using DatamoshVideoBinding = std::pair<Uuid, std::shared_ptr<VideoFrameSource>>;
// Everything a replay cursor evaluates from. Equal keys replay identical pixels.
// Quality tier and canvas zoom are deliberately absent: see kDatamoshSimulationScale.
struct DatamoshReplayKey final {
  std::shared_ptr<const std::string> snapshot;
  std::size_t hash{};
  std::uint64_t fonts{};
  std::unordered_map<std::string, std::shared_ptr<const ImagePixels>> images;
  std::unordered_map<std::string, std::shared_ptr<const SoundAudioData>> audio;
  std::vector<DatamoshVideoBinding> videos;
  std::vector<EffectSelection> comparing;
  [[nodiscard]] bool same_inputs(const DatamoshReplayKey& other) const {
    return fonts==other.fonts && images==other.images &&
        audio==other.audio && videos==other.videos && comparing==other.comparing;
  }
  [[nodiscard]] bool same(const DatamoshReplayKey& other) const {
    return hash==other.hash && same_inputs(other) &&
        (snapshot==other.snapshot || *snapshot==*other.snapshot);
  }
};

namespace {
std::size_t datamosh_stream_hash(const DatamoshReplayKey* key, const Uuid& effect, const Uuid& tag,
    bool layer, const DrawItem& identity) {
  std::size_t hash=std::hash<const void*>{}(key);
  const auto mix=[&](std::size_t value) {hash^=value+0x9e3779b97f4a7c15ULL+(hash<<6)+(hash>>2);};
  mix(std::hash<std::string>{}(effect.text())); mix(std::hash<std::string>{}(tag.text())); mix(layer);
  mix(std::hash<std::string>{}(identity.owner.text())); mix(identity.instance_index); mix(identity.member_index);
  return hash;
}

// Process-wide, so the live canvas, every playback-cache lane/chunk and exports
// evaluating the same intent publish the SAME recipe per stream. The renderer keys
// GPU checkpoints by recipe: per-evaluator recipes made every cache chunk and every
// cached/live switch replay from playback start. Recipes and keys are held weakly;
// a cursor is released with the last recipe of its key and at most two stay open.
class DatamoshReplayRegistry final {
 public:
  static DatamoshReplayRegistry& instance() {
    // Leaked: cursors own evaluators/decoders that must not outlive process statics.
    static auto* registry=new DatamoshReplayRegistry;
    return *registry;
  }
  std::shared_ptr<const DatamoshReplayKey> intern(DatamoshReplayKey candidate) {
    // The candidate and held keys outlive the lock, including allocation failures.
    auto* raw = new DatamoshReplayKey(std::move(candidate));
    std::shared_ptr<const DatamoshReplayKey> created(raw, [](const DatamoshReplayKey* value) {
      instance().release(value);
      delete value;
    });
    std::vector<std::shared_ptr<const DatamoshReplayKey>> held;
    std::lock_guard lock(mutex_);
    std::erase_if(keys_, [](const auto& key) { return key.expired(); });
    // Reserve before locking any weak key: growing held must not destroy a
    // just-acquired last strong reference while mutex_ is held.
    held.reserve(keys_.size());
    for (const auto& weak : keys_) {
      auto& key = held.emplace_back(weak.lock());
      if (key && key->same(*created)) return key;
    }
    keys_.push_back(created);
    return created;
  }
  // Returns the published recipe of this stream, creating it with make() under
  // the lock so concurrent cache lanes cannot publish rival recipes.
  template <class Make>
  std::shared_ptr<const EvaluatedDatamoshSource> acquire(std::size_t hash, const DatamoshReplayKey* key,
      const Uuid& effect, const Uuid& tag, bool layer, const DrawItem& identity, Make&& make) {
    std::lock_guard lock(mutex_);
    if (++acquisitions_%256==0) std::erase_if(recipes_,[](auto& bucket) {
      std::erase_if(bucket.second,[](const auto& entry) {return entry.recipe.expired();});
      return bucket.second.empty();
    });
    auto& bucket=recipes_[hash];
    std::erase_if(bucket,[](const auto& entry) {return entry.recipe.expired();});
    for (const auto& entry:bucket)
      if (entry.key==key && entry.effect==effect && entry.tag==tag && entry.layer==layer &&
          matching_echo_item(entry.identity,identity))
        if (auto recipe=entry.recipe.lock()) return recipe;
    std::shared_ptr<const EvaluatedDatamoshSource> recipe=make();
    bucket.push_back({key,effect,tag,layer,identity,recipe});
    return recipe;
  }
  std::shared_ptr<DatamoshReplay> replay(const DatamoshReplayKey* key) {
    std::shared_ptr<DatamoshReplay> evicted; // destroyed after unlocking
    std::lock_guard lock(mutex_);
    const auto found=std::ranges::find(replays_,key,&Open::key);
    auto result=found!=replays_.end() ? found->replay : std::make_shared<DatamoshReplay>();
    if (found!=replays_.end()) replays_.erase(found);
    replays_.push_back({key,result});
    if (replays_.size()>2) {evicted=std::move(replays_.front().replay); replays_.erase(replays_.begin());}
    return result;
  }
 private:
  struct Recipe {
    const DatamoshReplayKey* key{};
    Uuid effect, tag;
    bool layer{};
    DrawItem identity;
    std::weak_ptr<const EvaluatedDatamoshSource> recipe;
  };
  struct Open {
    const DatamoshReplayKey* key{};
    std::shared_ptr<DatamoshReplay> replay;
  };
  void release(const DatamoshReplayKey* key) {
    std::shared_ptr<DatamoshReplay> released; // destroyed after unlocking
    std::lock_guard lock(mutex_);
    const auto found=std::ranges::find(replays_,key,&Open::key);
    if (found!=replays_.end()) {released=std::move(found->replay); replays_.erase(found);}
  }
  std::mutex mutex_;
  std::vector<std::weak_ptr<const DatamoshReplayKey>> keys_;
  std::unordered_map<std::size_t, std::vector<Recipe>> recipes_;
  std::vector<Open> replays_;
  std::uint64_t acquisitions_{};
};
}
