#pragma once

#include <tina/asset/AssetSystem.hpp>
#include <map>
#include <optional>
#include <utility>

namespace Tina::Asset {

struct BundleProgress final {
    Core::usize ready = 0;
    Core::usize total = 0;
    Core::u64 readyBytes = 0;
    Core::u64 totalBytes = 0;
    [[nodiscard]] bool complete() const noexcept { return ready == total; }
};

struct CacheTrimResult final {
    Core::u64 beforeBytes = 0;
    Core::u64 afterBytes = 0;
    Core::usize evicted = 0;
    bool overBudget = false;
};

// Owner-thread scheduling over a single catalog. Keys are game-defined, unique
// among live groups. Only generations first requested here are evictable.
class AssetBundles final {
  public:
    [[nodiscard]] static Core::Result<AssetBundles> Create(AssetSystem& assets);
    AssetBundles(AssetBundles&&) noexcept = default;
    AssetBundles& operator=(AssetBundles&&) = delete;
    [[nodiscard]] Core::Status queue(Core::u64 key, std::span<const Core::AssetId> roots, int priority = 0);
    [[nodiscard]] Core::Status reprioritize(Core::u64 key, int priority);
    // Admit up to admissionBudget groups, then advance shared IO exactly once.
    // Failed groups do not block other consumers; progress(key) reports their
    // errors. OOM failures retain the unadmitted group for a later pump.
    [[nodiscard]] Core::Result<AssetPumpStats> pump(Core::u32 ioBudget, Core::usize admissionBudget = 1);
    [[nodiscard]] Core::Result<BundleProgress> progress(Core::u64 key) const;
    [[nodiscard]] Core::Status release(Core::u64 key);
    [[nodiscard]] Core::Result<CacheTrimResult> trim(Core::u64 targetResidentBytes);
    // Full validated TPCK replacement. Never migrate underneath live groups.
    [[nodiscard]] Core::Result<CatalogReloadResult> applyPatch(std::string_view root, CatalogReloadConfig config = {});
  private:
    AssetBundles(AssetSystem& assets, AssetSystemBorrow borrow) : m_borrow(std::move(borrow)), m_assets(&assets) {}
    struct Item final { Core::AssetId id{}; Core::u64 bytes = 0; AssetHandle handle{}; AssetLease lease{}; };
    struct Group final {
        std::vector<Item> items;
        int priority = 0;
        Core::u64 order = 0;
        Core::u64 total = 0;
        bool admitted = false;
        std::optional<Core::Error> admissionFailure;
    };
    struct Cached final { AssetHandle handle{}; Core::u64 lastUse = 0; };
    AssetSystemBorrow m_borrow;
    AssetSystem* m_assets;
    std::map<Core::u64, Group> m_groups;
    std::vector<Cached> m_cache;
    Core::u64 m_clock = 0;
};
} // namespace Tina::Asset
