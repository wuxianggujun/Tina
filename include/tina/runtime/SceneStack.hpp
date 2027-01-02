#pragma once

#include <tina/asset/AssetBundles.hpp>
#include <tina/asset/AssetErrors.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/scene/World.hpp>
#include <functional>
#include <map>
#include <new>
#include <optional>
#include <span>
#include <utility>

namespace Tina::Runtime {

enum class SceneLoadMode : Core::u8 { Replace, Additive, Persistent };

// State-owned. A candidate remains invisible until its dependencies are leased,
// Populate returns success and the hierarchy publishes. Keep subsystem borrowers
// outside Populate and retire them before commit/unload invalidates a world.
class SceneStack final {
  public:
    using Populate = std::function<Core::Status(Scene::World&, Asset::AssetSystem&)>;
    [[nodiscard]] static Core::Result<SceneStack> Create(Asset::AssetSystem& assets)
    {
        auto groups = Asset::AssetBundles::Create(assets);
        if (!groups) return Core::failure(std::move(groups.error()));
        return SceneStack{assets, std::move(*groups)};
    }
    SceneStack(SceneStack&&) noexcept = default;
    SceneStack& operator=(SceneStack&&) = delete;
    [[nodiscard]] Core::Status begin(Core::u64 key, SceneLoadMode mode, std::span<const Core::AssetId> dependencies,
                                     Populate populate, int priority = 0)
    try {
        if (auto status = check(); !status) return status;
        if (!key || !populate || mode > SceneLoadMode::Persistent) return Core::failure(Core::CoreErrorCode::InvalidArgument);
        if (m_entries.contains(key)) return Core::failure(Core::CoreErrorCode::AlreadyExists);
        const auto it = m_entries.try_emplace(key).first;
        auto rollback = Core::makeScopeExit([&]() noexcept { m_entries.erase(it); });
        if (!dependencies.empty()) {
            if (auto status = m_groups.queue(key, dependencies, priority); !status) return status;
            it->second.group = true;
        }
        it->second.mode = mode;
        it->second.populate = std::move(populate);
        rollback.release();
        return Core::success();
    } catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }

    [[nodiscard]] Core::Result<Asset::AssetPumpStats> pump(Core::u32 budget = 0)
    {
        if (auto status = check(); !status) return Core::failure(std::move(status.error()));
        return m_groups.pump(budget);
    }
    [[nodiscard]] Core::Result<Asset::BundleProgress> progress(Core::u64 key) const
    {
        if (!m_assets->store().onOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
        auto it = m_entries.find(key);
        if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
        if (it->second.group) return m_groups.progress(key);
        return Asset::BundleProgress{};
    }
    [[nodiscard]] Core::Status commit(Core::u64 key)
    try {
        if (auto status = check(); !status) return status;
        auto ready = progress(key);
        if (!ready) return Core::failure(std::move(ready.error()));
        if (!ready->complete()) return Core::failure(Asset::AssetErrorCode::AssetNotReady);
        auto& entry = m_entries.at(key);
        if (entry.world) return Core::failure(Core::CoreErrorCode::AlreadyExists);
        m_busy = true;
        auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
        auto candidate = Scene::World::Create({.initialEntityReserve = 0});
        if (!candidate) return Core::failure(std::move(candidate.error()));
        if (auto status = entry.populate(*candidate, *m_assets); !status) return status;
        if (auto status = candidate->updateWorldTransforms(); !status) return status;
        entry.world.emplace(std::move(*candidate));
        entry.populate = {};
        if (entry.mode == SceneLoadMode::Replace) {
            for (auto it = m_entries.begin(); it != m_entries.end();) {
                auto current = it++;
                if (current->first != key && current->second.mode != SceneLoadMode::Persistent)
                    erase(current);
            }
        }
        return Core::success();
    } catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
      catch (...) { return Core::failure(Scene::SceneErrorCode::ConstructionFailed); }

    // Removing an uncommitted load cancels this consumer only. Shared IO continues.
    [[nodiscard]] Core::Status unload(Core::u64 key)
    {
        if (auto status = check(); !status) return status;
        const auto it = m_entries.find(key);
        if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
        erase(it);
        return Core::success();
    }
    [[nodiscard]] Scene::World* world(Core::u64 key) noexcept
    {
        if (!m_assets->store().onOwnerThread()) return nullptr;
        const auto it = m_entries.find(key);
        return it != m_entries.end() && it->second.world ? &*it->second.world : nullptr;
    }
    [[nodiscard]] Core::Result<Asset::CacheTrimResult> trim(Core::u64 bytes) { return m_groups.trim(bytes); }
  private:
    SceneStack(Asset::AssetSystem& assets, Asset::AssetBundles groups) : m_assets(&assets), m_groups(std::move(groups)) {}
    struct Entry final {
        SceneLoadMode mode{};
        bool group = false;
        Populate populate;
        std::optional<Scene::World> world;
    };
    [[nodiscard]] Core::Status check() const
    {
        if (!m_assets->store().onOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
        if (m_busy) return Core::failure(Core::CoreErrorCode::AlreadyExists, "Scene commit in progress");
        return Core::success();
    }
    void erase(std::map<Core::u64, Entry>::iterator it)
    {
        const auto key = it->first;
        const bool group = it->second.group;
        m_entries.erase(it);
        if (group) (void)m_groups.release(key);
    }
    Asset::AssetSystem* m_assets;
    Asset::AssetBundles m_groups;
    std::map<Core::u64, Entry> m_entries;
    bool m_busy = false;
};
} // namespace Tina::Runtime
