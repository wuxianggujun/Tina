#include "EditorWorkspaceState.hpp"
#include <tina/core/base/Types.hpp>

#include <tina/asset/AssetTypedViews.hpp>
#include <tina/asset/CatalogLoadOrder.hpp>
#include <array>
#include <chrono>
#include <set>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

// Initial Catalog preparation and later edits must include the same scene roots.
template <class Visit>
Core::Status visitPreviewReferences(std::span<const AssetFormat::World2DEntityDesc> entities, Visit visit)
{
    using Kind = AssetFormat::AssetKind;
    for (const auto& entity : entities) {
        if (entity.sprite) {
            if (auto s = visit(entity.sprite->spriteId, Kind::Sprite); !s) return s;
            if (auto s = visit(entity.sprite->normalTextureId, Kind::Texture2D); !s) return s;
            if (auto s = visit(entity.sprite->shaderId, Kind::Shader); !s) return s;
        }
        if (entity.spriteAnimation) {
            if (auto s = visit(entity.spriteAnimation->clipId, Kind::SpriteAnimationClip); !s) return s;
        }
        if (entity.resource) {
            if (const auto kind = AssetFormat::resourceAssetKindFor(entity.nodeKind)) {
                if (auto s = visit(entity.resource->assetId, *kind); !s) return s;
            }
        }
    }
    return Core::success();
}

// Composes a cooked SkinnedMesh's own bind pose into a Render skinned palette.
// Deriving it from the skeleton rather than writing identity matrices keeps this
// correct whatever convention the cook uses for inverseBindMatrices.
[[nodiscard]] Tina::Core::Result<std::vector<float>> composeBindPosePalette(
    const Tina::Asset::CookedAssetFile& meshFile){
    auto meshView = Tina::Asset::parseSkinnedMeshFromCooked(meshFile);
    if (!meshView) {
        return Tina::Core::failure(std::move(meshView.error()));
    }
    auto skeleton = Tina::Animation3D::Skeleton3D::Create(*meshView);
    if (!skeleton) {
        return Tina::Core::failure(std::move(skeleton.error()));
    }
    auto pose = Tina::Animation3D::Pose3D::Create(skeleton->jointCount());
    if (!pose) {
        return Tina::Core::failure(std::move(pose.error()));
    }
    if (auto status = skeleton->writeBindPose(*pose); !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    std::vector<float> palette;
    try {
        palette.resize(static_cast<Tina::Core::usize>(skeleton->jointCount()) *
                       Tina::Render::SkinnedMesh3DPaletteFloatsPerJoint);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "editor World3D preview skinned palette allocation failed");
    }
    if (auto status = skeleton->composeSkinningMatrices(*pose, palette); !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    return palette;
}

} // namespace

auto EditorWorkspaceState::findPreviewEntity(u32 stableEntityId) const noexcept -> Tina::Scene::EntityId{
    if (workspaceMode_ == WorkspaceMode::World3D) {
        const auto binding = std::find_if(
            preview3DBindings_.begin(), preview3DBindings_.end(),
            [stableEntityId](const World3DPreviewBinding& candidate) {
                return candidate.stableNodeId == stableEntityId;
            });
        return binding == preview3DBindings_.end() ? Tina::Scene::EntityId{}
                                                   : binding->entity;
    }
    const auto binding = std::find_if(
        previewBindings_.begin(), previewBindings_.end(),
        [stableEntityId](const Tina::Scene::World2DEntityBinding& candidate) {
            return candidate.stableEntityId == stableEntityId;
        });
    return binding == previewBindings_.end() ? Tina::Scene::EntityId{}
                                             : binding->entity;
}

auto EditorWorkspaceState::stableIdForPreviewEntity(
    Tina::Scene::EntityId entity) const noexcept -> u32{
    if (!entity.hasValue()) {
        return 0U;
    }
    if (workspaceMode_ == WorkspaceMode::World3D) {
        const auto binding = std::find_if(
            preview3DBindings_.begin(), preview3DBindings_.end(),
            [entity](const World3DPreviewBinding& candidate) {
                return candidate.entity == entity;
            });
        return binding == preview3DBindings_.end() ? 0U
                                                   : binding->stableNodeId;
    }
    const auto binding = std::find_if(
        previewBindings_.begin(), previewBindings_.end(),
        [entity](const Tina::Scene::World2DEntityBinding& candidate) {
            return candidate.entity == entity;
        });
    return binding == previewBindings_.end() ? 0U
                                             : binding->stableEntityId;
}

auto EditorWorkspaceState::findPreviewBinding(UI::UITreeViewItemKey hierarchyKey) const noexcept -> const Tina::Scene::World2DEntityBinding*{
    const u32 stableEntityId = stableEntityIdForHierarchyItem(hierarchyKey);
    const auto binding = std::find_if(
        previewBindings_.begin(), previewBindings_.end(),
        [stableEntityId](const Tina::Scene::World2DEntityBinding& candidate) {
            return candidate.stableEntityId == stableEntityId;
        });
    return binding == previewBindings_.end() ? nullptr : &*binding;
}

auto EditorWorkspaceState::resolvePreviewSprite(void* userData, Tina::Asset::AssetHandle asset,
                     Tina::Render::FrameResourceSink& sink) noexcept -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.spriteBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.spriteBindings_->internSpriteFrameResource(asset, sink);
}

auto EditorWorkspaceState::resolvePreviewTexture(void* userData, Tina::Asset::AssetHandle asset,
                      Tina::Render::FrameResourceSink& sink) noexcept -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.spriteBindings_.has_value() || !self.assetResources_.system.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    const Tina::Core::AssetId assetId = self.assetResources_.system->store().assetId(asset);
    if (!assetId.hasValue()) {
        return Tina::Render::FrameResourceRef{};
    }
    const auto resolver = self.spriteBindings_->texture2DFrameResourceResolver();
    auto resolution = resolver.resolve(resolver.userData, assetId, sink);
    if (!resolution) {
        return Tina::Core::failure(std::move(resolution.error()));
    }
    return resolution->has_value() ? resolution->value().resource
                                   : Tina::Render::FrameResourceRef{};
}

auto EditorWorkspaceState::resolvePreviewTileset(void* userData, Tina::Asset::AssetHandle asset,
                      Tina::Render::FrameResourceSink& sink) noexcept -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.spriteBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.spriteBindings_->internTilesetFrameResource(asset, sink);
}

auto EditorWorkspaceState::resolvePreviewMesh(void* userData, Tina::Asset::AssetHandle asset,
                   Tina::Render::FrameResourceSink& sink) noexcept -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.mesh3DBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.mesh3DBindings_->internMeshFrameResource(asset, sink);
}

auto EditorWorkspaceState::resolvePreviewSkinnedMesh(
    void* userData, Tina::Asset::AssetHandle asset,
    Tina::Render::FrameResourceSink& sink) noexcept
    -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.mesh3DBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.mesh3DBindings_->internSkinnedMeshFrameResource(asset, sink);
}

auto EditorWorkspaceState::resolvePreviewMaterial(void* userData, Tina::Asset::AssetHandle asset,
                       Tina::Render::FrameResourceSink& sink) noexcept -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.mesh3DBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.mesh3DBindings_->internMaterialFrameResource(asset, sink);
}

auto EditorWorkspaceState::resolvePreviewShader(void* userData, Tina::Asset::AssetHandle asset,
                     Tina::Render::FrameResourceSink& sink) noexcept -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.shaderBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.shaderBindings_->internShaderFrameResource(asset, sink);
}

auto EditorWorkspaceState::resolvePreviewShaderUniforms(
    void* userData, Tina::Asset::AssetHandle asset,
    Tina::Render::FrameResourceSink& sink) noexcept
    -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    if (!self.shaderBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.shaderBindings_->internShaderUniformFrameResource(asset, sink);
}

auto EditorWorkspaceState::previewMeshDefaultShaderAsset(
    Tina::Asset::AssetHandle mesh) const noexcept
    -> Tina::Core::Result<Tina::Asset::AssetHandle>{
    if (!mesh || !assetResources_.system.has_value()) {
        return Tina::Asset::AssetHandle{};
    }
    const Tina::Asset::CookedAssetFile* meshFile = assetResources_.system->tryGet(mesh);
    if (meshFile == nullptr) {
        return Tina::Asset::AssetHandle{};
    }
    auto overrideId = Tina::Asset::readMesh3DShaderOverride(*meshFile);
    if (!overrideId) {
        return Tina::Core::failure(std::move(overrideId.error()));
    }
    if (!overrideId->has_value()) {
        return Tina::Asset::AssetHandle{};
    }
    const Tina::Asset::AssetHandle shader =
        loadedAsset(**overrideId, Tina::AssetFormat::AssetKind::Shader);
    if (!shader) {
        // The cook pinned this Shader as a Required dependency, so a miss here is not
        // "the mesh names none": returning an empty handle would silently fall back to
        // the engine fragment for a mesh that asked for its own.
        return Tina::Core::failure(
            Tina::Asset::AssetErrorCode::CatalogEntryMismatch,
            "cooked mesh names a default Shader that is not a loaded Shader asset");
    }
    return shader;
}

auto EditorWorkspaceState::resolvePreviewMeshDefaultShader(
    void* userData, Tina::Asset::AssetHandle asset,
    Tina::Render::FrameResourceSink& sink) noexcept
    -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    auto shader = self.previewMeshDefaultShaderAsset(asset);
    if (!shader) {
        return Tina::Core::failure(std::move(shader.error()));
    }
    if (!*shader || !self.shaderBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.shaderBindings_->internShaderFrameResource(*shader, sink);
}

auto EditorWorkspaceState::resolvePreviewMeshDefaultShaderUniforms(
    void* userData, Tina::Asset::AssetHandle asset,
    Tina::Render::FrameResourceSink& sink) noexcept
    -> Tina::Core::Result<Tina::Render::FrameResourceRef>{
    auto& self = *static_cast<EditorWorkspaceState*>(userData);
    auto shader = self.previewMeshDefaultShaderAsset(asset);
    if (!shader) {
        return Tina::Core::failure(std::move(shader.error()));
    }
    if (!*shader || !self.shaderBindings_.has_value()) {
        return Tina::Render::FrameResourceRef{};
    }
    return self.shaderBindings_->internShaderUniformFrameResource(*shader, sink);
}

auto EditorWorkspaceState::resolvePreviewSkinnedPose(
    void* userData, Tina::Scene::EntityId entity) noexcept -> std::span<const float>{
    const auto& self = *static_cast<const EditorWorkspaceState*>(userData);
    if (self.playWorld3D_) return self.playWorld3D_->runtime.pose(entity);
    const auto pose = std::find_if(
        self.preview3DSkinnedPoses_.begin(), self.preview3DSkinnedPoses_.end(),
        [entity](const World3DPreviewSkinnedPose& candidate) {
            return candidate.entity == entity;
        });
    // An empty span fails extraction closed rather than uploading a garbage palette,
    // which is what an entity whose skeleton did not compose should do.
    return pose == self.preview3DSkinnedPoses_.end() ? std::span<const float>{}
                                                     : std::span<const float>{pose->palette};
}

auto EditorWorkspaceState::loadedAsset(Tina::Core::AssetId assetId, Tina::AssetFormat::AssetKind expectedKind) const noexcept -> Tina::Asset::AssetHandle{
    if (!assetResources_.system.has_value()) {
        return {};
    }
    const auto handle = assetResources_.system->find(assetId);
    if (!handle.has_value() || assetResources_.system->tryGet(*handle) == nullptr) {
        return {};
    }
    const Tina::AssetFormat::AssetKind actualKind =
        assetResources_.system->store().assetKind(*handle);
    if (actualKind != expectedKind &&
        !(expectedKind == Tina::AssetFormat::AssetKind::Sprite &&
          actualKind == Tina::AssetFormat::AssetKind::Texture2D)) {
        return {};
    }
    return *handle;
}

auto EditorWorkspaceState::containsHandle(std::span<const Tina::Asset::AssetHandle> handles,
                                         Tina::Asset::AssetHandle handle) noexcept -> bool{
    return std::find(handles.begin(), handles.end(), handle) != handles.end();
}

auto EditorWorkspaceState::preparePreviewAssetBindings() -> Tina::Core::Status{
    auto* device = device_;
    if (device == nullptr || !assetResources_.system.has_value() ||
        assetResources_.system->catalog() == nullptr) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "Tina Editor Catalog or RenderDevice is unavailable");
    }
    // The Sprite registry is reconciled below. A live Mesh or Shader registry
    // means its previous release failed. Never emplace over a live registry.
    if (mesh3DBindings_ || shaderBindings_ || previewAssetBindingsHaveActiveFrameBorrows()) {
        return Tina::Core::failure(
            Tina::Asset::AssetErrorCode::CatalogReloadBusy,
            "Preview binding rebuild requires the previous registries to be retired");
    }
    imageResolver_.clearCatalogTextureResolver();

    counters_.catalogAssetsLoaded = 0;
    counters_.catalogGpuTextures = 0;
    counters_.catalogGpuMeshes = 0;
    counters_.catalogSpriteBindings = 0;
    counters_.catalogMeshBindings = 0;
    counters_.catalogMaterialBindings = 0;
    counters_.catalogShaderBindings = 0;
    counters_.catalogUnresolvedReferences = 0;
    counters_.catalogResolved2DSprites = 0;
    counters_.catalogResolved3DMeshes = 0;
    counters_.previewOptionalCookedBytes = 0;
    previewResolvedSpriteCount_ = 0;
    previewResolvedMeshCount_ = 0;

    std::vector<Tina::AssetFormat::World2DEntityDesc> world2DStorage;
    auto world2D = document_.parseCurrentSnapshot(world2DStorage);
    if (!world2D) {
        return Tina::Core::failure(std::move(world2D.error()));
    }
    std::vector<Tina::AssetFormat::PrefabNodeView> world3DStorage;
    auto world3D = document3D_.parseCurrentPrefab(world3DStorage);
    if (!world3D) {
        return Tina::Core::failure(std::move(world3D.error()));
    }

    const Tina::Asset::CatalogSnapshot& catalog = *assetResources_.system->catalog();
    std::vector<PreviewAssetReference> references;
    std::set<std::pair<Core::AssetId, AssetFormat::AssetKind>> required;
    const auto appendReference = [&](Core::AssetId assetId, AssetFormat::AssetKind kind) {
        if (!assetId.hasValue()) {
            return;
        }
        const auto index = catalog.find(assetId);
        const auto entry = index ? catalog.entry(*index) : std::nullopt;
        if (entry && kind == AssetFormat::AssetKind::Sprite && entry->assetKind == AssetFormat::AssetKind::Texture2D) {
            kind = entry->assetKind;
        }
        if (!required.emplace(assetId, kind).second) return;
        if (!entry || entry->assetKind != kind) {
            ++counters_.catalogUnresolvedReferences;
            return;
        }
        references.push_back({.assetId = assetId, .kind = kind});
    };
    if (auto status = visitPreviewReferences(world2DStorage, [&](Core::AssetId id, AssetFormat::AssetKind kind) {
            appendReference(id, kind);
            return Core::success();
        }); !status) return status;
    if (!tileMapUsesPlaceholderTileset_) {
        appendReference(tileMapDocument_.tilesetId(), AssetFormat::AssetKind::Tileset);
    }
    if (!animationUsesPlaceholderSprite_) {
        for (u32 frameIndex = 0; frameIndex < spriteAnimationDocument_.frameCount(); ++frameIndex) {
            const auto frame = spriteAnimationDocument_.frameAt(frameIndex);
            if (!frame) {
                return Core::failure(Core::CoreErrorCode::Internal,
                                     "Animation frame disappeared while collecting Catalog references");
            }
            appendReference(frame->spriteId, AssetFormat::AssetKind::Sprite);
        }
    }
    // Material textures have a different GPU owner. Only the 2D closure needs
    // Sprite bindings before the first extraction.
    const auto scene2DCount = references.size();
    for (const auto& node : world3DStorage) {
        if (node.animation)
            appendReference(node.animation->clipId, Tina::AssetFormat::AssetKind::AnimationClip3D);
        if (!node.hasMesh) {
            continue;
        }
        appendReference(
            node.meshId,
            node.nodeKind == Tina::AssetFormat::PrefabNodeKind::SkinnedMesh3D
                ? Tina::AssetFormat::AssetKind::SkinnedMesh
                : Tina::AssetFormat::AssetKind::StaticMesh);
        appendReference(node.materialId, Tina::AssetFormat::AssetKind::Material);
    }

    // A non-empty request loads its non-deferred dependency closure, including
    // Prefab2D children and animation frames. An empty request loads the entire Catalog.
    std::vector<Core::AssetId> loadIds;
    loadIds.reserve(references.size());
    for (const auto& reference : references) loadIds.push_back(reference.assetId);
    if (!loadIds.empty()) {
        auto loaded = assetResources_.system->load(loadIds);
        if (!loaded) return Core::failure(std::move(loaded.error()));
        counters_.catalogAssetsLoaded = loaded->size();
    }
    if (auto status = preparePreviewThumbnails(std::span{loadIds}.first(scene2DCount)); !status) return status;

    std::vector<Tina::Asset::AssetHandle> meshAssets;
    std::vector<Tina::Asset::AssetHandle> materialAssets;
    std::vector<Tina::Asset::AssetHandle> materialTextureAssets;
    for (const PreviewAssetReference& reference : references) {
        if (reference.kind == Tina::AssetFormat::AssetKind::StaticMesh ||
            reference.kind == Tina::AssetFormat::AssetKind::SkinnedMesh) {
            const Tina::Asset::AssetHandle mesh = loadedAsset(reference.assetId, reference.kind);
            if (mesh && !containsHandle(meshAssets, mesh)) {
                meshAssets.push_back(mesh);
            }
        } else if (reference.kind == Tina::AssetFormat::AssetKind::Material) {
            const Tina::Asset::AssetHandle material = loadedAsset(reference.assetId, reference.kind);
            if (!material || containsHandle(materialAssets, material)) {
                continue;
            }
            materialAssets.push_back(material);
            const Tina::Asset::CookedAssetFile* file = assetResources_.system->tryGet(material);
            if (file == nullptr) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                           "Catalog Material payload is unavailable");
            }
            for (u32 dependencyIndex = 0;
                 dependencyIndex < file->header().dependencyCount;
                 ++dependencyIndex) {
                const auto dependency = file->dependency(dependencyIndex);
                if (!dependency.has_value() ||
                    dependency->expectedKind != Tina::AssetFormat::AssetKind::Texture2D) {
                    return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                               "Catalog Material has an invalid dependency");
                }
                const Tina::Asset::AssetHandle texture = loadedAsset(
                    dependency->assetId, Tina::AssetFormat::AssetKind::Texture2D);
                if (!texture) {
                    return Tina::Core::failure(
                        Tina::Core::CoreErrorCode::Internal,
                        "Catalog Material Texture2D dependency was not loaded");
                }
                if (!containsHandle(materialTextureAssets, texture)) {
                    materialTextureAssets.push_back(texture);
                }
            }
        }
    }
    if (!meshAssets.empty() || !materialAssets.empty()) {
        auto registry = Tina::Asset::Mesh3DBindingRegistry::Create(
            *assetResources_.system, *device,
            Tina::Asset::Mesh3DBindingRegistryConfig{
                .initialMeshReserve = meshAssets.size(),
                .initialMaterialReserve = materialAssets.size(),
                .initialTextureReserve = materialTextureAssets.size(),
                .memoryResource = &assetResources_.memory,
            });
        if (!registry) {
            return Tina::Core::failure(std::move(registry.error()));
        }
        mesh3DBindings_.emplace(std::move(*registry));
        for (const Tina::Asset::AssetHandle textureAsset : materialTextureAssets) {
            const Tina::Asset::CookedAssetFile* textureFile =
                assetResources_.system->tryGet(textureAsset);
            if (textureFile == nullptr) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "Catalog material Texture2D is unavailable");
            }
            auto texture = Tina::Asset::uploadTexture2DFromCooked(*device, *textureFile);
            if (!texture) {
                return Tina::Core::failure(std::move(texture.error()));
            }
            Tina::Render::GpuTextureId gpuTexture = *texture;
            auto textureCleanup = Tina::Core::makeScopeExit([device, &gpuTexture]() noexcept {
                if (gpuTexture) {
                    (void)device->destroyTexture2D(gpuTexture);
                }
            });
            if (auto status = mesh3DBindings_->registerMaterialTexture(textureAsset, gpuTexture);
                !status) {
                return status;
            }
            textureCleanup.release();
            ++counters_.catalogGpuTextures;
        }
        for (const Tina::Asset::AssetHandle meshAsset : meshAssets) {
            const Tina::Asset::CookedAssetFile* meshFile =
                assetResources_.system->tryGet(meshAsset);
            if (meshFile == nullptr) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                           "Catalog StaticMesh payload is unavailable");
            }
            const Tina::AssetFormat::AssetKind meshKind =
                assetResources_.system->store().assetKind(meshAsset);
            auto mesh = meshKind == Tina::AssetFormat::AssetKind::SkinnedMesh
                ? Tina::Asset::uploadSkinnedMeshFromCooked(*device, *meshFile)
                : Tina::Asset::uploadStaticMeshFromCooked(*device, *meshFile);
            if (!mesh) {
                return Tina::Core::failure(std::move(mesh.error()));
            }
            Tina::Render::GpuMeshId gpuMesh = *mesh;
            auto meshCleanup = Tina::Core::makeScopeExit([device, &gpuMesh]() noexcept {
                if (gpuMesh) {
                    (void)device->destroyGpuMesh(gpuMesh);
                }
            });
            auto binding = meshKind == Tina::AssetFormat::AssetKind::SkinnedMesh
                ? mesh3DBindings_->registerSkinnedMeshBinding(meshAsset, gpuMesh)
                : mesh3DBindings_->registerMeshBinding(meshAsset, gpuMesh);
            if (!binding) {
                return Tina::Core::failure(std::move(binding.error()));
            }
            meshCleanup.release();
            boundMeshAssets_.push_back(meshAsset);
            ++counters_.catalogGpuMeshes;
            ++counters_.catalogMeshBindings;
        }
        for (const Tina::Asset::AssetHandle materialAsset : materialAssets) {
            auto binding = mesh3DBindings_->registerMaterialBinding(materialAsset);
            if (!binding) {
                return Tina::Core::failure(std::move(binding.error()));
            }
            boundMaterialAssets_.push_back(materialAsset);
            ++counters_.catalogMaterialBindings;
        }
    }

    // A mesh default may already be registered by a 2D component.
    for (const Tina::Asset::AssetHandle meshAsset : boundMeshAssets_) {
        auto defaultShader = previewMeshDefaultShaderAsset(meshAsset);
        if (!defaultShader) {
            return Tina::Core::failure(std::move(defaultShader.error()));
        }
        if (*defaultShader) {
            if (auto status = bindPreviewShader(*defaultShader); !status) return status;
        }
    }

    counters_.catalogReady = true;
    counters_.projectCatalogConfigured = assetResources_.projectCatalogConfigured;
    counters_.testFixtureCatalog = assetResources_.testFixtureCatalog;
    counters_.catalogEntryCount = assetResources_.catalogEntryCount;
    return Tina::Core::success();
}

Core::Status EditorWorkspaceState::bindPreviewShader(Asset::AssetHandle asset)
{
    if (containsHandle(boundShaderAssets_, asset)) return Core::success();
    if (!shaderBindings_) {
        auto registry = Asset::ShaderBindingRegistry::Create(
            *assetResources_.system, *device_, {.memoryResource = &assetResources_.memory});
        if (!registry) return Core::failure(std::move(registry.error()));
        shaderBindings_.emplace(std::move(*registry));
    }
    const auto* file = assetResources_.system->tryGet(asset);
    if (!file) return Core::failure(Core::CoreErrorCode::Internal, "Catalog Shader payload is unavailable");
    auto shader = Asset::uploadShaderFromCooked(*device_, *file);
    if (!shader) return Core::failure(std::move(shader.error()));
    auto cleanup = Core::makeScopeExit([&]() noexcept {
        if (*shader) (void)device_->destroyShader(*shader);
    });
    auto binding = shaderBindings_->registerShaderBinding(asset, *shader);
    if (!binding) return Core::failure(std::move(binding.error()));
    cleanup.release();
    boundShaderAssets_.push_back(asset);
    ++counters_.catalogShaderBindings;
    return Core::success();
}

Core::Status EditorWorkspaceState::bindPreviewTexture(Asset::AssetHandle asset)
{
    if (!spriteBindings_) {
        auto registry = Asset::Sprite2DBindingRegistry::Create(
            *assetResources_.system, *device_, {.memoryResource = &assetResources_.memory});
        if (!registry) return Core::failure(std::move(registry.error()));
        spriteBindings_.emplace(std::move(*registry));
        imageResolver_.setCatalogTextureResolver(spriteBindings_->texture2DFrameResourceResolver());
    }
    const auto* file = assetResources_.system->tryGet(asset);
    if (!file) return Core::failure(Core::CoreErrorCode::Internal, "Catalog Texture2D payload is unavailable");
    auto texture = Asset::uploadTexture2DFromCooked(*device_, *file);
    if (!texture) return Core::failure(std::move(texture.error()));
    ++counters_.previewTextureUploads;
    auto cleanup = Core::makeScopeExit([&]() noexcept {
        if (*texture) (void)device_->destroyTexture2D(*texture);
    });
    auto binding = spriteBindings_->registerTextureBinding(asset, *texture);
    if (!binding) return Core::failure(std::move(binding.error()));
    cleanup.release();
    boundPreviewTextureIds_.push_back(assetResources_.system->store().assetId(asset));
    ++counters_.catalogGpuTextures;
    ++counters_.catalogSpriteBindings;
    return Core::success();
}

Asset::AssetHandle EditorWorkspaceState::resolvedPreviewSprite(Core::AssetId id) const noexcept
{
    const auto handle = loadedAsset(id, AssetFormat::AssetKind::Sprite);
    return handle && spriteBindings_ && spriteBindings_->resolveSprite(handle) != 0U
        ? handle : Asset::AssetHandle{};
}

Core::Status EditorWorkspaceState::bindPreviewEntry(u32 index)
{
    using Kind = AssetFormat::AssetKind;
    auto& state = previewStates_[index];
    if (state == PreviewState::Ready) return Core::success();
    const auto entry = assetResources_.system->catalog()->entry(index);
    const auto handle = loadedAsset(entry->assetId, entry->assetKind);
    if (!handle) {
        return Core::failure(Asset::AssetErrorCode::AssetNotReady, "Preview dependency was not loaded");
    }
    if (entry->assetKind == Kind::Texture2D) {
        if (auto status = bindPreviewTexture(handle); !status) return status;
    } else if (entry->assetKind == Kind::Shader) {
        if (auto status = bindPreviewShader(handle); !status) return status;
    } else if ((entry->assetKind == Kind::Sprite && (!spriteBindings_ || !spriteBindings_->resolveSprite(handle))) ||
               (entry->assetKind == Kind::Tileset && (!spriteBindings_ || !spriteBindings_->resolveTileset(handle)))) {
        return Core::failure(Asset::AssetErrorCode::AssetNotReady, "Preview atlas binding is unavailable");
    }
    if (state == PreviewState::Queued || state == PreviewState::Failed) {
        if (state == PreviewState::Failed) --counters_.previewThumbnails.failed;
        ++counters_.previewThumbnails.ready;
    }
    if (entry->assetKind == Kind::Texture2D || entry->assetKind == Kind::Sprite) projectAssetItemsDirty_ = true;
    state = PreviewState::Ready;
    return Core::success();
}

Core::Status EditorWorkspaceState::ensurePreviewAsset(Core::AssetId id, AssetFormat::AssetKind kind)
{
    using Kind = AssetFormat::AssetKind;
    if (!id || previewStates_.empty()) return Core::success();
    const auto& catalog = *assetResources_.system->catalog();
    const auto index = catalog.find(id);
    // Unresolved authoring references are filtered by the preview as before.
    if (!index || previewStates_[*index] == PreviewState::Ready) return Core::success();
    const auto actual = catalog.entry(*index)->assetKind;
    if (actual != kind && !(kind == Kind::Sprite && actual == Kind::Texture2D)) return Core::success();

    const std::span request{&id, 1U};
    auto order = Asset::computeCatalogLoadOrder(catalog, request, {&assetResources_.memory});
    if (!order) return Core::failure(std::move(order.error()));
    auto loaded = assetResources_.system->load(request);
    if (!loaded) return Core::failure(std::move(loaded.error()));
    counters_.catalogAssetsLoaded += loaded->size();
    for (const auto dependency : *order) {
        const bool queued = previewStates_[dependency] == PreviewState::Queued;
        if (auto status = bindPreviewEntry(dependency); !status) return status;
        if (queued) ++counters_.previewThumbnails.promoted;
    }
    return Core::success();
}

void EditorWorkspaceState::clearPreviewThumbnails() noexcept
{
    previewStates_.clear();
    previewThumbnails_.clear();
    previewThumbnailCursor_ = 0;
    previewThumbnailBindEnd_ = 0;
    previewThumbnailRetryEnd_ = 0;
}

bool EditorWorkspaceState::thumbnailFailed(Core::AssetId id) const noexcept
{
    if (previewStates_.empty()) return false;
    const auto index = assetResources_.system->catalog()->find(id);
    return index && previewStates_[*index] == PreviewState::Failed;
}

Core::Status EditorWorkspaceState::preparePreviewThumbnails(std::span<const Core::AssetId> scene2D)
{
    using Kind = AssetFormat::AssetKind;
    const auto& catalog = *assetResources_.system->catalog();
    clearPreviewThumbnails();
    previewStates_.resize(catalog.entryCount());
    std::pmr::vector<u32> required{&assetResources_.memory};
    if (!scene2D.empty()) {
        auto order = Asset::computeCatalogLoadOrder(catalog, scene2D, {&assetResources_.memory});
        if (!order) return Core::failure(std::move(order.error()));
        required = std::move(*order);
        for (const auto index : required) previewStates_[index] = PreviewState::Required;
    }

    // Select from metadata alone. Resident optional rows still cost budget,
    // while any number of Sprite regions can share one selected sheet.
    constexpr u64 budget = 128ULL * 1024ULL * 1024ULL;
    u64 remaining = budget;
    for (const auto kind : {Kind::Texture2D, Kind::Sprite}) {
        for (u32 index = 0; index < catalog.entryCount(); ++index) {
            if (previewStates_[index] != PreviewState::None) continue;
            const auto entry = catalog.entry(index);
            if (entry->assetKind != kind || entry->cookedFileBytes > remaining) continue;
            if (kind == Kind::Sprite) {
                const auto dep = catalog.dependency(index, 0);
                if (entry->dependencyCount != 1U || !dep || dep->expectedKind != Kind::Texture2D ||
                    dep->flags != AssetFormat::DependencyFlags::Required ||
                    previewStates_[dep->targetEntryIndex] == PreviewState::None) continue;
            }
            remaining -= entry->cookedFileBytes;
            previewStates_[index] = PreviewState::Queued;
            previewThumbnails_.push_back(index);
        }
    }
    counters_.previewOptionalCookedBytes = budget - remaining;

    if (spriteBindings_) {
        Core::usize kept = 0;
        for (const auto id : boundPreviewTextureIds_) {
            const auto handle = loadedAsset(id, Kind::Texture2D);
            // Catalog migration has already retired any removed generations.
            if (!handle || spriteBindings_->bindingKey(handle) == 0U) continue;
            if (const auto index = catalog.find(id); index && previewStates_[*index] != PreviewState::None) {
                previewStates_[*index] = PreviewState::Ready;
                boundPreviewTextureIds_[kept++] = id;
                ++counters_.previewTextureBindingHits;
                ++counters_.catalogGpuTextures;
                ++counters_.catalogSpriteBindings;
                continue;
            }
            if (auto status = spriteBindings_->retireTextureBinding(handle); !status) {
                (void)device_->drainGpuRetirements();
                (void)assetResources_.system->drainGpuRetirements();
                if (auto retry = spriteBindings_->retireTextureBinding(handle); !retry) return status;
            }
        }
        boundPreviewTextureIds_.resize(kept);
        imageResolver_.setCatalogTextureResolver(spriteBindings_->texture2DFrameResourceResolver());
        std::erase_if(previewThumbnails_, [this](u32 index) { return previewStates_[index] == PreviewState::Ready; });
    }
    for (const auto index : required) {
        if (auto status = bindPreviewEntry(index); !status) return status;
    }
    previewThumbnailPlanFrame_ = counters_.frameUpdates;
    counters_.previewThumbnails = {.queued = previewThumbnails_.size()};
    projectAssetItemsDirty_ = true;
    return Core::success();
}

void EditorWorkspaceState::failPreviewThumbnail(u32 index) noexcept
{
    previewStates_[index] = PreviewState::Failed;
    ++counters_.previewThumbnails.failed;
    projectAssetItemsDirty_ = true;
}

void EditorWorkspaceState::loadPreviewThumbnailBatch()
{
    using Kind = AssetFormat::AssetKind;
    using Clock = std::chrono::steady_clock;
    constexpr Core::usize maxItems = 16;
    constexpr u64 maxBytes = 4ULL * 1024ULL * 1024ULL;
    const auto& catalog = *assetResources_.system->catalog();
    const auto begin = previewThumbnailCursor_;
    const auto limit = begin < previewThumbnailRetryEnd_ ? 1U : maxItems;
    auto end = begin;
    u64 bytes = 0;
    u64 items = 0;
    std::array<Core::AssetId, maxItems> ids{};
    Core::usize count = 0;
    // Finish the texture pass before admitting Sprite rows. A failed sheet
    // must never re-enter the load plan as an implicit Sprite dependency.
    const auto kind = catalog.entry(previewThumbnails_[begin])->assetKind;
    for (; end < previewThumbnails_.size() && end - begin < limit; ++end) {
        const auto index = previewThumbnails_[end];
        if (previewStates_[index] != PreviewState::Queued) continue;
        const auto entry = catalog.entry(index);
        if (entry->assetKind != kind) break;
        if (kind == Kind::Sprite && previewStates_[catalog.dependency(index, 0)->targetEntryIndex] != PreviewState::Ready) {
            failPreviewThumbnail(index);
            continue;
        }
        // A single image larger than the frame budget still gets its own turn.
        if (items && (bytes >= maxBytes || entry->cookedFileBytes > maxBytes - bytes)) break;
        ++items;
        bytes += entry->cookedFileBytes;
        if (!assetResources_.system->find(entry->assetId)) ids[count++] = entry->assetId;
    }
    if (items == 0U) {
        previewThumbnailCursor_ = end;
        return;
    }
    auto& stats = counters_.previewThumbnails;
    stats.maxBatchItems = (std::max)(stats.maxBatchItems, items);
    stats.maxBatchBytes = (std::max)(stats.maxBatchBytes, bytes);

    if (count != 0U) {
        const auto start = Clock::now();
        auto loaded = assetResources_.system->load(std::span{ids}.first(count));
        recordEditorFrameTiming(stats.loadTiming, std::chrono::duration<double>(Clock::now() - start).count());
        if (!loaded) {
            // AssetSystem rolled back the batch. Isolate failures in later
            // frames, with no additional reads in this one.
            if (end - begin > 1U) {
                previewThumbnailRetryEnd_ = end;
            } else {
                failPreviewThumbnail(previewThumbnails_[begin]);
                previewThumbnailCursor_ = end;
            }
            return;
        }
        counters_.catalogAssetsLoaded += loaded->size();
    }
    previewThumbnailBindEnd_ = end;
}

void EditorWorkspaceState::advancePreviewThumbnails()
{
    if (previewThumbnailCursor_ >= previewThumbnails_.size() || counters_.frameUpdates <= previewThumbnailPlanFrame_ ||
        catalogPreviewBlocked()) return;

    using Clock = std::chrono::steady_clock;
    using Seconds = std::chrono::duration<double>;
    const auto frameStart = Clock::now();
    const auto deadline = frameStart + PreviewThumbnailTimeBudget;
    auto& stats = counters_.previewThumbnails;
    if (stats.frames++ == 0U) stats.firstFrame = counters_.frameUpdates;
    stats.lastFrame = counters_.frameUpdates;

    const bool newBatch = previewThumbnailCursor_ >= previewThumbnailBindEnd_;
    if (newBatch) loadPreviewThumbnailBatch();

    // Both a load and a single device upload are indivisible. A resumed batch
    // always gets at least one bind, even if this thread was descheduled.
    const auto bindStart = Clock::now();
    bool bound = false;
    while (previewThumbnailCursor_ < previewThumbnailBindEnd_) {
        const auto index = previewThumbnails_[previewThumbnailCursor_];
        if (previewStates_[index] != PreviewState::Queued) {
            // An edit may have promoted this entry while the batch was paused.
            ++previewThumbnailCursor_;
            continue;
        }
        const auto itemStart = Clock::now();
        if ((newBatch || bound) && itemStart >= deadline) {
            if (bound) ++stats.yieldsDuringBind;
            else ++stats.yieldsBeforeBind;
            break;
        }
        if (!bindPreviewEntry(index)) failPreviewThumbnail(index);
        const double seconds = Seconds(Clock::now() - itemStart).count();
        if (seconds > stats.bindItemTiming.maximumSeconds) {
            stats.slowestBindBytes = assetResources_.system->catalog()->entry(index)->cookedFileBytes;
        }
        recordEditorFrameTiming(stats.bindItemTiming, seconds);
        bound = true;
        ++previewThumbnailCursor_;
    }
    const auto end = Clock::now();
    if (bound) recordEditorFrameTiming(stats.bindTiming, Seconds(end - bindStart).count());
    recordEditorFrameTiming(stats.frameTiming, Seconds(end - frameStart).count());
}

auto EditorWorkspaceState::previewAssetBindingsHaveActiveFrameBorrows() const noexcept -> bool{
    return (mesh3DBindings_.has_value() &&
            mesh3DBindings_->hasActiveFrameBorrows()) ||
           (spriteBindings_.has_value() &&
            spriteBindings_->hasActiveFrameBorrows()) ||
           (shaderBindings_.has_value() &&
            shaderBindings_->hasActiveFrameBorrows());
}

auto EditorWorkspaceState::releasePreviewAssetBindings(PreviewRelease mode) noexcept
    -> Tina::Core::Status{
    clearPreviewThumbnails();
    fxPreview_.reset();
    queuedAudioPreview_.reset();
    if (auto status = stopAudioPreview(); !status) return status;
    audioInspectorInfo_ = {};
    if (auto status = releasePlayWorld2D(); !status) return status;
    if (auto status = releasePlayWorld3D(); !status) return status;
    releasePlayAnimators();
    previewWorld_.reset();
    previewTileMap_.reset();
    previewTileMapLayerIds_.clear();
    previewTilesetAsset_ = {};

    std::optional<Tina::Core::Error> firstFailure;
    if (shaderBindings_.has_value()) {
        if (auto status = shaderBindings_->retireAllShaderBindings(); !status) {
            firstFailure.emplace(std::move(status.error()));
        } else {
            shaderBindings_.reset();
        }
    }
    if (mesh3DBindings_.has_value()) {
        if (auto status = mesh3DBindings_->retireAllBindings(); !status) {
            if (!firstFailure.has_value()) {
                firstFailure.emplace(std::move(status.error()));
            }
        } else {
            mesh3DBindings_.reset();
        }
    }
    imageResolver_.clearCatalogTextureResolver();
    if (spriteBindings_) {
        auto status = mode == PreviewRelease::All
            ? spriteBindings_->retireAllTextureBindings()
            : spriteBindings_->drainPendingRetirements();
        if (!status) {
            if (!firstFailure.has_value()) {
                firstFailure.emplace(std::move(status.error()));
            }
        } else if (mode == PreviewRelease::All) {
            spriteBindings_.reset();
            boundPreviewTextureIds_.clear();
        }
    }
    boundMeshAssets_.clear();
    boundMaterialAssets_.clear();
    boundShaderAssets_.clear();
    if (firstFailure.has_value()) {
        return Tina::Core::failure(std::move(*firstFailure));
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::releasePreviewAssetBindingsDraining(PreviewRelease mode) noexcept
    -> Tina::Core::Status{
    auto released = releasePreviewAssetBindings(mode);
    if (released) {
        return Tina::Core::success();
    }
    Tina::Core::Error firstFailure = std::move(released.error());
    if (device_ != nullptr) {
        (void)device_->drainGpuRetirements();
    }
    if (assetResources_.system.has_value()) {
        (void)assetResources_.system->drainGpuRetirements();
    }
    if (auto retry = releasePreviewAssetBindings(mode); retry) {
        return Tina::Core::success();
    }
    return Tina::Core::failure(std::move(firstFailure));
}

auto EditorWorkspaceState::validateRuntimePreview() -> Tina::Core::Status{
    if (workspaceMode_ == WorkspaceMode::World3D) {
        return validateWorld3DRuntimePreview();
    }
    if (auto status = releasePlayWorld3D(); !status) return status;
    counters_.runtimePreviewValid = false;
    std::vector<Tina::AssetFormat::World2DEntityDesc> storage;
    auto snapshot = playSessionActive()
                        ? Tina::AssetFormat::parseWorld2DSnapshot(
                              playSession_->canonicalBytes(), storage)
                        : document_.parseCurrentSnapshot(storage);
    if (!snapshot) {
        return Tina::Core::failure(std::move(snapshot.error()));
    }
    // Bind the authored references before the animation preview temporarily
    // overrides a sprite. Edits may refer to queued or over-budget assets.
    if (auto status = visitPreviewReferences(storage, [this](Core::AssetId id, AssetFormat::AssetKind kind) {
            return ensurePreviewAsset(id, kind);
        }); !status) return status;
    Tina::Asset::AssetHandle tilesetAsset{};
    if (!tileMapUsesPlaceholderTileset_) {
        const auto id = tileMapDocument_.tilesetId();
        if (auto status = ensurePreviewAsset(id, AssetFormat::AssetKind::Tileset); !status) return status;
        tilesetAsset = loadedAsset(id, AssetFormat::AssetKind::Tileset);
    }
    Core::AssetId animationSpriteId{};
    if (!animationUsesPlaceholderSprite_) {
        const auto frame = spriteAnimationDocument_.frameAt(animationPreview_.selectedFrameIndex());
        if (!frame) {
            return Core::failure(Core::CoreErrorCode::Internal,
                                 "Animation preview selected frame is invalid");
        }
        animationSpriteId = frame->spriteId;
        if (auto status = ensurePreviewAsset(animationSpriteId, AssetFormat::AssetKind::Sprite); !status) return status;
    }
    animationPreview_.setPreviewAvailable(animationSpriteId && resolvedPreviewSprite(animationSpriteId));
    if (animationPreview_.previewAvailable()) {
        const u32 selectedStableId = stableEntityIdForHierarchyItem(selectionKey_);
        // Explicitly authored SpriteAnimation2D bindings win over the
        // selection/first-sprite preview heuristics.
        auto animationTarget = std::find_if(
            storage.begin(), storage.end(), [](const auto& entity) {
                return entity.spriteAnimation.has_value() &&
                       entity.spriteAnimation->autoPlay &&
                       entity.sprite.has_value();
            });
        if (animationTarget == storage.end()) {
            animationTarget = std::find_if(
                storage.begin(), storage.end(), [selectedStableId](const auto& entity) {
                    return entity.stableEntityId == selectedStableId &&
                           entity.sprite.has_value();
                });
        }
        if (animationTarget == storage.end()) {
            animationTarget = std::find_if(
                storage.begin(), storage.end(), [](const auto& entity) {
                    return entity.sprite.has_value();
                });
        }
        if (animationTarget != storage.end()) {
            animationTarget->sprite->spriteId = animationSpriteId;
        }
    }
    u64 resolvedSpriteCount = 0;
    for (auto& entity : storage) {
        if (!entity.sprite.has_value()) {
            continue;
        }
        const auto sprite = resolvedPreviewSprite(entity.sprite->spriteId);
        const Tina::Asset::AssetHandle normalTexture = loadedAsset(
            entity.sprite->normalTextureId, Tina::AssetFormat::AssetKind::Texture2D);
        const Tina::Asset::AssetHandle shader = loadedAsset(
            entity.sprite->shaderId, Tina::AssetFormat::AssetKind::Shader);
        const bool normalResolved = !entity.sprite->normalTextureId.hasValue() ||
                                    (normalTexture && spriteBindings_.has_value() &&
                                     spriteBindings_->bindingKey(normalTexture) != 0);
        // An authored Shader the Catalog cannot bind must filter the sprite the same way an
        // unbindable normal map does. Keeping it would fail the whole extraction closed, and
        // the Editor would show nothing instead of the one broken node.
        const bool shaderResolved = !entity.sprite->shaderId.hasValue() ||
                                    (shader && containsHandle(boundShaderAssets_, shader));
        if (!sprite || !normalResolved || !shaderResolved) {
            entity.sprite.reset();
            // The animation binding targets the sprite; filtering the sprite
            // from the preview must also filter its binding.
            entity.spriteAnimation.reset();
            entity.nodeKind = Tina::AssetFormat::World2DNodeKind::Node2D;
            continue;
        }
        if (entity.spriteAnimation.has_value() &&
            !loadedAsset(entity.spriteAnimation->clipId,
                         Tina::AssetFormat::AssetKind::SpriteAnimationClip)) {
            entity.spriteAnimation.reset();
            entity.nodeKind = Tina::AssetFormat::World2DNodeKind::Sprite2D;
        }
        ++resolvedSpriteCount;
    }
    const Tina::AssetFormat::World2DSnapshotView previewSnapshot{
        .schemaVersion = snapshot->schemaVersion,
        .entities = storage,
        .gameplaySchema = snapshot->gameplaySchema,
        .gameplayVersion = snapshot->gameplayVersion,
        .gameplayBytes = snapshot->gameplayBytes,
    };
    auto world = Tina::Scene::World::Create({.initialEntityReserve = storage.size() + 1U});
    if (!world) {
        return Tina::Core::failure(std::move(world.error()));
    }
    auto bindings = Tina::Scene::instantiateWorld2DSnapshot(
        *world, previewSnapshot,
        Tina::Scene::World2DSnapshotAssetResolver{
            .resolveSprite = [this](Tina::Core::AssetId assetId) {
                return loadedAsset(assetId, Tina::AssetFormat::AssetKind::Sprite);
            },
            .resolveTexture = [this](Tina::Core::AssetId assetId) {
                return loadedAsset(assetId, Tina::AssetFormat::AssetKind::Texture2D);
            },
            .resolveShader = [this](Tina::Core::AssetId assetId) {
                return loadedAsset(assetId, Tina::AssetFormat::AssetKind::Shader);
            },
            .resolveAnimationClip = [this](Tina::Core::AssetId assetId) {
                return loadedAsset(assetId,
                                   Tina::AssetFormat::AssetKind::SpriteAnimationClip);
            },
            .resolvePrefab2D = [this](Tina::Core::AssetId assetId)
                -> Tina::Core::Result<std::vector<Tina::AssetFormat::World2DEntityDesc>> {
                const Tina::Asset::CookedAssetFile* file = assetResources_.system.has_value()
                    ? assetResources_.system->tryGet(
                          loadedAsset(assetId, Tina::AssetFormat::AssetKind::Prefab2D))
                    : nullptr;
                if (file == nullptr) {
                    return Tina::Core::failure(
                        Tina::Core::CoreErrorCode::NotFound,
                        "Prefab2D asset is not resident for preview expansion");
                }
                auto parsed = Tina::Asset::parsePrefab2DFromCooked(*file);
                if (!parsed) {
                    return Tina::Core::failure(std::move(parsed.error()));
                }
                return std::move(parsed->entities);
            },
        });
    if (!bindings) {
        return Tina::Core::failure(std::move(bindings.error()));
    }
    if (bindings->size() != previewSnapshot.entities.size() ||
        world->entityCount() < previewSnapshot.entities.size()) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor runtime preview entity count mismatch");
    }
    Tina::Scene::Camera2D editorCameraComponent{};
    Tina::Math::Vec3 editorCameraPosition{};
    Tina::Math::Quaternion editorCameraRotation{};
    bool cameraPoseSelected = false;
    bool activeCameraPoseSelected = false;
    bool selectedCameraPreview = false;
    const u32 selectedStableIdForCamera = cameraPreviewTargetStableId();
    for (const auto& binding : *bindings) {
        const Tina::Scene::Camera2D* authoredCamera =
            world->camera2D(binding.entity);
        if (authoredCamera == nullptr) {
            continue;
        }
        const Tina::Scene::WorldTransform* authoredTransform =
            world->worldTransform(binding.entity);
        const bool selectedCamera =
            selectedStableIdForCamera != 0U &&
            binding.stableEntityId == selectedStableIdForCamera;
        if (authoredTransform != nullptr &&
            (selectedCamera ||
             (!selectedCameraPreview &&
              (!cameraPoseSelected ||
               (authoredCamera->active && !activeCameraPoseSelected))))) {
            editorCameraComponent = *authoredCamera;
            editorCameraPosition = authoredTransform->position;
            editorCameraRotation = authoredTransform->rotation;
            cameraPoseSelected = true;
            activeCameraPoseSelected = authoredCamera->active;
            selectedCameraPreview = selectedCameraPreview || selectedCamera;
        }
        Tina::Scene::Camera2D disabledCamera = *authoredCamera;
        disabledCamera.active = false;
        if (auto status = world->setCamera2D(binding.entity, disabledCamera); !status) {
            return status;
        }
    }
    auto editorCamera = world->createEntity({
        .position = editorCameraPosition,
        .rotation = editorCameraRotation,
    });
    if (!editorCamera) {
        return Tina::Core::failure(std::move(editorCamera.error()));
    }
    editorCameraComponent.active = true;
    editorCameraComponent.normalizedViewport = viewportNormalized_.value_or(
        Tina::Render::RenderNormalizedViewport{});
    if (auto status = world->setCamera2D(*editorCamera, editorCameraComponent);
        !status) {
        return status;
    }
    cameraPreviewActive_ = selectedCameraPreview;
    observedCameraPreviewStableId_ =
        selectedCameraPreview ? selectedStableIdForCamera : 0U;
    if (auto status = world->updateWorldTransforms(); !status) {
        return status;
    }
    const u32 selectedStableId = stableEntityIdForHierarchyItem(selectionKey_);
    auto probe = std::find_if(
        bindings->begin(), bindings->end(), [selectedStableId](const auto& binding) {
            return binding.stableEntityId == selectedStableId;
        });
    if (probe == bindings->end() && !bindings->empty()) {
        probe = bindings->begin();
    }
    const Tina::Scene::LocalTransform* probeTransform =
        probe != bindings->end() ? world->localTransform(probe->entity) : nullptr;

    if (tileRegion_.revision != tileMapDocument_.revision()) {
        // Undo, redo or an external edit invalidates the coordinates targeted
        // by the last gesture. A successful region edit selects its target later.
        tileRegion_.cancelSelection();
        tileRegion_.revision = tileMapDocument_.revision();
    }
    counters_.tileMapDocumentRevision = tileMapDocument_.revision();
    counters_.tileMapLayerCount = tileMapDocument_.layerCount();
    counters_.tileMapChunkCount = tileMapDocument_.chunkCount();
    counters_.tileMapAuthoredCells = tileMapDocument_.nonEmptyCellCount();
    auto tileMapRoot = Tina::AssetFormat::parseTileMapPayload(
        tileMapDocument_.rootPayloadBytes());
    if (!tileMapRoot) {
        return Tina::Core::failure(std::move(tileMapRoot.error()));
    }
    tileMapWidthCells_ = tileMapRoot->widthCells;
    tileMapHeightCells_ = tileMapRoot->heightCells;
    tileMapChunkSizeCells_ = tileMapRoot->chunkSizeCells;
    counters_.tileMapCookArtifacts = 0;
    counters_.tileMapCookPreviewBytes = 0;
    auto cookPreview = tileMapDocument_.cookPreview();
    if (!cookPreview) {
        return Tina::Core::failure(std::move(cookPreview.error()));
    }
    counters_.tileMapCookArtifacts = cookPreview->artifacts.size();
    for (const auto& artifact : cookPreview->artifacts) {
        counters_.tileMapCookPreviewBytes += artifact.cookedBytes.size();
    }
    auto animationCookPreview = spriteAnimationDocument_.cookPreview();
    if (!animationCookPreview) {
        return Tina::Core::failure(std::move(animationCookPreview.error()));
    }
    counters_.animationDocumentRevision = spriteAnimationDocument_.revision();
    counters_.animationFrameCount = spriteAnimationDocument_.frameCount();
    counters_.animationCookPreviewBytes = animationCookPreview->cookedBytes.size();
    counters_.animationPreviewFrameIndex = animationPreview_.selectedFrameIndex();

    previewTileMap_.reset();
    previewTileMapLayerIds_.clear();
    previewTilesetAsset_ = {};
    // The layer is an authoring property, even when no Tileset is resident.
    // Undoing Add Layer must not leave the brush writing to a retired id.
    previewTileMapLayerIds_.reserve(tileMapRoot->layerCount);
    for (Core::u16 i = 0; i < tileMapRoot->layerCount; ++i) {
        const auto layer = tileMapRoot->layerAt(i);
        if (layer && layer->kind == AssetFormat::TileMapLayerKind::Tile) {
            previewTileMapLayerIds_.push_back(layer->stableLayerId);
        }
    }
    if (std::ranges::find(previewTileMapLayerIds_, activeTileMapLayerId_) == previewTileMapLayerIds_.end()) {
        activeTileMapLayerId_ = previewTileMapLayerIds_.empty() ? 0U : previewTileMapLayerIds_.front();
        lastPaintedTile_.reset();
        tileRegion_.cancelSelection();
    }
    if (tilesetAsset && spriteBindings_ && spriteBindings_->resolveTileset(tilesetAsset) != 0U &&
        assetResources_.system.has_value()) {
        const Tina::Asset::CookedAssetFile* tilesetFile =
            assetResources_.system->tryGet(tilesetAsset);
        if (tilesetFile == nullptr) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                       "Catalog Tileset payload is unavailable");
        }
        auto tileSet = Tina::AssetFormat::parseTilesetPayload(tilesetFile->payload());
        if (!tileSet) {
            return Tina::Core::failure(std::move(tileSet.error()));
        }
        auto map = Tina::Asset::TileMapInstance::Create(
            *tileMapRoot, *tileSet, tileMapDocument_.tileMapId(),
            tileMapDocument_.tilesetId(),
            Tina::Asset::TileMapInstanceConfig{
                .residentChunkCapacity =
                    (std::max)(Tina::Core::usize{1}, tileMapDocument_.chunkCount()),
                .memoryResource = &assetResources_.memory,
            });
        if (!map) {
            return Tina::Core::failure(std::move(map.error()));
        }
        for (Tina::Core::usize chunkIndex = 0;
             chunkIndex < tileMapDocument_.chunkCount(); ++chunkIndex) {
            const auto chunkPayload = tileMapDocument_.chunkPayloadAt(chunkIndex);
            if (!chunkPayload) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "TileMap authoring chunk view disappeared during preview build");
            }
            auto chunk = Tina::AssetFormat::parseTileMapChunkPayload(
                chunkPayload->payloadBytes);
            if (!chunk) {
                return Tina::Core::failure(std::move(chunk.error()));
            }
            if (auto status = map->attachChunk(
                    chunkPayload->assetId, *chunk,
                    static_cast<u64>(chunkIndex + 1U)); !status) {
                return status;
            }
        }
        previewTileMap_.emplace(std::move(*map));
        previewTilesetAsset_ = tilesetAsset;
    }

    ++counters_.runtimePreviewInstantiations;
    counters_.documentRevision = document_.revision();
    counters_.documentEntityCount = document_.entityCount();
    counters_.documentUndoDepth = document_.undoDepth();
    counters_.documentRedoDepth = document_.redoDepth();
    counters_.cookPreviewBytes = playSessionActive()
                                     ? playSession_->canonicalBytes().size()
                                     : document_.snapshotBytes().size();
    counters_.selectedTransformPositionX = 0.0F;
    counters_.selectedTransformPositionY = 0.0F;
    counters_.selectedTransformPositionZ = 0.0F;
    counters_.selectedTransformRotationXDegrees = 0.0F;
    counters_.selectedTransformRotationYDegrees = 0.0F;
    counters_.selectedTransformRotationZDegrees = 0.0F;
    counters_.selectedTransformScaleX = 1.0F;
    counters_.selectedTransformScaleY = 1.0F;
    counters_.selectedTransformScaleZ = 1.0F;
    if (probeTransform != nullptr) {
        counters_.selectedTransformPositionX = probeTransform->position.x;
        counters_.selectedTransformPositionY = probeTransform->position.y;
        counters_.selectedTransformPositionZ = probeTransform->position.z;
        const EulerDegrees probeRotation = eulerDegreesFromQuaternion(
            probeTransform->rotation.x, probeTransform->rotation.y,
            probeTransform->rotation.z, probeTransform->rotation.w);
        counters_.selectedTransformRotationXDegrees = probeRotation.x;
        counters_.selectedTransformRotationYDegrees = probeRotation.y;
        counters_.selectedTransformRotationZDegrees = probeRotation.z;
        counters_.selectedTransformScaleX = probeTransform->scale.x;
        counters_.selectedTransformScaleY = probeTransform->scale.y;
        counters_.selectedTransformScaleZ = probeTransform->scale.z;
    }
    if (playSessionActive()) {
        if (auto status = world->updateWorldTransforms(); !status) return status;
        if (auto status = buildPlayWorld2D(*world); !status) return status;
    } else if (auto status = releasePlayWorld2D(); !status) return status;
    previewWorld_.emplace(std::move(*world));
    previewBindings_ = std::move(*bindings);
    previewCamera2D_ = *editorCamera;
    preview3DBindings_.clear();
    preview3DSkinnedPoses_.clear();
    previewCamera3D_ = {};
    if (auto status = initializeOrApplyViewportNavigation(); !status) {
        return status;
    }
    if (auto status = applyCameraPreviewNavigation(); !status) {
        return status;
    }
    previewRevision_ = playSessionActive()
                           ? playSession_->snapshot().sourceDocumentRevision
                           : document_.revision();
    previewResolvedSpriteCount_ = resolvedSpriteCount;
    counters_.catalogResolved2DSprites = resolvedSpriteCount;
    counters_.world2DWorkspaceReady = true;
    counters_.runtimePreviewValid = true;
    // The world was just replaced, so any previous animators point at dead
    // entities. Rebuild them while playing; editing keeps none.
    if (playSessionActive()) {
        if (auto status = rebuildPlayAnimators(); !status) {
            return status;
        }
    } else {
        releasePlayAnimators();
        counters_.playAnimatorCount = 0U;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::cameraPreviewTargetStableId() const noexcept -> u32{
    if (!cameraPreviewEnabled_ || workspaceMode_ != WorkspaceMode::World2D) {
        return 0U;
    }
    const u32 selectedStableId = stableEntityIdForHierarchyItem(selectionKey_);
    const EditorHierarchyRow* row = hierarchyRow(selectedStableId);
    if (row == nullptr) {
        return 0U;
    }
    const auto registry = Tina::Editor::world2DNodeTemplateRegistry();
    const auto cameraIndex =
        static_cast<Tina::Core::usize>(Tina::Editor::World2DNodeTemplate::Camera2D);
    if (cameraIndex >= registry.size() || row->kindName != registry[cameraIndex].displayName) {
        return 0U;
    }
    return selectedStableId;
}

auto EditorWorkspaceState::syncCameraPreviewToSelection() -> Tina::Core::Status{
    if (workspaceMode_ != WorkspaceMode::World2D) {
        return Tina::Core::success();
    }
    const u32 desired = cameraPreviewTargetStableId();
    if (desired == observedCameraPreviewStableId_ &&
        cameraPreviewActive_ == (desired != 0U)) {
        return Tina::Core::success();
    }
    return validateRuntimePreview();
}

auto EditorWorkspaceState::validateWorld3DRuntimePreview() -> Tina::Core::Status
try {
    cameraPreviewActive_ = false;
    observedCameraPreviewStableId_ = 0U;
    if (cameraPreviewNavigationRestore_.has_value()) {
        viewport2DSessionState_ = *cameraPreviewNavigationRestore_;
        if (viewportNavigation_.has_value()) {
            if (auto status = viewportNavigation_->set2DView(
                    *cameraPreviewNavigationRestore_);
                !status) {
                return status;
            }
        }
        cameraPreviewNavigationRestore_.reset();
    }
    counters_.runtimePreviewValid = false;
    std::vector<Tina::AssetFormat::PrefabNodeView> nodeStorage;
    auto prefab = playSessionActive()
                      ? Tina::AssetFormat::parsePrefabPayload(
                            playSession_->canonicalBytes(), nodeStorage)
                      : document3D_.parseCurrentPrefab(nodeStorage);
    if (!prefab) {
        return Tina::Core::failure(std::move(prefab.error()));
    }
    std::vector<Tina::Render::Mesh3DAlphaMode> nodeAlphaModes;
    std::vector<Tina::AssetFormat::MaterialPayloadView> nodeMaterials;
    try {
        nodeAlphaModes.resize(nodeStorage.size(), Tina::Render::Mesh3DAlphaMode::Opaque);
        nodeMaterials.resize(nodeStorage.size());
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "editor World3D preview alpha mode allocation failed");
    }
    u64 resolvedMeshCount = 0;
    for (Tina::Core::usize index = 0; index < nodeStorage.size(); ++index) {
        auto& node = nodeStorage[index];
        if (!node.hasMesh) {
            continue;
        }
        const Tina::Asset::AssetHandle mesh = loadedAsset(
            node.meshId,
            node.nodeKind == Tina::AssetFormat::PrefabNodeKind::SkinnedMesh3D
                ? Tina::AssetFormat::AssetKind::SkinnedMesh
                : Tina::AssetFormat::AssetKind::StaticMesh);
        const Tina::Asset::AssetHandle material = loadedAsset(
            node.materialId, Tina::AssetFormat::AssetKind::Material);
        if (!mesh || !material || !containsHandle(boundMeshAssets_, mesh) ||
            !containsHandle(boundMaterialAssets_, material)) {
            if (playSessionActive())
                return Tina::Core::failure(Tina::Asset::AssetErrorCode::AssetNotReady,
                                           "World3D Play requires every authored mesh and material to be resident");
            node.hasMesh = false;
            node.hasMaterial = false;
            node.meshId = {};
            node.materialId = {};
            node.nodeKind = Tina::AssetFormat::PrefabNodeKind::Node3D;
            node.animation.reset();
            continue;
        }
        const Tina::Asset::CookedAssetFile* materialFile =
            assetResources_.system->tryGet(material);
        if (materialFile == nullptr) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                       "editor World3D preview Material is not resident");
        }
        auto materialView = Tina::Asset::parseMaterialFromCooked(*materialFile);
        if (!materialView) {
            return Tina::Core::failure(std::move(materialView.error()));
        }
        nodeMaterials[index] = *materialView;
        switch (materialView->alphaMode) {
        case Tina::AssetFormat::MaterialAlphaMode::Opaque:
            nodeAlphaModes[index] = Tina::Render::Mesh3DAlphaMode::Opaque;
            break;
        case Tina::AssetFormat::MaterialAlphaMode::Blend:
            nodeAlphaModes[index] = Tina::Render::Mesh3DAlphaMode::Blend;
            break;
        case Tina::AssetFormat::MaterialAlphaMode::Mask:
            nodeAlphaModes[index] = Tina::Render::Mesh3DAlphaMode::Mask;
            break;
        default:
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "editor preview material alpha mode is invalid");
        }
        ++resolvedMeshCount;
    }

    // Editing uses the editor camera; Play preserves the authored game camera.
    for (auto& node : nodeStorage) {
        if (node.nodeKind != Tina::AssetFormat::PrefabNodeKind::Camera3D ||
            !node.camera.has_value()) {
            continue;
        }
        if (!playSessionActive()) node.camera->active = false;
    }
    if (playSessionActive() && std::count_if(nodeStorage.begin(), nodeStorage.end(), [](const auto& node) {
            return node.camera && node.camera->active;
        }) != 1)
        return Tina::Core::failure(Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                                   "World3D Play requires exactly one active Camera3D");
    auto world = Tina::Scene::World::Create({.initialEntityReserve = nodeStorage.size() + 1U});
    if (!world) {
        return Tina::Core::failure(std::move(world.error()));
    }
    auto entities = Tina::Scene::instantiatePrefab(
        *world, *prefab,
        Tina::Scene::PrefabMeshBinding{
            .localBounds = {.radius = 1.75F},
            .resolveMesh = [this, &nodeStorage](Tina::Core::AssetId assetId) {
                const auto node = std::find_if(
                    nodeStorage.begin(), nodeStorage.end(),
                    [assetId](const auto& candidate) {
                        return candidate.hasMesh && candidate.meshId == assetId;
                    });
                if (node == nodeStorage.end()) {
                    return Tina::Asset::AssetHandle{};
                }
                return loadedAsset(
                    assetId,
                    node->nodeKind ==
                            Tina::AssetFormat::PrefabNodeKind::SkinnedMesh3D
                        ? Tina::AssetFormat::AssetKind::SkinnedMesh
                        : Tina::AssetFormat::AssetKind::StaticMesh);
            },
            .resolveMaterial = [this](Tina::Core::AssetId assetId) {
                return loadedAsset(assetId, Tina::AssetFormat::AssetKind::Material);
            },
            .resolveBaseColor = [&nodeStorage, &nodeMaterials](Tina::Core::AssetId assetId) {
                for (Tina::Core::usize index = 0; index < nodeStorage.size(); ++index) {
                    if (nodeStorage[index].hasMaterial && nodeStorage[index].materialId == assetId) {
                        const auto& material = nodeMaterials[index];
                        return Tina::Render::RenderLinearColor{material.baseColorR, material.baseColorG,
                                                               material.baseColorB, material.baseColorA};
                    }
                }
                return Tina::Render::RenderLinearColor{};
            },
            .resolveAlphaMode = [&nodeStorage, &nodeAlphaModes](Tina::Core::AssetId assetId) {
                for (Tina::Core::usize index = 0; index < nodeStorage.size(); ++index) {
                    if (nodeStorage[index].hasMaterial &&
                        nodeStorage[index].materialId == assetId) {
                        return nodeAlphaModes[index];
                    }
                }
                return Tina::Render::Mesh3DAlphaMode::Opaque;
            },
            .resolveDoubleSided = [&nodeStorage, &nodeMaterials](Tina::Core::AssetId assetId) {
                for (Tina::Core::usize index = 0; index < nodeStorage.size(); ++index) {
                    if (nodeStorage[index].hasMaterial && nodeStorage[index].materialId == assetId) {
                        return nodeMaterials[index].doubleSided;
                    }
                }
                return false;
            },
        });
    if (!entities) {
        return Tina::Core::failure(std::move(entities.error()));
    }
    if (entities->size() != nodeStorage.size() ||
        world->entityCount() != nodeStorage.size()) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor World3D preview node count mismatch");
    }

    std::vector<World3DPreviewBinding> bindings;
    std::vector<World3DPreviewSkinnedPose> skinnedPoses;
    try {
        bindings.reserve(nodeStorage.size());
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "editor World3D preview binding allocation failed");
    }
    for (u32 index = 0; index < nodeStorage.size(); ++index) {
        const auto& node = nodeStorage[index];
        const Tina::Scene::EntityId entity = (*entities)[index];
        bindings.push_back({.stableNodeId = node.stableNodeId, .entity = entity});
        if (node.nodeKind ==
                   Tina::AssetFormat::PrefabNodeKind::SkinnedMesh3D && !playSessionActive()) {
            const auto* authored = world->skinnedMeshRenderer3D(entity);
            if (authored == nullptr) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "editor World3D preview SkinnedMesh3D component is unavailable");
            }
            // Editing uses bind pose; Play's shared runtime owns animated palettes.
            const Tina::Asset::CookedAssetFile* meshFile =
                assetResources_.system->tryGet(authored->mesh);
            if (meshFile == nullptr) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "editor World3D preview SkinnedMesh3D payload is unavailable");
            }
            auto palette = composeBindPosePalette(*meshFile);
            if (!palette) {
                return Tina::Core::failure(std::move(palette.error()));
            }
            try {
                skinnedPoses.push_back({.entity = entity, .palette = std::move(*palette)});
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::OutOfMemory,
                    "editor World3D preview skinned pose allocation failed");
            }
        }
    }
    Tina::Scene::EntityId gameCamera{};
    for (const Tina::Scene::EntityId entity : *entities) {
        const auto* authoredCamera = world->perspectiveCamera3D(entity);
        if (authoredCamera == nullptr || !authoredCamera->active) {
            continue;
        }
        gameCamera = entity;
    }
    if (auto status = world->updateWorldTransforms(); !status) {
        return status;
    }

    Tina::Math::Vec3 boundsMinimum{};
    Tina::Math::Vec3 boundsMaximum{};
    bool hasBounds = false;
    for (const Tina::Scene::EntityId entity : *entities) {
        const Tina::Scene::WorldTransform* transform = world->worldTransform(entity);
        if (transform == nullptr) {
            continue;
        }
        if (!hasBounds) {
            boundsMinimum = transform->position;
            boundsMaximum = transform->position;
            hasBounds = true;
            continue;
        }
        boundsMinimum.x = (std::min)(boundsMinimum.x, transform->position.x);
        boundsMinimum.y = (std::min)(boundsMinimum.y, transform->position.y);
        boundsMinimum.z = (std::min)(boundsMinimum.z, transform->position.z);
        boundsMaximum.x = (std::max)(boundsMaximum.x, transform->position.x);
        boundsMaximum.y = (std::max)(boundsMaximum.y, transform->position.y);
        boundsMaximum.z = (std::max)(boundsMaximum.z, transform->position.z);
    }
    const Tina::Math::Vec3 sceneCenter = hasBounds
        ? (boundsMinimum + boundsMaximum) * 0.5F
        : Tina::Math::Vec3{};
    const Tina::Math::Vec3 boundsExtent = hasBounds
        ? (boundsMaximum - boundsMinimum) * 0.5F
        : Tina::Math::Vec3{};
    const float boundsRadius = std::sqrt(
        (std::max)(0.0F, Tina::Math::dot(boundsExtent, boundsExtent)));
    const float cameraDistance = (std::max)(
        PreviewWorld3DCameraDistance, boundsRadius * 2.5F);
    constexpr float InitialPitchRadians = 0.32F;
    auto editorCameraEntity = world->createEntity({
        .position = {
            .x = sceneCenter.x,
            .y = sceneCenter.y + std::sin(InitialPitchRadians) * cameraDistance,
            .z = sceneCenter.z + std::cos(InitialPitchRadians) * cameraDistance,
        },
        .rotation = viewportOrbitRotation(0.0F, InitialPitchRadians),
    });
    if (!editorCameraEntity) {
        return Tina::Core::failure(std::move(editorCameraEntity.error()));
    }
    if (auto status = world->setPerspectiveCamera3D(
            *editorCameraEntity,
            Tina::Scene::PerspectiveCamera3D{
                .verticalFovDegrees = ViewportPerspectiveFovDegrees,
                .nearPlaneMeters = 0.1F,
                .farPlaneMeters = (std::max)(1000.0F, cameraDistance * 4.0F),
                .normalizedViewport = viewportNormalized_.value_or(
                    Tina::Render::RenderNormalizedViewport{}),
                .active = !playSessionActive(),
            });
        !status) {
        return status;
    }
    if (auto status = world->updateWorldTransforms(); !status) {
        return status;
    }
    const u32 selectedStableId = stableEntityIdForHierarchyItem(selectionKey_);
    auto probe = std::find_if(
        bindings.begin(), bindings.end(), [selectedStableId](const auto& binding) {
            return binding.stableNodeId == selectedStableId;
        });
    if (probe == bindings.end() && !bindings.empty()) {
        probe = bindings.begin();
    }
    const Tina::Scene::LocalTransform* probeTransform =
        probe != bindings.end() ? world->localTransform(probe->entity) : nullptr;

    ++counters_.runtimePreviewInstantiations;
    counters_.documentRevision = document3D_.revision();
    counters_.documentEntityCount = document3D_.nodeCount();
    counters_.documentUndoDepth = document3D_.undoDepth();
    counters_.documentRedoDepth = document3D_.redoDepth();
    counters_.cookPreviewBytes = playSessionActive()
                                     ? playSession_->canonicalBytes().size()
                                     : document3D_.payloadBytes().size();
    counters_.selectedTransformPositionX = 0.0F;
    counters_.selectedTransformPositionY = 0.0F;
    counters_.selectedTransformPositionZ = 0.0F;
    counters_.selectedTransformRotationXDegrees = 0.0F;
    counters_.selectedTransformRotationYDegrees = 0.0F;
    counters_.selectedTransformRotationZDegrees = 0.0F;
    counters_.selectedTransformScaleX = 1.0F;
    counters_.selectedTransformScaleY = 1.0F;
    counters_.selectedTransformScaleZ = 1.0F;
    if (probeTransform != nullptr) {
        counters_.selectedTransformPositionX = probeTransform->position.x;
        counters_.selectedTransformPositionY = probeTransform->position.y;
        counters_.selectedTransformPositionZ = probeTransform->position.z;
        const EulerDegrees probeRotation = eulerDegreesFromQuaternion(
            probeTransform->rotation.x, probeTransform->rotation.y,
            probeTransform->rotation.z, probeTransform->rotation.w);
        counters_.selectedTransformRotationXDegrees = probeRotation.x;
        counters_.selectedTransformRotationYDegrees = probeRotation.y;
        counters_.selectedTransformRotationZDegrees = probeRotation.z;
        counters_.selectedTransformScaleX = probeTransform->scale.x;
        counters_.selectedTransformScaleY = probeTransform->scale.y;
        counters_.selectedTransformScaleZ = probeTransform->scale.z;
    }
    std::unique_ptr<World3DPlayOwner> playCandidate;
    if (playSessionActive()) {
        if (!assetResources_.system)
            return Tina::Core::failure(Tina::Asset::AssetErrorCode::AssetNotReady, "World3D Play has no AssetSystem");
        playCandidate = std::make_unique<World3DPlayOwner>();
        Tina::Gameplay3D::Scene3DRuntimeConfig config{
            .animatorCapacity = Tina::AssetFormat::PrefabWire::MaxNodes,
            .fixedDeltaSeconds = static_cast<float>(playSession_->config().fixedStepSeconds),
            .memoryResource = &assetResources_.memory};
#if defined(TINA_HAS_PHYSICS3D)
        auto physics = Tina::Physics3D::PhysicsWorld3D::Create({
            .bodyCapacity = Tina::AssetFormat::PrefabWire::MaxNodes,
            .fixedDeltaSeconds = config.fixedDeltaSeconds});
        if (!physics) return Tina::Core::failure(std::move(physics.error()));
        playCandidate->physics.emplace(std::move(*physics));
#endif
        if (auto status = playCandidate->runtime.build(*world, *prefab, *entities, *assetResources_.system, config
#if defined(TINA_HAS_PHYSICS3D)
                , &*playCandidate->physics
#endif
            ); !status) return status;
    }
    if (auto status = releasePlayWorld3D(); !status) return status;
    if (auto status = releasePlayWorld2D(); !status) return status;
    releasePlayAnimators();
    previewWorld_.emplace(std::move(*world));
    playWorld3D_ = std::move(playCandidate);
    counters_.playAnimatorCount = playWorld3D_ ? playWorld3D_->runtime.stats().animatedCount : 0;
    previewBindings_.clear();
    preview3DBindings_ = std::move(bindings);
    preview3DSkinnedPoses_ = std::move(skinnedPoses);
    previewCamera2D_ = {};
    previewCamera3D_ = playSessionActive() ? gameCamera : *editorCameraEntity;
    previewRevision_ = playSessionActive()
                           ? playSession_->snapshot().sourceDocumentRevision
                           : document3D_.revision();
    previewResolvedMeshCount_ = resolvedMeshCount;
    counters_.catalogResolved3DMeshes = resolvedMeshCount;
    counters_.world3DWorkspaceReady = true;
    counters_.runtimePreviewValid = true;
    if (auto status = initializeOrApplyViewportNavigation(); !status) {
        return status;
    }
    return Tina::Core::success();
}

catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory, "World3D preview staging allocation failed");
}

auto EditorWorkspaceState::publishRuntimePreviewStatus(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    std::string statusPreview;
    if (playSessionActive()) {
        const auto& play = playSession_->snapshot();
        statusPreview += play.state == Tina::Editor::EditorPlayState::Paused
                             ? "Paused"
                             : "Playing";
        statusPreview += "  |  Tick ";
        statusPreview += std::to_string(play.simulationTickCount);
    } else {
        statusPreview += "Editing";
    }
    statusPreview += counters_.runtimePreviewValid ? "  |  Preview valid" : "  |  Preview invalid";
    statusPreview += "  |  Cook ";
    statusPreview += std::to_string(activeDocumentCanonicalByteCount());
    statusPreview += " B  |  Catalog ";
    statusPreview += assetResources_.projectCatalogConfigured
                         ? "project"
                         : (assetResources_.testFixtureCatalog ? "test fixture" : "empty");
    statusPreview += "  |  Resolved ";
    statusPreview += std::to_string(workspaceMode_ == WorkspaceMode::World2D
                                        ? previewResolvedSpriteCount_
                                        : previewResolvedMeshCount_);
    if (workspaceMode_ == WorkspaceMode::World2D) {
        statusPreview += " + ";
        statusPreview += std::to_string(counters_.tileMapEmittedSprites);
        statusPreview += " tiles";
    }
    return tree.setText(statusPreview_, statusPreview);
}

} // namespace Tina::EditorApp::WorkspaceInternal
