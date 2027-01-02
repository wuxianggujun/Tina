#pragma once

#include <tina/asset/AssetSystem.hpp>

#include <map>

namespace Tina::Asset {

enum class RenderUploadPhase : Core::u8 { Pending, Uploaded, Failed };
struct RenderUploadStatus final {
    RenderUploadPhase phase = RenderUploadPhase::Pending;
    std::optional<Core::ErrorCode> error;
};
struct RenderUploadBudget final {
    Core::usize uploads = 8;
    // Cooked file bytes charged per successful backend creation, not VRAM or a
    // fence. Zero disables a limit. One oversized item can run alone.
    Core::u64 cookedBytes = 16ULL * 1024ULL * 1024ULL;
};
struct RenderUploadPumpStats final {
    Core::usize uploaded = 0;
    Core::usize failed = 0;
    Core::usize pending = 0;
    Core::u64 cookedBytes = 0;
    Core::usize oversized = 0;
};

// Owner-thread queue using the actual IRenderDevice upload API. Borrows the
// AssetSystem/device until shutdown/destruction. Does not drive CPU IO. Uploaded
// means backend creation accepted, not GPU completion. Payload Lease + GPU owner
// remain here until published to a registry or accepted by retirement. A failed
// registry publication/retirement keeps both owners intact for retry.
class RenderUploadQueue final {
  public:
    [[nodiscard]] static Core::Result<RenderUploadQueue> Create(AssetSystem& assets, Render::IRenderDevice& device);
    ~RenderUploadQueue() noexcept;
    RenderUploadQueue(RenderUploadQueue&& other) noexcept;
    RenderUploadQueue& operator=(RenderUploadQueue&&) = delete;
    // Texture2D, StaticMesh, SkinnedMesh and Shader only. key is game-defined and
    // unique among live entries. priority is descending, ties use insertion order.
    [[nodiscard]] Core::Status queue(Core::u64 key, AssetHandle asset, int priority = 0);
    [[nodiscard]] Core::Status reprioritize(Core::u64 key, int priority);
    [[nodiscard]] Core::Result<RenderUploadPumpStats> pump(RenderUploadBudget budget = {});
    [[nodiscard]] Core::Result<RenderUploadStatus> status(Core::u64 key) const;
    [[nodiscard]] Core::Status retry(Core::u64 key);
    [[nodiscard]] Core::Result<Core::u32> publishSpriteTexture(Core::u64 key, Sprite2DBindingRegistry& registry);
    [[nodiscard]] Core::Status publishMaterialTexture(Core::u64 key, Mesh3DBindingRegistry& registry);
    [[nodiscard]] Core::Result<Core::u32> publishMesh(Core::u64 key, Mesh3DBindingRegistry& registry);
    [[nodiscard]] Core::Result<Core::u32> publishShader(Core::u64 key, ShaderBindingRegistry& registry);
    // Publication removes the queue entry on success. The registry becomes sole
    // GPU owner. release only cancels an unpublished entry, never a registry.
    [[nodiscard]] Core::Status release(Core::u64 key);
    // Closes acceptance and retires unpublished uploads. Failure preserves the
    // remaining entries; retry on the same owner thread. Destructor requires success.
    [[nodiscard]] Core::Status shutdown();

  private:
    struct Entry final {
        AssetHandle asset{};
        AssetFormat::AssetKind kind = AssetFormat::AssetKind::Invalid;
        int priority = 0;
        Core::u64 order = 0;
        RenderUploadPhase phase = RenderUploadPhase::Pending;
        std::optional<Core::ErrorCode> error;
        AssetLease lease;
        Render::GpuTextureId texture{};
        Render::GpuMeshId mesh{};
        Render::GpuShaderId shader{};
    };
    RenderUploadQueue(AssetSystem& assets, AssetSystemBorrow borrow, Render::IRenderDevice& device);
    [[nodiscard]] static AssetSystem* prepareMove(RenderUploadQueue& other) noexcept;
    [[nodiscard]] Core::Status check(bool mutating = true) const;
    [[nodiscard]] Core::Result<Entry*> ready(Core::u64 key, AssetFormat::AssetKind kind);
    [[nodiscard]] Core::Status retire(Entry& entry);
    AssetSystemBorrow m_borrow;
    AssetSystem* m_assets;
    Render::IRenderDevice* m_device;
    std::map<Core::u64, Entry> m_entries;
    Core::u64 m_clock = 0;
    bool m_busy = false;
    bool m_stopping = false;
};

} // namespace Tina::Asset
