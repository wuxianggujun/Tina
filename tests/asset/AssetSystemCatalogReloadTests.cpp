#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetSystem.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/Mesh3DBindingRegistry.hpp>
#include <tina/asset/ShaderBindingRegistry.hpp>
#include <tina/asset/Sprite2DBindingRegistry.hpp>
#include <tina/asset_format/MaterialPayload.hpp>
#include <tina/asset_format/ShaderPayload.hpp>
#include <tina/asset_format/SpritePayload.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>
#include <tina/render/FramePin.hpp>
#include <tina/render/RenderErrors.hpp>
#include <tina/render/RenderFramePacket.hpp>

#include "support/CatalogPackageTestSupport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <limits>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Tina::Asset {
namespace {

using TestSupport::removePackage;
using TestSupport::toUtf8;
using TestSupport::TrackingMemoryResource;
using TestSupport::writeCookedPackage;
using TestSupport::writeTextureMaterialPackage;

[[nodiscard]] TestSupport::Bytes takeBytes(Core::Result<std::vector<std::byte>> result)
{
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : TestSupport::Bytes{};
}

[[nodiscard]] TestSupport::CookedPackageAsset makeTexturePackageAsset(Core::u8 seed,
                                                                      Core::u8 colorSeed)
{
    const std::array pixels{
        static_cast<std::byte>(colorSeed),
        static_cast<std::byte>(colorSeed + 1U),
        static_cast<std::byte>(colorSeed + 2U),
        std::byte{0xFF},
    };
    return TestSupport::CookedPackageAsset{
        .assetId = TestSupport::assetId(seed),
        .assetKind = AssetFormat::AssetKind::Texture2D,
        .cookedBytes = takeBytes(AssetFormat::writeCookedTexture2DAssetRgba8(
            TestSupport::assetId(seed), 1, 1, pixels)),
    };
}

[[nodiscard]] TestSupport::CookedPackageAsset makeMaterialPackageAsset(
    Core::u8 seed, AssetFormat::MaterialPayloadDesc desc = {})
{
    std::vector<AssetFormat::CookedAssetWriteDependency> dependencies;
    const auto addDependency = [&dependencies](Core::AssetId assetId) {
        if (assetId)
        {
            dependencies.push_back(AssetFormat::CookedAssetWriteDependency{
                .assetId = assetId,
                .expectedKind = AssetFormat::AssetKind::Texture2D,
                .flags = AssetFormat::DependencyFlags::Required,
            });
        }
    };
    addDependency(desc.baseColorTextureId);
    addDependency(desc.metallicRoughnessTextureId);
    addDependency(desc.normalTextureId);
    addDependency(desc.emissiveTextureId);
    return TestSupport::CookedPackageAsset{
        .assetId = TestSupport::assetId(seed),
        .assetKind = AssetFormat::AssetKind::Material,
        .cookedBytes = takeBytes(
            AssetFormat::writeCookedMaterialAsset(TestSupport::assetId(seed), desc)),
        .dependencies = std::move(dependencies),
    };
}

[[nodiscard]] TestSupport::CookedPackageAsset makeSpritePackageAsset(
    Core::u8 seed, Core::AssetId textureId)
{
    std::vector dependencies{
        AssetFormat::CookedAssetWriteDependency{
            .assetId = textureId,
            .expectedKind = AssetFormat::AssetKind::Texture2D,
            .flags = AssetFormat::DependencyFlags::Required,
        },
    };
    return TestSupport::CookedPackageAsset{
        .assetId = TestSupport::assetId(seed),
        .assetKind = AssetFormat::AssetKind::Sprite,
        .cookedBytes = takeBytes(AssetFormat::writeCookedSpriteAsset(
            TestSupport::assetId(seed),
            AssetFormat::SpritePayloadDesc{
                .u0 = 0.0F,
                .v0 = 0.0F,
                .u1 = 1.0F,
                .v1 = 1.0F,
                .pivotX = 0.5F,
                .pivotY = 0.5F,
                .pixelsPerUnit = 16.0F,
                .textureId = textureId,
            })),
        .dependencies = std::move(dependencies),
    };
}

[[nodiscard]] TestSupport::CookedPackageAsset makeMeshPackageAsset(Core::u8 seed,
                                                                   float positionOffset)
{
    std::array<AssetFormat::StaticMeshSubmeshDesc, 1> submeshes{};
    std::array<float, 24U * AssetFormat::StaticMeshWire::FloatsPerVertex> vertices{};
    std::array<Core::u32, 36> indices{};
    const auto desc = AssetFormat::makeCanonicalUnitCubeMeshDesc(submeshes, vertices, indices);
    vertices[0] += positionOffset;
    return TestSupport::CookedPackageAsset{
        .assetId = TestSupport::assetId(seed),
        .assetKind = AssetFormat::AssetKind::StaticMesh,
        .cookedBytes = takeBytes(
            AssetFormat::writeCookedStaticMeshAsset(TestSupport::assetId(seed), desc)),
    };
}

[[nodiscard]] TestSupport::CookedPackageAsset makeShaderPackageAsset(Core::u8 seed, Core::u8 blobSeed)
{
    const std::array bytes{
        static_cast<std::byte>(blobSeed),
        static_cast<std::byte>(blobSeed + 1U),
    };
    const std::array blobs{
        AssetFormat::ShaderBlobDesc{
            .profile = AssetFormat::ShaderBinaryProfile::Glsl330,
            .bytes = bytes,
        },
    };
    return TestSupport::CookedPackageAsset{
        .assetId = TestSupport::assetId(seed),
        .assetKind = AssetFormat::AssetKind::Shader,
        .cookedBytes = takeBytes(AssetFormat::writeCookedShaderAsset(
            TestSupport::assetId(seed),
            AssetFormat::ShaderPayloadDesc{
                .shaderKind = AssetFormat::ShaderKind::Sprite2D,
                .blobs = blobs,
            })),
    };
}

class CatalogReloadRenderDevice final : public Render::IRenderDevice {
  public:
    [[nodiscard]] Core::Result<Render::RenderFrameSubmission> submitFrame(
        const Render::RenderFrame&) override
    {
        return Render::RenderFrameSubmission::SkippedSuspendedSurface();
    }

    [[nodiscard]] Core::Status present() override { return Core::success(); }
    [[nodiscard]] Render::RenderStatistics statistics() const noexcept override { return {}; }
    void shutdown() noexcept override {}

    [[nodiscard]] Core::Result<Render::GpuTextureId> createTexture2D(
        const Render::Texture2DUploadDesc&) override
    {
        ++m_textureUploadAttempts;
        if (m_rejectTextureUploadAttempt == m_textureUploadAttempts)
        {
            m_rejectTextureUploadAttempt = 0;
            return Core::failure(Render::RenderErrorCode::TextureUploadUnsupported,
                                 "catalog reload test rejected Texture2D upload");
        }
        return Render::GpuTextureId{m_nextTextureIndex++, 1U};
    }

    [[nodiscard]] Core::Status validateTexture2D(Render::GpuTextureId texture) const noexcept override
    {
        return texture
                   ? Core::success()
                   : Core::failure(Render::RenderErrorCode::TextureNotFound,
                                   "catalog reload test received an invalid Texture2D owner");
    }

    [[nodiscard]] Core::Status setTexture2DBinding(Core::u32 bindingKey,
                                                   Render::GpuTextureId texture) noexcept override
    {
        ++m_textureBindingAttempts;
        if (m_rejectTextureBindingAttempt == m_textureBindingAttempts)
        {
            m_rejectTextureBindingAttempt = 0;
            return Core::failure(Render::RenderErrorCode::TextureUploadUnsupported,
                                 "catalog reload test rejected Texture2D binding");
        }
        m_lastTextureBindingKey = bindingKey;
        m_lastBoundTexture = texture;
        return Core::success();
    }

    [[nodiscard]] Core::Status retireTexture2D(
        Render::GpuTextureId texture, Render::FramePin& completionPin) noexcept override
    {
        ++m_textureRetirementAttempts;
        if (m_rejectTextureRetirementAttempt == m_textureRetirementAttempts)
        {
            m_rejectTextureRetirementAttempt = 0;
            return Core::failure(Render::RenderErrorCode::GpuRetirementUnsupported,
                                 "catalog reload test rejected Texture2D retirement");
        }
        if (m_retiredTextureCount < m_retiredTextures.size())
        {
            m_retiredTextures[m_retiredTextureCount++] = texture;
        }
        completionPin.release();
        return Core::success();
    }

    [[nodiscard]] Core::Result<Render::GpuMeshId> createStaticMesh(
        const Render::StaticMeshUploadDesc&) override
    {
        return Render::GpuMeshId{m_nextMeshIndex++, 1U};
    }

    [[nodiscard]] Core::Status setMesh3DBinding(Core::u32 bindingKey,
                                                Render::GpuMeshId mesh) noexcept override
    {
        ++m_meshBindingAttempts;
        m_lastMeshBindingKey = bindingKey;
        m_lastBoundMesh = mesh;
        return Core::success();
    }

    [[nodiscard]] Core::Result<Render::GpuShaderId> createShader(
        const Render::GpuShaderUploadDesc&) override
    {
        ++m_shaderUploadAttempts;
        if (m_rejectShaderUploadAttempt == m_shaderUploadAttempts)
        {
            m_rejectShaderUploadAttempt = 0;
            return Core::failure(Render::RenderErrorCode::ShaderUploadUnsupported,
                                 "catalog reload test rejected Shader upload");
        }
        return Render::GpuShaderId{m_nextShaderIndex++, 1U};
    }

    [[nodiscard]] Core::Status validateShader(Render::GpuShaderId shader) const noexcept override
    {
        return shader
                   ? Core::success()
                   : Core::failure(Render::RenderErrorCode::ShaderNotFound,
                                   "catalog reload test received an invalid Shader owner");
    }

    [[nodiscard]] Core::Status setShaderBinding(Core::u32 bindingKey,
                                                Render::GpuShaderId shader) noexcept override
    {
        ++m_shaderBindingAttempts;
        if (m_rejectShaderBindingAttempt == m_shaderBindingAttempts)
        {
            m_rejectShaderBindingAttempt = 0;
            return Core::failure(Render::RenderErrorCode::ShaderUploadUnsupported,
                                 "catalog reload test rejected Shader binding");
        }
        m_lastShaderBindingKey = bindingKey;
        m_lastBoundShader = shader;
        return Core::success();
    }

    [[nodiscard]] Core::Status setShaderUniformBinding(
        Core::u32 bindingKey,
        const Render::GpuShaderUniformBindingDesc& desc) noexcept override
    {
        ++m_shaderUniformBindingAttempts;
        if (m_rejectShaderUniformBindingAttempt == m_shaderUniformBindingAttempts)
        {
            m_rejectShaderUniformBindingAttempt = 0;
            return Core::failure(Render::RenderErrorCode::ShaderUploadUnsupported,
                                 "catalog reload test rejected Shader uniform binding");
        }
        m_lastShaderUniformBindingKey = bindingKey;
        if (desc.values.empty())
        {
            ++m_shaderUniformClearCount;
        }
        return Core::success();
    }

    [[nodiscard]] Core::Status retireShader(
        Render::GpuShaderId shader, Render::FramePin& completionPin) noexcept override
    {
        ++m_shaderRetirementAttempts;
        if (m_rejectShaderRetirementAttempt == m_shaderRetirementAttempts)
        {
            m_rejectShaderRetirementAttempt = 0;
            return Core::failure(Render::RenderErrorCode::GpuRetirementUnsupported,
                                 "catalog reload test rejected Shader retirement");
        }
        if (m_retiredShaderCount < m_retiredShaders.size())
        {
            m_retiredShaders[m_retiredShaderCount++] = shader;
        }
        completionPin.release();
        return Core::success();
    }

    [[nodiscard]] Core::Status retireGpuMesh(
        Render::GpuMeshId mesh, Render::FramePin& completionPin) noexcept override
    {
        if (m_retiredMeshCount < m_retiredMeshes.size())
        {
            m_retiredMeshes[m_retiredMeshCount++] = mesh;
        }
        completionPin.release();
        return Core::success();
    }

    [[nodiscard]] Core::Status setMesh3DMaterialBinding(
        Core::u32 bindingKey,
        const Render::Mesh3DMaterialBindingDesc& binding) noexcept override
    {
        ++m_materialBindingAttempts;
        if (m_rejectMaterialBindingAttempt == m_materialBindingAttempts)
        {
            m_rejectMaterialBindingAttempt = 0;
            return Core::failure(Render::RenderErrorCode::TextureUploadUnsupported,
                                 "catalog reload test rejected Material binding");
        }
        m_lastMaterialBindingKey = bindingKey;
        m_lastMaterialBinding = binding;
        return Core::success();
    }

    [[nodiscard]] Core::Status clearMesh3DMaterialBinding(Core::u32) noexcept override
    {
        ++m_materialClearCount;
        return Core::success();
    }

    void rejectNextTextureUpload() noexcept
    {
        m_rejectTextureUploadAttempt = m_textureUploadAttempts + 1U;
    }

    void rejectTextureBindingOnAttempt(Core::usize attempt) noexcept
    {
        m_rejectTextureBindingAttempt = attempt;
    }

    void rejectNextTextureBinding() noexcept
    {
        rejectTextureBindingOnAttempt(m_textureBindingAttempts + 1U);
    }

    void rejectNextTextureRetirement() noexcept
    {
        m_rejectTextureRetirementAttempt = m_textureRetirementAttempts + 1U;
    }

    void rejectNextMaterialBinding() noexcept
    {
        m_rejectMaterialBindingAttempt = m_materialBindingAttempts + 1U;
    }

    void rejectNextShaderUpload() noexcept
    {
        m_rejectShaderUploadAttempt = m_shaderUploadAttempts + 1U;
    }

    void rejectNextShaderBinding() noexcept
    {
        m_rejectShaderBindingAttempt = m_shaderBindingAttempts + 1U;
    }

    void rejectNextShaderRetirement() noexcept
    {
        m_rejectShaderRetirementAttempt = m_shaderRetirementAttempts + 1U;
    }

    void rejectNextShaderUniformBinding() noexcept
    {
        m_rejectShaderUniformBindingAttempt = m_shaderUniformBindingAttempts + 1U;
    }

    void allowAll() noexcept
    {
        m_rejectTextureUploadAttempt = 0;
        m_rejectTextureBindingAttempt = 0;
        m_rejectTextureRetirementAttempt = 0;
        m_rejectMaterialBindingAttempt = 0;
        m_rejectShaderUploadAttempt = 0;
        m_rejectShaderBindingAttempt = 0;
        m_rejectShaderRetirementAttempt = 0;
        m_rejectShaderUniformBindingAttempt = 0;
    }

    [[nodiscard]] Core::usize textureBindingAttempts() const noexcept
    {
        return m_textureBindingAttempts;
    }
    [[nodiscard]] Core::usize textureRetirementAttempts() const noexcept
    {
        return m_textureRetirementAttempts;
    }
    [[nodiscard]] Core::usize retiredTextureCount() const noexcept
    {
        return m_retiredTextureCount;
    }
    [[nodiscard]] Render::GpuTextureId retiredTexture(Core::usize index) const noexcept
    {
        return m_retiredTextures[index];
    }
    [[nodiscard]] Core::usize retiredMeshCount() const noexcept { return m_retiredMeshCount; }
    [[nodiscard]] Core::usize materialClearCount() const noexcept { return m_materialClearCount; }
    [[nodiscard]] Core::usize materialBindingAttempts() const noexcept
    {
        return m_materialBindingAttempts;
    }
    [[nodiscard]] const Render::Mesh3DMaterialBindingDesc& lastMaterialBinding() const noexcept
    {
        return m_lastMaterialBinding;
    }
    [[nodiscard]] Core::usize shaderRetirementAttempts() const noexcept
    {
        return m_shaderRetirementAttempts;
    }
    [[nodiscard]] Core::usize shaderUniformBindingAttempts() const noexcept
    {
        return m_shaderUniformBindingAttempts;
    }
    [[nodiscard]] Core::usize shaderUniformClearCount() const noexcept
    {
        return m_shaderUniformClearCount;
    }
    [[nodiscard]] Core::u32 lastShaderUniformBindingKey() const noexcept
    {
        return m_lastShaderUniformBindingKey;
    }
    [[nodiscard]] Core::usize retiredShaderCount() const noexcept { return m_retiredShaderCount; }
    [[nodiscard]] Render::GpuShaderId retiredShader(Core::usize index) const noexcept
    {
        return m_retiredShaders[index];
    }

  private:
    std::array<Render::GpuTextureId, 32> m_retiredTextures{};
    std::array<Render::GpuMeshId, 32> m_retiredMeshes{};
    std::array<Render::GpuShaderId, 32> m_retiredShaders{};
    Render::Mesh3DMaterialBindingDesc m_lastMaterialBinding{};
    Render::GpuTextureId m_lastBoundTexture{};
    Render::GpuMeshId m_lastBoundMesh{};
    Render::GpuShaderId m_lastBoundShader{};
    Core::usize m_textureUploadAttempts = 0;
    Core::usize m_textureBindingAttempts = 0;
    Core::usize m_textureRetirementAttempts = 0;
    Core::usize m_retiredTextureCount = 0;
    Core::usize m_meshBindingAttempts = 0;
    Core::usize m_retiredMeshCount = 0;
    Core::usize m_materialBindingAttempts = 0;
    Core::usize m_materialClearCount = 0;
    Core::usize m_shaderUploadAttempts = 0;
    Core::usize m_shaderBindingAttempts = 0;
    Core::usize m_shaderUniformBindingAttempts = 0;
    Core::usize m_shaderUniformClearCount = 0;
    Core::usize m_shaderRetirementAttempts = 0;
    Core::usize m_retiredShaderCount = 0;
    Core::usize m_rejectTextureUploadAttempt = 0;
    Core::usize m_rejectTextureBindingAttempt = 0;
    Core::usize m_rejectTextureRetirementAttempt = 0;
    Core::usize m_rejectMaterialBindingAttempt = 0;
    Core::usize m_rejectShaderUploadAttempt = 0;
    Core::usize m_rejectShaderBindingAttempt = 0;
    Core::usize m_rejectShaderUniformBindingAttempt = 0;
    Core::usize m_rejectShaderRetirementAttempt = 0;
    Core::u32 m_nextTextureIndex = 100U;
    Core::u32 m_nextMeshIndex = 100U;
    Core::u32 m_nextShaderIndex = 100U;
    Core::u32 m_lastTextureBindingKey = 0;
    Core::u32 m_lastMeshBindingKey = 0;
    Core::u32 m_lastMaterialBindingKey = 0;
    Core::u32 m_lastShaderBindingKey = 0;
    Core::u32 m_lastShaderUniformBindingKey = 0;
};

struct RegistryCleanup final {
    CatalogReloadRenderDevice* device = nullptr;
    Sprite2DBindingRegistry* sprite = nullptr;
    Mesh3DBindingRegistry* mesh = nullptr;
    ShaderBindingRegistry* shader = nullptr;

    ~RegistryCleanup() noexcept
    {
        if (device != nullptr)
        {
            device->allowAll();
        }
        if (sprite != nullptr)
        {
            if (!sprite->drainPendingRetirements() || !sprite->retireAllTextureBindings())
            {
                std::terminate();
            }
        }
        if (mesh != nullptr)
        {
            if (!mesh->drainPendingRetirements() || !mesh->retireAllBindings())
            {
                std::terminate();
            }
        }
        if (shader != nullptr)
        {
            if (!shader->drainPendingRetirements() || !shader->retireAllShaderBindings())
            {
                std::terminate();
            }
        }
    }
};

void rewriteTexturePayload(TestSupport::TextureMaterialPackage& package,
                           const std::array<std::byte, 4>& payload)
{
    auto payloadBytes = AssetFormat::writeTexture2DPayloadBytesRgba8(1, 1, payload);
    ASSERT_TRUE(payloadBytes.has_value()) << payloadBytes.error().message;
    const auto digest = Core::digestContentHashV1(*payloadBytes);
    ASSERT_TRUE(digest.has_value());
    auto cooked = AssetFormat::writeCookedTexture2DAssetRgba8(package.textureId, 1, 1, payload);
    ASSERT_TRUE(cooked.has_value()) << cooked.error().message;
    package.textureBytes = std::move(*cooked);

    const std::array objects{
        CatalogPackageObjectBlob{AssetFormat::AssetKind::Texture2D, package.textureId, package.textureBytes},
        CatalogPackageObjectBlob{AssetFormat::AssetKind::Material, package.materialId, package.materialBytes}};
    ASSERT_TRUE(TestSupport::writePackage(package.root,
        TestSupport::makeTextureMaterialManifest(package.textureBytes.size(), *digest,
                                                 package.materialBytes.size(),
                                                 TestSupport::defaultPayloadHash()), objects));
}

[[nodiscard]] Core::Result<CatalogSnapshot> openCatalog(TrackingMemoryResource& resource,
                                                        const TestSupport::TextureMaterialPackage& package)
{
    return openCatalogPackage(
        toUtf8(package.root),
        CatalogPackageOpenConfig{
            .manifest = CatalogFileLoadConfig{
                .catalog = CatalogConfig{
                    .maxEntries = 8,
                    .maxDependencies = 8,
                    .maxDependenciesPerAsset = 4,
                    .memoryResource = &resource,
                },
            },
            .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
            .validation = CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
                .verifyContent = true,
            },
        });
}

[[nodiscard]] Core::Result<AssetSystem> makeSystem(TrackingMemoryResource& resource,
                                                   Core::usize initialAssetReserve = 8U)
{
    return AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = initialAssetReserve,
        .memoryResource = &resource,
        .batch = CookedAssetBatchLoadConfig{
            .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
            .memoryResource = &resource,
        },
    });
}

[[nodiscard]] const CatalogResidentMigration*
findMigration(const CatalogReloadResult& result, Core::AssetId assetId)
{
    const auto it = std::find_if(
        result.residentMigrations.begin(), result.residentMigrations.end(),
        [assetId](const CatalogResidentMigration& migration) {
            return migration.assetId == assetId;
        });
    return it == result.residentMigrations.end() ? nullptr : std::addressof(*it);
}

TEST(AssetSystemCatalogReloadTests, ReloadsAtomicallyWithoutResidentAssets)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_idle_reload_success");
    const auto replacementPackage = writeTextureMaterialPackage("tina_asset_system_idle_reload_success_new");
    auto system = makeSystem(resource);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());

    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root));
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    EXPECT_TRUE(reload->changes.changes.empty());
    EXPECT_TRUE(reload->residentMigrations.empty());
    ASSERT_NE(system->catalog(), nullptr);
    EXPECT_EQ(system->catalogRoot(), toUtf8(replacementPackage.root));
    EXPECT_EQ(system->catalog()->entryCount(), 2U);

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, PreparedReloadRejectsInsufficientValidationEvenWithoutResidents)
{
    TrackingMemoryResource memory;
    const auto old = writeTextureMaterialPackage("tina_prepared_validation_old");
    const auto next = writeTextureMaterialPackage("tina_prepared_validation_new");
    auto system = makeSystem(memory);
    ASSERT_TRUE(system);
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(old.root)));
    CatalogPackageOpenConfig open{};
    open.manifest.catalog.memoryResource = &memory;
    for (const auto mode : {CatalogObjectValidation::OnDemand, CatalogObjectValidation::OnOpen})
    {
        open.objectValidation = mode;
        open.validation.verifyContent = false;
        auto candidate = openCatalogPackage(toUtf8(next.root), open);
        ASSERT_TRUE(candidate);
        auto rejected = system->reloadPreparedCatalog(toUtf8(next.root), std::move(*candidate));
        ASSERT_FALSE(rejected);
        EXPECT_EQ(rejected.error().code, AssetErrorCode::InvalidCatalogConfig);
        EXPECT_TRUE(*candidate);
        EXPECT_EQ(system->catalogRoot(), toUtf8(old.root));
    }
    auto strict = AssetSystem::Create({.memoryResource = &memory, .requireTypedPayloads = true});
    ASSERT_TRUE(strict);
    auto candidate = openCatalog(memory, next);
    ASSERT_TRUE(candidate);
    auto badBind = strict->bindCatalog(toUtf8(next.root), std::move(*candidate));
    ASSERT_FALSE(badBind);
    EXPECT_TRUE(*candidate);
    CatalogReloadConfig typed{};
    typed.package.validation.verifyTypedPayload = true;
    auto insufficient = system->reloadPreparedCatalog(toUtf8(next.root), std::move(*candidate), typed);
    ASSERT_FALSE(insufficient);
    EXPECT_EQ(insufficient.error().code, AssetErrorCode::InvalidCatalogConfig);
    EXPECT_TRUE(*candidate);
    ASSERT_TRUE(system->reloadPreparedCatalog(toUtf8(next.root), std::move(*candidate)));
    EXPECT_FALSE(*candidate);
    removePackage(old);
    removePackage(next);
}

TEST(AssetSystemCatalogReloadTests, ManualGpuUploadBlocksMigrationAndPreservesCandidateUntilRetry)
{
    TrackingMemoryResource memory;
    const auto old = writeTextureMaterialPackage("tina_prepared_manual_gpu_old");
    auto next = writeTextureMaterialPackage("tina_prepared_manual_gpu_new");
    constexpr std::array changed{std::byte{10}, std::byte{20}, std::byte{30}, std::byte{40}};
    rewriteTexturePayload(next, changed);
    auto system = makeSystem(memory, 0);
    ASSERT_TRUE(system);
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(old.root)));
    auto original = system->loadOne(old.textureId);
    ASSERT_TRUE(original);
    ASSERT_TRUE(system->beginGpuUploadForOwner(*original));
    EXPECT_FALSE(system->canMove());
    EXPECT_EQ(system->store().uploadQueuedCount(), 1U);
    auto candidate = openCatalog(memory, next);
    ASSERT_TRUE(candidate);
    auto busy = system->reloadPreparedCatalog(toUtf8(next.root), std::move(*candidate));
    ASSERT_FALSE(busy);
    EXPECT_EQ(busy.error().code, AssetErrorCode::CatalogReloadBusy);
    EXPECT_TRUE(*candidate);
    EXPECT_EQ(system->catalogRoot(), toUtf8(old.root));
    EXPECT_EQ(system->find(old.textureId), *original);
    ASSERT_TRUE(system->completeGpuUploadForOwner(*original));
    EXPECT_TRUE(system->canMove());
    EXPECT_EQ(system->store().uploadQueuedCount(), 0U);
    auto committed = system->reloadPreparedCatalog(toUtf8(next.root), std::move(*candidate));
    ASSERT_TRUE(committed);
    EXPECT_FALSE(*candidate);
    ASSERT_NE(findMigration(*committed, old.textureId), nullptr);
    EXPECT_NE(system->find(old.textureId), *original);
    EXPECT_EQ(system->catalogRoot(), toUtf8(next.root));
    removePackage(old);
    removePackage(next);
}

TEST(AssetSystemCatalogReloadTests, MovedCoordinatorUploadsMigratedDependenciesBeforeTheirConsumers)
{
    TrackingMemoryResource memory;
    const auto old = writeTextureMaterialPackage("tina_prepared_gpu_order_old");
    auto next = writeTextureMaterialPackage("tina_prepared_gpu_order_new");
    constexpr std::array changed{std::byte{11}, std::byte{21}, std::byte{31}, std::byte{41}};
    rewriteTexturePayload(next, changed);
    auto ledger = Render::NullUploadLedger::Create({.capacity = 4, .memoryResource = &memory,
                                                    .stagingBudgetBytes = 1});
    ASSERT_TRUE(ledger);
    auto source = AssetSystem::Create({.memoryResource = &memory, .uploadLedger = &*ledger});
    ASSERT_TRUE(source);
    AssetSystem system(std::move(*source));
    ASSERT_TRUE(system.openAndBindCatalog(toUtf8(old.root)));
    auto oldMaterial = system.loadOne(old.materialId);
    ASSERT_TRUE(oldMaterial);
    ASSERT_TRUE(system.pump());
    ASSERT_TRUE(system.isGpuReady(*oldMaterial));
    auto replacement = system.reloadCatalog(toUtf8(next.root));
    ASSERT_TRUE(replacement);
    auto texture = system.find(next.textureId);
    auto material = system.find(next.materialId);
    ASSERT_TRUE(texture && material);
    auto first = system.pump();
    ASSERT_TRUE(first);
    EXPECT_EQ(first->gpuBackpressure, 1U);
    EXPECT_TRUE(system.isGpuReady(*texture));
    EXPECT_FALSE(system.isGpuReady(*material));
    EXPECT_EQ(system.store().uploadQueuedCount(), 0U);
    ASSERT_TRUE(system.pump());
    EXPECT_TRUE(system.isGpuReady(*material));
    EXPECT_EQ(ledger->stagingBytes(), 0U);
    EXPECT_GT(ledger->peakStagingBytes(), 1U);
    removePackage(old);
    removePackage(next);
}

TEST(AssetSystemCatalogReloadTests, MigratesResidentHandlesAndKeepsPreviousLeasePayloadAlive)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_resident_reload");
    auto replacementPackage = writeTextureMaterialPackage("tina_asset_system_resident_reload_new");
    constexpr std::array ReplacementPayload{
        std::byte{0x51}, std::byte{0x62}, std::byte{0x73}, std::byte{0x84},
    };
    rewriteTexturePayload(replacementPackage, ReplacementPayload);
    auto system = makeSystem(resource);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());
    auto oldMaterial = system->loadOne(package.materialId);
    ASSERT_TRUE(oldMaterial.has_value()) << oldMaterial.error().message;
    const auto oldTexture = system->find(package.textureId);
    ASSERT_TRUE(oldTexture.has_value());
    auto oldTextureLease = system->acquire(*oldTexture);
    ASSERT_TRUE(oldTextureLease.has_value()) << oldTextureLease.error().message;
    ASSERT_NE(oldTextureLease->get(), nullptr);
    const std::pmr::vector<std::byte> oldPayload(
        oldTextureLease->get()->payload().begin(), oldTextureLease->get()->payload().end(),
        &resource);

    auto replacementCatalog = openCatalog(resource, replacementPackage);
    ASSERT_TRUE(replacementCatalog.has_value()) << replacementCatalog.error().message;
    auto directBindStatus = system->bindCatalog(toUtf8(replacementPackage.root), std::move(*replacementCatalog));
    ASSERT_FALSE(directBindStatus.has_value());
    EXPECT_TRUE(*replacementCatalog);
    EXPECT_EQ(directBindStatus.error().code, AssetErrorCode::CatalogReloadBusy);

    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root));
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    EXPECT_EQ(reload->changes.modifiedCount, 1U);
    EXPECT_EQ(reload->changes.affectedCount, 1U);
    ASSERT_EQ(reload->residentMigrations.size(), 2U);

    const auto* textureMigration = findMigration(*reload, package.textureId);
    ASSERT_NE(textureMigration, nullptr);
    EXPECT_EQ(textureMigration->kind, CatalogResidentMigrationKind::Replaced);
    EXPECT_EQ(textureMigration->previous, *oldTexture);
    EXPECT_TRUE(textureMigration->current);
    EXPECT_NE(textureMigration->current, *oldTexture);

    const auto* materialMigration = findMigration(*reload, package.materialId);
    ASSERT_NE(materialMigration, nullptr);
    EXPECT_EQ(materialMigration->kind, CatalogResidentMigrationKind::Replaced);
    EXPECT_EQ(materialMigration->previous, *oldMaterial);
    EXPECT_TRUE(materialMigration->current);
    EXPECT_NE(materialMigration->current, *oldMaterial);

    EXPECT_EQ(system->catalogRoot(), toUtf8(replacementPackage.root));
    EXPECT_EQ(system->find(package.textureId), textureMigration->current);
    EXPECT_EQ(system->find(package.materialId), materialMigration->current);
    EXPECT_EQ(system->state(*oldTexture), AssetLogicalState::UnloadPending);
    EXPECT_EQ(system->state(*oldMaterial), AssetLogicalState::Unloaded);
    ASSERT_NE(oldTextureLease->get(), nullptr);
    EXPECT_TRUE(std::ranges::equal(oldTextureLease->get()->payload(), oldPayload));

    const CookedAssetFile* replacementTexture = system->tryGet(textureMigration->current);
    ASSERT_NE(replacementTexture, nullptr);
    auto replacementTextureView = AssetFormat::parseTexture2DPayload(replacementTexture->payload());
    ASSERT_TRUE(replacementTextureView.has_value()) << replacementTextureView.error().message;
    EXPECT_TRUE(std::ranges::equal(replacementTextureView->basePixels(), ReplacementPayload));

    *oldTextureLease = AssetLease{};
    EXPECT_EQ(system->state(*oldTexture), AssetLogicalState::Unloaded);

    ASSERT_TRUE(system->unload(textureMigration->current).has_value());
    ASSERT_TRUE(system->unload(materialMigration->current).has_value());
    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, QueuedWorkRejectsReloadAndPreservesBinding)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_reload_queued");
    const auto replacementPackage = writeTextureMaterialPackage("tina_asset_system_reload_queued_new");
    auto system = makeSystem(resource);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());
    auto queued = system->requestOne(package.textureId);
    ASSERT_TRUE(queued.has_value()) << queued.error().message;

    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root));
    ASSERT_FALSE(reload.has_value());
    EXPECT_EQ(reload.error().code, AssetErrorCode::CatalogReloadBusy);
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(package.textureId), *queued);

    ASSERT_TRUE(system->unload(*queued).has_value());
    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, ValidationFailureLeavesExistingBindingUntouched)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_idle_reload_invalid");
    const auto invalidPackage = writeTextureMaterialPackage("tina_asset_system_idle_reload_invalid_new", false);
    auto system = makeSystem(resource);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());
    const auto originalRoot = system->catalogRoot();

    CatalogReloadConfig reloadConfig{};
    reloadConfig.package.objectValidation = Tina::Asset::CatalogObjectValidation::OnDemand;
    reloadConfig.package.validation.verifyContent = false;
    auto status = system->reloadCatalog(toUtf8(invalidPackage.root), reloadConfig);
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, Core::CoreErrorCode::NotFound);
    EXPECT_EQ(system->catalogRoot(), originalRoot);
    ASSERT_NE(system->catalog(), nullptr);
    EXPECT_EQ(system->catalog()->entryCount(), 2U);

    removePackage(package);
    removePackage(invalidPackage);
}

TEST(AssetSystemCatalogReloadTests, ChangePlanCapacityFailurePreservesExistingBinding)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_idle_reload_plan_capacity");
    auto replacementPackage =
        writeTextureMaterialPackage("tina_asset_system_idle_reload_plan_capacity_new");
    rewriteTexturePayload(replacementPackage,
                          {std::byte{0x51}, std::byte{0x62}, std::byte{0x73}, std::byte{0x84}});
    auto system = makeSystem(resource);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());

    CatalogReloadConfig reloadConfig{};
    reloadConfig.changePlan.maxChanges = 1U;
    auto status = system->reloadCatalog(toUtf8(replacementPackage.root), reloadConfig);
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, AssetErrorCode::CatalogCapacityExceeded);
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    ASSERT_NE(system->catalog(), nullptr);
    EXPECT_EQ(system->catalog()->entryCount(), 2U);

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, ResidentMigrationRecordsGrowWithAffectedAssets)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_reload_resident_growth");
    auto replacementPackage =
        writeTextureMaterialPackage("tina_asset_system_reload_resident_growth_new");
    rewriteTexturePayload(replacementPackage,
                          {std::byte{0x21}, std::byte{0x32}, std::byte{0x43}, std::byte{0x54}});
    auto system = makeSystem(resource);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());
    auto oldMaterial = system->loadOne(package.materialId);
    ASSERT_TRUE(oldMaterial.has_value()) << oldMaterial.error().message;
    const auto oldTexture = system->find(package.textureId);
    ASSERT_TRUE(oldTexture.has_value());
    ASSERT_EQ(system->store().activeCount(), 2U);

    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root));
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    ASSERT_EQ(reload->residentMigrations.size(), 2U);
    const auto* textureMigration = findMigration(*reload, package.textureId);
    const auto* materialMigration = findMigration(*reload, package.materialId);
    ASSERT_NE(textureMigration, nullptr);
    ASSERT_NE(materialMigration, nullptr);
    EXPECT_EQ(textureMigration->previous, *oldTexture);
    EXPECT_EQ(materialMigration->previous, *oldMaterial);
    EXPECT_NE(textureMigration->current, *oldTexture);
    EXPECT_NE(materialMigration->current, *oldMaterial);
    EXPECT_EQ(system->catalogRoot(), toUtf8(replacementPackage.root));
    EXPECT_EQ(system->find(package.textureId), textureMigration->current);
    EXPECT_EQ(system->find(package.materialId), materialMigration->current);
    EXPECT_EQ(system->state(*oldTexture), AssetLogicalState::Unloaded);
    EXPECT_EQ(system->state(*oldMaterial), AssetLogicalState::Unloaded);
    EXPECT_EQ(system->store().activeCount(), 2U);

    ASSERT_TRUE(system->unload(materialMigration->current).has_value());
    ASSERT_TRUE(system->unload(textureMigration->current).has_value());
    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, DoubleResidencyGrowsBeyondReserveAndPreservesOldLeases)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_reload_headroom");
    auto replacementPackage = writeTextureMaterialPackage("tina_asset_system_reload_headroom_new");
    rewriteTexturePayload(replacementPackage,
                          {std::byte{0x31}, std::byte{0x42}, std::byte{0x53}, std::byte{0x64}});
    auto system = makeSystem(resource, 2U);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());
    auto oldMaterial = system->loadOne(package.materialId);
    ASSERT_TRUE(oldMaterial.has_value()) << oldMaterial.error().message;
    const auto oldTexture = system->find(package.textureId);
    ASSERT_TRUE(oldTexture.has_value());

    auto textureLease = system->acquire(*oldTexture);
    auto materialLease = system->acquire(*oldMaterial);
    ASSERT_TRUE(textureLease);
    ASSERT_TRUE(materialLease);
    const auto* texturePayload = textureLease->get();
    const auto* materialPayload = materialLease->get();
    ASSERT_NE(texturePayload, nullptr);
    ASSERT_NE(materialPayload, nullptr);
    const auto* textureBytes = texturePayload->bytes().data();
    const auto* materialBytes = materialPayload->bytes().data();

    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root));
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    ASSERT_EQ(reload->residentMigrations.size(), 2U);
    const auto newTexture = system->find(package.textureId);
    const auto newMaterial = system->find(package.materialId);
    ASSERT_TRUE(newTexture);
    ASSERT_TRUE(newMaterial);
    EXPECT_NE(*newTexture, *oldTexture);
    EXPECT_NE(*newMaterial, *oldMaterial);
    EXPECT_EQ(system->catalogRoot(), toUtf8(replacementPackage.root));
    EXPECT_EQ(system->store().activeCount(), 4U);
    EXPECT_GE(system->store().reservedAssetSlots(), 4U);
    EXPECT_EQ(system->state(*oldTexture), AssetLogicalState::UnloadPending);
    EXPECT_EQ(system->state(*oldMaterial), AssetLogicalState::UnloadPending);
    EXPECT_EQ(textureLease->get(), texturePayload);
    EXPECT_EQ(materialLease->get(), materialPayload);
    EXPECT_EQ(texturePayload->bytes().data(), textureBytes);
    EXPECT_EQ(materialPayload->bytes().data(), materialBytes);

    *textureLease = AssetLease{};
    *materialLease = AssetLease{};
    EXPECT_EQ(system->state(*oldTexture), AssetLogicalState::Unloaded);
    EXPECT_EQ(system->state(*oldMaterial), AssetLogicalState::Unloaded);
    EXPECT_EQ(system->store().activeCount(), 2U);

    ASSERT_TRUE(system->unload(*newMaterial).has_value());
    ASSERT_TRUE(system->unload(*newTexture).has_value());
    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, SpriteParticipantCommitsReplacementAndRetriesRejectedRetirement)
{
    TrackingMemoryResource resource;
    const auto package = writeCookedPackage(
        "tina_asset_reload_sprite_gpu_owner",
        {makeTexturePackageAsset(0x41U, 0x10U)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_sprite_gpu_owner_new",
        {makeTexturePackageAsset(0x41U, 0x70U)});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value()) << system.error().message;
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldTexture = system->loadOne(TestSupport::assetId(0x41U));
    ASSERT_TRUE(oldTexture.has_value()) << oldTexture.error().message;

    CatalogReloadRenderDevice device;
    auto registry = Sprite2DBindingRegistry::Create(*system, device);
    ASSERT_TRUE(registry.has_value()) << registry.error().message;
    RegistryCleanup cleanup{.device = &device, .sprite = &*registry};
    Render::GpuTextureId initialGpu{1U, 1U};
    const auto oldBinding = registry->registerTextureBinding(*oldTexture, initialGpu);
    ASSERT_TRUE(oldBinding.has_value()) << oldBinding.error().message;
    EXPECT_FALSE(initialGpu);

    device.rejectNextTextureRetirement();
    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.sprite2D = participants;
    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    const auto currentTexture = system->find(TestSupport::assetId(0x41U));
    ASSERT_TRUE(currentTexture.has_value());
    EXPECT_NE(*currentTexture, *oldTexture);
    const Core::u32 currentBinding = registry->bindingKey(*currentTexture);
    EXPECT_NE(currentBinding, 0U);
    EXPECT_NE(currentBinding, *oldBinding);
    EXPECT_EQ(registry->bindingKey(*oldTexture), 0U);
    EXPECT_EQ(registry->bindingCount(), 1U);
    EXPECT_EQ(registry->pendingRetirementCount(), 1U);
    EXPECT_EQ(device.retiredTextureCount(), 0U);

    ASSERT_TRUE(registry->drainPendingRetirements().has_value());
    EXPECT_EQ(registry->pendingRetirementCount(), 0U);
    ASSERT_EQ(device.retiredTextureCount(), 1U);
    EXPECT_EQ(device.retiredTexture(0U), Render::GpuTextureId(1U, 1U));

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, SpritePrepareFailuresPreserveCatalogAndActiveOwner)
{
    TrackingMemoryResource resource;
    const auto package = writeCookedPackage(
        "tina_asset_reload_sprite_prepare_failure",
        {makeTexturePackageAsset(0x42U, 0x10U)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_sprite_prepare_failure_new",
        {makeTexturePackageAsset(0x42U, 0x60U)});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value()) << system.error().message;
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldTexture = system->loadOne(TestSupport::assetId(0x42U));
    ASSERT_TRUE(oldTexture.has_value());

    CatalogReloadRenderDevice device;
    auto registry = Sprite2DBindingRegistry::Create(*system, device);
    ASSERT_TRUE(registry.has_value());
    RegistryCleanup cleanup{.device = &device, .sprite = &*registry};
    Render::GpuTextureId initialGpu{2U, 1U};
    const auto oldBinding = registry->registerTextureBinding(*oldTexture, initialGpu);
    ASSERT_TRUE(oldBinding.has_value());
    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.sprite2D = participants;

    device.rejectNextTextureUpload();
    auto uploadFailure = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_FALSE(uploadFailure.has_value());
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(TestSupport::assetId(0x42U)), *oldTexture);
    EXPECT_EQ(registry->bindingKey(*oldTexture), *oldBinding);
    EXPECT_EQ(registry->pendingRetirementCount(), 0U);
    EXPECT_EQ(device.retiredTextureCount(), 0U);

    device.rejectNextTextureBinding();
    auto bindingFailure = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_FALSE(bindingFailure.has_value());
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(TestSupport::assetId(0x42U)), *oldTexture);
    EXPECT_EQ(registry->bindingKey(*oldTexture), *oldBinding);
    EXPECT_EQ(registry->pendingRetirementCount(), 0U);
    EXPECT_EQ(device.retiredTextureCount(), 1U);

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, ActiveFrameBorrowRejectsGpuOwnerTransactionBeforePublish)
{
    TrackingMemoryResource resource;
    const Core::AssetId textureId = TestSupport::assetId(0x43U);
    const Core::AssetId spriteId = TestSupport::assetId(0x44U);
    const auto package = writeCookedPackage(
        "tina_asset_reload_active_frame",
        {makeTexturePackageAsset(0x43U, 0x10U), makeSpritePackageAsset(0x44U, textureId)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_active_frame_new",
        {makeTexturePackageAsset(0x43U, 0x50U), makeSpritePackageAsset(0x44U, textureId)});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value());
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldSprite = system->loadOne(spriteId);
    const auto oldTexture = system->find(textureId);
    ASSERT_TRUE(oldSprite.has_value());
    ASSERT_TRUE(oldTexture.has_value());

    CatalogReloadRenderDevice device;
    auto registry = Sprite2DBindingRegistry::Create(*system, device);
    ASSERT_TRUE(registry.has_value());
    RegistryCleanup cleanup{.device = &device, .sprite = &*registry};
    Render::GpuTextureId initialGpu{3U, 1U};
    ASSERT_TRUE(registry->registerTextureBinding(*oldTexture, initialGpu).has_value());

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1U).has_value());
    const auto frameTexture = registry->internSpriteFrameResource(*oldSprite, packet.resourceSink());
    ASSERT_TRUE(frameTexture.has_value());
    ASSERT_TRUE(static_cast<bool>(*frameTexture));
    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.sprite2D = participants;

    auto blocked = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_FALSE(blocked.has_value());
    EXPECT_EQ(blocked.error().code, AssetErrorCode::AssetNotReady);
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(textureId), *oldTexture);
    EXPECT_EQ(device.retiredTextureCount(), 0U);

    ASSERT_TRUE(packet.abandon().has_value());
    auto committed = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_TRUE(committed.has_value()) << committed.error().message;
    EXPECT_EQ(system->catalogRoot(), toUtf8(replacementPackage.root));

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, LaterParticipantFailureRollsBackEarlierPreparedGpuOwner)
{
    TrackingMemoryResource resource;
    const Core::AssetId textureId = TestSupport::assetId(0x45U);
    const auto package = writeCookedPackage(
        "tina_asset_reload_participant_rollback",
        {makeTexturePackageAsset(0x45U, 0x10U)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_participant_rollback_new",
        {makeTexturePackageAsset(0x45U, 0x40U)});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value());
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldTexture = system->loadOne(textureId);
    ASSERT_TRUE(oldTexture.has_value());

    CatalogReloadRenderDevice device;
    auto firstRegistry = Sprite2DBindingRegistry::Create(*system, device);
    auto secondRegistry = Sprite2DBindingRegistry::Create(*system, device);
    ASSERT_TRUE(firstRegistry.has_value());
    ASSERT_TRUE(secondRegistry.has_value());
    RegistryCleanup firstCleanup{.device = &device, .sprite = &*firstRegistry};
    RegistryCleanup secondCleanup{.device = &device, .sprite = &*secondRegistry};
    Render::GpuTextureId firstGpu{4U, 1U};
    Render::GpuTextureId secondGpu{5U, 1U};
    const auto firstBinding = firstRegistry->registerTextureBinding(*oldTexture, firstGpu);
    const auto secondBinding = secondRegistry->registerTextureBinding(*oldTexture, secondGpu);
    ASSERT_TRUE(firstBinding.has_value());
    ASSERT_TRUE(secondBinding.has_value());

    device.rejectTextureBindingOnAttempt(device.textureBindingAttempts() + 2U);
    std::array participants{&*firstRegistry, &*secondRegistry};
    CatalogReloadConfig config{};
    config.bindings.sprite2D = participants;
    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_FALSE(reload.has_value());
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(textureId), *oldTexture);
    EXPECT_EQ(firstRegistry->bindingKey(*oldTexture), *firstBinding);
    EXPECT_EQ(secondRegistry->bindingKey(*oldTexture), *secondBinding);
    EXPECT_EQ(firstRegistry->pendingRetirementCount(), 0U);
    EXPECT_EQ(secondRegistry->pendingRetirementCount(), 0U);
    EXPECT_EQ(device.retiredTextureCount(), 2U);

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, MeshParticipantMigratesMeshMaterialAndSharedTextureTogether)
{
    TrackingMemoryResource resource;
    const Core::AssetId textureId = TestSupport::assetId(0x51U);
    const Core::AssetId materialId = TestSupport::assetId(0x52U);
    const Core::AssetId meshId = TestSupport::assetId(0x53U);
    const AssetFormat::MaterialPayloadDesc materialDesc{.baseColorTextureId = textureId};
    const auto package = writeCookedPackage(
        "tina_asset_reload_mesh_graph",
        {makeTexturePackageAsset(0x51U, 0x10U),
         makeMaterialPackageAsset(0x52U, materialDesc),
         makeMeshPackageAsset(0x53U, 0.0F)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_mesh_graph_new",
        {makeTexturePackageAsset(0x51U, 0x60U),
         makeMaterialPackageAsset(0x52U, materialDesc),
         makeMeshPackageAsset(0x53U, 0.25F)});
    auto system = makeSystem(resource, 16U);
    ASSERT_TRUE(system.has_value());
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldMaterial = system->loadOne(materialId);
    const auto oldTexture = system->find(textureId);
    const auto oldMesh = system->loadOne(meshId);
    ASSERT_TRUE(oldMaterial.has_value());
    ASSERT_TRUE(oldTexture.has_value());
    ASSERT_TRUE(oldMesh.has_value());

    CatalogReloadRenderDevice device;
    auto registry = Mesh3DBindingRegistry::Create(*system, device);
    ASSERT_TRUE(registry.has_value());
    RegistryCleanup cleanup{.device = &device, .mesh = &*registry};
    Render::GpuTextureId initialTexture{6U, 1U};
    Render::GpuMeshId initialMesh{7U, 1U};
    ASSERT_TRUE(registry->registerMaterialTexture(*oldTexture, initialTexture).has_value());
    const auto oldMaterialBinding = registry->registerMaterialBinding(*oldMaterial);
    const auto oldMeshBinding = registry->registerMeshBinding(*oldMesh, initialMesh);
    ASSERT_TRUE(oldMaterialBinding.has_value());
    ASSERT_TRUE(oldMeshBinding.has_value());

    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.mesh3D = participants;
    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    const auto currentTexture = system->find(textureId);
    const auto currentMaterial = system->find(materialId);
    const auto currentMesh = system->find(meshId);
    ASSERT_TRUE(currentTexture.has_value());
    ASSERT_TRUE(currentMaterial.has_value());
    ASSERT_TRUE(currentMesh.has_value());
    EXPECT_TRUE(registry->hasMaterialTexture(*currentTexture));
    EXPECT_FALSE(registry->hasMaterialTexture(*oldTexture));
    EXPECT_TRUE(static_cast<bool>(device.lastMaterialBinding().baseColorTexture));
    EXPECT_NE(device.lastMaterialBinding().baseColorTexture, Render::GpuTextureId(6U, 1U));
    EXPECT_EQ(device.retiredTextureCount(), 1U);
    EXPECT_EQ(device.retiredMeshCount(), 1U);
    EXPECT_EQ(device.materialClearCount(), 1U);

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(2U).has_value());
    const auto meshResource = registry->internMeshFrameResource(*currentMesh, packet.resourceSink());
    const auto materialResource = registry->internMaterialFrameResource(*currentMaterial, packet.resourceSink());
    ASSERT_TRUE(meshResource.has_value());
    ASSERT_TRUE(materialResource.has_value());
    const auto* meshDescriptor = packet.resourceTableView().resolve(
        *meshResource, Render::FrameResourceKind::Mesh3DGeometry);
    const auto* materialDescriptor = packet.resourceTableView().resolve(
        *materialResource, Render::FrameResourceKind::Mesh3DMaterial);
    ASSERT_NE(meshDescriptor, nullptr);
    ASSERT_NE(materialDescriptor, nullptr);
    EXPECT_NE(meshDescriptor->deviceBindingKey, *oldMeshBinding);
    EXPECT_NE(materialDescriptor->deviceBindingKey, *oldMaterialBinding);
    ASSERT_TRUE(packet.abandon().has_value());

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, MaterialReloadCanAddNewResidentTextureDependency)
{
    TrackingMemoryResource resource;
    const Core::AssetId textureId = TestSupport::assetId(0x61U);
    const Core::AssetId materialId = TestSupport::assetId(0x62U);
    const auto package = writeCookedPackage(
        "tina_asset_reload_material_dependency",
        {makeMaterialPackageAsset(0x62U)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_material_dependency_new",
        {makeTexturePackageAsset(0x61U, 0x20U),
         makeMaterialPackageAsset(
             0x62U, AssetFormat::MaterialPayloadDesc{.baseColorTextureId = textureId})});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value());
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldMaterial = system->loadOne(materialId);
    ASSERT_TRUE(oldMaterial.has_value());

    CatalogReloadRenderDevice device;
    auto registry = Mesh3DBindingRegistry::Create(
        *system, device,
        Mesh3DBindingRegistryConfig{.initialMeshReserve = 1U,
                                    .initialMaterialReserve = 1U,
                                    .initialTextureReserve = 1U});
    ASSERT_TRUE(registry.has_value());
    RegistryCleanup cleanup{.device = &device, .mesh = &*registry};
    ASSERT_TRUE(registry->registerMaterialBinding(*oldMaterial).has_value());
    EXPECT_EQ(registry->textureOwnerCount(), 0U);

    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.mesh3D = participants;
    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    const auto currentTexture = system->find(textureId);
    const auto currentMaterial = system->find(materialId);
    ASSERT_TRUE(currentTexture.has_value());
    ASSERT_TRUE(currentMaterial.has_value());
    EXPECT_EQ(registry->textureOwnerCount(), 1U);
    EXPECT_TRUE(registry->hasMaterialTexture(*currentTexture));
    EXPECT_TRUE(static_cast<bool>(device.lastMaterialBinding().baseColorTexture));
    const auto* textureMigration = findMigration(*reload, textureId);
    ASSERT_NE(textureMigration, nullptr);
    EXPECT_EQ(textureMigration->kind, CatalogResidentMigrationKind::LoadedDependency);

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(3U).has_value());
    const auto materialResource = registry->internMaterialFrameResource(
        *currentMaterial, packet.resourceSink());
    ASSERT_TRUE(materialResource.has_value());
    EXPECT_TRUE(static_cast<bool>(*materialResource));
    ASSERT_TRUE(packet.abandon().has_value());

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, ShaderParticipantCommitsReplacementAndRetriesRejectedRetirement)
{
    TrackingMemoryResource resource;
    const auto package = writeCookedPackage(
        "tina_asset_reload_shader_gpu_owner",
        {makeShaderPackageAsset(0x71U, 0x10U)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_shader_gpu_owner_new",
        {makeShaderPackageAsset(0x71U, 0x70U)});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value()) << system.error().message;
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldShader = system->loadOne(TestSupport::assetId(0x71U));
    ASSERT_TRUE(oldShader.has_value()) << oldShader.error().message;

    CatalogReloadRenderDevice device;
    auto registry = ShaderBindingRegistry::Create(*system, device);
    ASSERT_TRUE(registry.has_value()) << registry.error().message;
    RegistryCleanup cleanup{.device = &device, .shader = &*registry};
    Render::GpuShaderId initialGpu{1U, 1U};
    const auto oldBinding = registry->registerShaderBinding(*oldShader, initialGpu);
    ASSERT_TRUE(oldBinding.has_value()) << oldBinding.error().message;
    EXPECT_FALSE(initialGpu);

    device.rejectNextShaderRetirement();
    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.shader = participants;
    auto reload = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_TRUE(reload.has_value()) << reload.error().message;
    const auto currentShader = system->find(TestSupport::assetId(0x71U));
    ASSERT_TRUE(currentShader.has_value());
    EXPECT_NE(*currentShader, *oldShader);
    const Core::u32 currentBinding = registry->bindingKey(*currentShader);
    EXPECT_NE(currentBinding, 0U);
    EXPECT_NE(currentBinding, *oldBinding);
    EXPECT_EQ(registry->bindingKey(*oldShader), 0U);
    EXPECT_EQ(registry->bindingCount(), 1U);
    EXPECT_EQ(registry->pendingRetirementCount(), 1U);
    EXPECT_EQ(device.retiredShaderCount(), 0U);

    ASSERT_TRUE(registry->drainPendingRetirements().has_value());
    EXPECT_EQ(registry->pendingRetirementCount(), 0U);
    ASSERT_EQ(device.retiredShaderCount(), 1U);
    EXPECT_EQ(device.retiredShader(0U), Render::GpuShaderId(1U, 1U));

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, ShaderPrepareFailuresPreserveCatalogAndActiveOwner)
{
    TrackingMemoryResource resource;
    const auto package = writeCookedPackage(
        "tina_asset_reload_shader_prepare_failure",
        {makeShaderPackageAsset(0x72U, 0x10U)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_shader_prepare_failure_new",
        {makeShaderPackageAsset(0x72U, 0x60U)});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value()) << system.error().message;
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldShader = system->loadOne(TestSupport::assetId(0x72U));
    ASSERT_TRUE(oldShader.has_value());

    CatalogReloadRenderDevice device;
    auto registry = ShaderBindingRegistry::Create(*system, device);
    ASSERT_TRUE(registry.has_value());
    RegistryCleanup cleanup{.device = &device, .shader = &*registry};
    Render::GpuShaderId initialGpu{2U, 1U};
    const auto oldBinding = registry->registerShaderBinding(*oldShader, initialGpu);
    ASSERT_TRUE(oldBinding.has_value());
    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.shader = participants;

    device.rejectNextShaderUpload();
    auto uploadFailure = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_FALSE(uploadFailure.has_value());
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(TestSupport::assetId(0x72U)), *oldShader);
    EXPECT_EQ(registry->bindingKey(*oldShader), *oldBinding);
    EXPECT_EQ(registry->pendingRetirementCount(), 0U);
    EXPECT_EQ(device.retiredShaderCount(), 0U);

    device.rejectNextShaderBinding();
    auto bindingFailure = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_FALSE(bindingFailure.has_value());
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(TestSupport::assetId(0x72U)), *oldShader);
    EXPECT_EQ(registry->bindingKey(*oldShader), *oldBinding);
    EXPECT_EQ(registry->pendingRetirementCount(), 0U);
    EXPECT_EQ(device.retiredShaderCount(), 1U);

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, ActiveShaderFrameBorrowRejectsGpuOwnerTransactionBeforePublish)
{
    TrackingMemoryResource resource;
    const Core::AssetId shaderId = TestSupport::assetId(0x73U);
    const auto package = writeCookedPackage(
        "tina_asset_reload_shader_active_frame",
        {makeShaderPackageAsset(0x73U, 0x10U)});
    const auto replacementPackage = writeCookedPackage(
        "tina_asset_reload_shader_active_frame_new",
        {makeShaderPackageAsset(0x73U, 0x50U)});
    auto system = makeSystem(resource, 8U);
    ASSERT_TRUE(system.has_value());
    ASSERT_TRUE(system->openAndBindCatalog(toUtf8(package.root)).has_value());
    const auto oldShader = system->loadOne(shaderId);
    ASSERT_TRUE(oldShader.has_value());

    CatalogReloadRenderDevice device;
    auto registry = ShaderBindingRegistry::Create(*system, device);
    ASSERT_TRUE(registry.has_value());
    RegistryCleanup cleanup{.device = &device, .shader = &*registry};
    Render::GpuShaderId initialGpu{3U, 1U};
    ASSERT_TRUE(registry->registerShaderBinding(*oldShader, initialGpu).has_value());

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1U).has_value());
    const auto frameShader = registry->internShaderFrameResource(*oldShader, packet.resourceSink());
    ASSERT_TRUE(frameShader.has_value());
    ASSERT_TRUE(static_cast<bool>(*frameShader));
    std::array participants{&*registry};
    CatalogReloadConfig config{};
    config.bindings.shader = participants;

    auto blocked = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_FALSE(blocked.has_value());
    EXPECT_EQ(blocked.error().code, AssetErrorCode::AssetNotReady);
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    EXPECT_EQ(system->find(shaderId), *oldShader);
    EXPECT_EQ(device.retiredShaderCount(), 0U);

    ASSERT_TRUE(packet.abandon().has_value());
    auto committed = system->reloadCatalog(toUtf8(replacementPackage.root), config);
    ASSERT_TRUE(committed.has_value()) << committed.error().message;
    EXPECT_EQ(system->catalogRoot(), toUtf8(replacementPackage.root));

    removePackage(package);
    removePackage(replacementPackage);
}

TEST(AssetSystemCatalogReloadTests, RejectsReloadFromNonOwnerThread)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_idle_reload_owner");
    auto system = makeSystem(resource);
    ASSERT_TRUE(system.has_value()) << system.error().message;

    auto initialCatalog = openCatalog(resource, package);
    ASSERT_TRUE(initialCatalog.has_value()) << initialCatalog.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*initialCatalog)).has_value());

    std::optional<Core::Error> reloadError;
    std::thread worker([&]() {
        auto reload = system->reloadCatalog(toUtf8(package.root));
        if (!reload)
        {
            reloadError = std::move(reload.error());
        }
    });
    worker.join();

    ASSERT_TRUE(reloadError.has_value());
    EXPECT_EQ(reloadError->code, AssetErrorCode::WrongOwnerThread);
    EXPECT_EQ(system->catalogRoot(), toUtf8(package.root));
    removePackage(package);
}

} // namespace
} // namespace Tina::Asset
