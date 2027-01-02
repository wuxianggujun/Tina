#pragma once

#include <tina/asset/AssetBundles.hpp>
#include <tina/scene/World.hpp>

#include <functional>
#include <map>
#include <optional>
#include <span>

namespace Tina::Runtime {

enum class SceneLoadMode : Core::u8 { Replace, Additive, Persistent };
enum class SceneLoadPhase : Core::u8 { Loading, Ready, Active, Failed };

struct SceneLoadStatus final {
    SceneLoadPhase phase = SceneLoadPhase::Loading;
    Asset::BundleProgress dependencies{};
    std::optional<Core::ErrorCode> error;
};

// State-owned. A candidate stays invisible until dependencies are leased,
// Populate succeeds and transforms publish. Retire subsystem borrowers before
// commit/unload invalidates a World. World pointers are borrowed until the next
// successful Replace/unload or stack destruction. Populate may inspect current
// worlds, but must not move/destroy this stack or mutate those borrowed worlds.
class SceneStack final {
  public:
    using Populate = std::function<Core::Status(Scene::World&, Asset::AssetSystem&)>;
    [[nodiscard]] static Core::Result<SceneStack> Create(Asset::AssetSystem& assets);
    ~SceneStack() noexcept;
    SceneStack(SceneStack&& other) noexcept;
    SceneStack& operator=(SceneStack&&) = delete;
    [[nodiscard]] Core::Status begin(Core::u64 key, SceneLoadMode mode,
                                     std::span<const Core::AssetId> dependencies, Populate populate, int priority = 0);
    [[nodiscard]] Core::Result<Asset::AssetPumpStats> pump(Core::u32 budget = 0);
    [[nodiscard]] Core::Result<Asset::BundleProgress> progress(Core::u64 key) const;
    [[nodiscard]] Core::Result<SceneLoadStatus> loadStatus(Core::u64 key) const;
    // Failed Populate retains its callback for commit retry. Failed dependencies
    // require unload/trim (and a valid catalog) before begin.
    [[nodiscard]] Core::Status commit(Core::u64 key);
    // Cancels this consumer; shared IO and other consumers remain valid.
    [[nodiscard]] Core::Status unload(Core::u64 key);
    [[nodiscard]] Scene::World* world(Core::u64 key) noexcept;
    [[nodiscard]] Core::Result<Asset::CacheTrimResult> trim(Core::u64 bytes);

  private:
    SceneStack(Asset::AssetSystem& assets, Asset::AssetBundles groups);
    struct Entry final {
        SceneLoadMode mode{};
        bool group = false;
        Populate populate;
        std::optional<Scene::World> world;
        std::optional<Core::ErrorCode> populationError;
    };
    [[nodiscard]] static Asset::AssetSystem* prepareMove(SceneStack& other) noexcept;
    [[nodiscard]] Core::Status check(bool mutating = true) const;
    void erase(std::map<Core::u64, Entry>::iterator it);
    Asset::AssetSystem* m_assets;
    Asset::AssetBundles m_groups;
    std::map<Core::u64, Entry> m_entries;
    bool m_busy = false;
};

} // namespace Tina::Runtime
