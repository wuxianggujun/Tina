set(TINA_ASSET_PUBLIC_HEADERS
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetFrameResourceResolver.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetErrors.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetHandle.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetStore.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetSystem.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetBundles.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetGpuUpload.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/RenderUploadQueue.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetRetirement.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetTypedViews.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetSpriteRender.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetGpuTexture.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetGpuShader.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetGpuEnvironmentMap.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/AssetGpuMesh.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/Mesh3DBindingRegistry.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/Mesh3DShaderOverride.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/ShaderBindingRegistry.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/Sprite2DBindingRegistry.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/FontBindingRegistry.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/TileMapInstance.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/TileMapNavigation2D.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/LocalizationTableLoad.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/TileMapStream.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/GridCollision.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/TileChunkView.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/TileChunkRender.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/TileChunkDirtyCache.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CharacterController2D.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogCook.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogChangePlan.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/GltfCook.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogFile.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogLoadOrder.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogLoadPlan.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogPackage.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogPackageChangeDetector.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogPackageWatcher.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogPackageLoad.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogPackagePublish.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogPackageSummary.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogPackageValidation.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CatalogSnapshot.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/MediaCook.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/SourceImportCapture.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/SourceImportPlan.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/SourceImportPipeline.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/SourceImportProbe.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CookedAssetBatch.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/asset/CookedAssetFile.hpp
)

set(TINA_ASSET_SOURCES
    AssetStore.cpp
    AssetSystem.cpp
    AssetBundles.cpp
    AssetGpuUpload.cpp
    RenderUploadQueue.cpp
    AssetRetirement.cpp
    AssetTypedViews.cpp
    AssetSpriteRender.cpp
    AssetGpuTexture.cpp
    AssetGpuShader.cpp
    AssetGpuEnvironmentMap.cpp
    AssetGpuMesh.cpp
    Mesh3DBindingRegistry.cpp
    Mesh3DShaderOverride.cpp
    ShaderBindingRegistry.cpp
    Sprite2DBindingRegistry.cpp
    FontBindingRegistry.cpp
    TileMapInstance.cpp
    TileMapNavigation2D.cpp
    LocalizationTableLoad.cpp
    TileMapStream.cpp
    GridCollision.cpp
    TileChunkView.cpp
    TileChunkRender.cpp
    TileChunkDirtyCache.cpp
    CharacterController2D.cpp
    CatalogCook.cpp
    CatalogChangePlan.cpp
    GltfFileSnapshot.cpp
    GltfCook.cpp
    MediaCook.cpp
    MediaPayloadCache.cpp
    MediaPayloadCache.hpp
    TextureDecode.cpp
    TextureDecode.hpp
    TextureImport.cpp
    BitmapFontCook.cpp
    BitmapFontCook.hpp
    AudioCook.cpp
    AudioCook.hpp
    TextureMipChain.cpp
    CatalogFile.cpp
    CatalogLoadOrder.cpp
    CatalogLoadPlan.cpp
    CatalogPackage.cpp
    CatalogPackageChangeDetector.cpp
    CatalogPackageWatcher.cpp
    CatalogPackageLoad.cpp
    CatalogPackagePublish.cpp
    CatalogPackagePublisher.hpp
    CatalogPackageSummary.cpp
    CatalogPackageValidation.cpp
    CatalogPackageValidator.hpp
    CatalogSnapshot.cpp
    SourceImportCapture.cpp
    SourceImportExecutor.cpp
    SourceImportPlan.cpp
    SourceImportPipeline.cpp
    SourceImportProbe.cpp
    CookedAssetBatch.cpp
    CookedAssetFile.cpp
    CookedAssetLoader.hpp
    CookedAnimationClip3DView.hpp
    CookedAudioClipView.hpp
    CookedMeshView.hpp
    CatalogPackagePath.hpp
)

add_library(tina_asset_types INTERFACE)
add_library(Tina::AssetTypes ALIAS tina_asset_types)
target_sources(tina_asset_types INTERFACE
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include/tina/asset/AssetFrameResourceResolver.hpp>"
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include/tina/asset/AssetHandle.hpp>"
)
target_compile_features(tina_asset_types INTERFACE cxx_std_23)
target_include_directories(tina_asset_types INTERFACE ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(tina_asset_types INTERFACE Tina::Core Tina::Render)

if (TINA_BUILD_PHYSICS2D)
    list(APPEND TINA_ASSET_PUBLIC_HEADERS
        ${PROJECT_SOURCE_DIR}/include/tina/asset/PhysicsNavigationSync2D.hpp
        ${PROJECT_SOURCE_DIR}/include/tina/asset/TileMapPhysicsSync.hpp)
    list(APPEND TINA_ASSET_SOURCES
        PhysicsNavigationSync2D.cpp
        TileMapPhysicsSync.cpp)
endif ()

tina_add_runtime_module(tina_asset
    ${TINA_ASSET_PUBLIC_HEADERS}
    ${TINA_ASSET_SOURCES}
    # MikkTSpace is compiled in rather than linked as a package, for the same reason cgltf and
    # stb_image are: a PRIVATE link to an imported target still lands in the installed export as
    # $<LINK_ONLY:mikktspace::mikktspace>, so every SDK consumer had to supply a package for a
    # tangent generator it never calls. Sources are unmodified upstream.
    ${PROJECT_SOURCE_DIR}/thirdparty/mikktspace/mikktspace.c
)
add_library(Tina::Asset ALIAS tina_asset)

# Upstream C compiled under Tina's own warning set. Scoped to the one source file so the
# suppressions cannot hide anything in Tina's code, matching thirdparty/CMakeLists.txt's
# handling of l-smash.
if(MSVC)
    set_source_files_properties(${PROJECT_SOURCE_DIR}/thirdparty/mikktspace/mikktspace.c
        PROPERTIES COMPILE_OPTIONS "/wd4100;/wd4127;/wd4244;/wd4245;/wd4267;/wd4456;/wd4701")
else()
    set_source_files_properties(${PROJECT_SOURCE_DIR}/thirdparty/mikktspace/mikktspace.c
        PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-sign-compare;-Wno-shadow;-Wno-misleading-indentation")
endif()

target_compile_features(tina_asset PUBLIC cxx_std_23)
target_include_directories(tina_asset PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_include_directories(tina_asset PRIVATE
    # Reaches src/core/io/PathUtil.hpp, the single definition of the path containment
    # predicates. It cannot live in include/tina/ because it names std::filesystem::path.
    ${PROJECT_SOURCE_DIR}/src
    ${PROJECT_SOURCE_DIR}/thirdparty/cgltf
    ${PROJECT_SOURCE_DIR}/thirdparty/stb
    ${PROJECT_SOURCE_DIR}/thirdparty/mikktspace
)
# Math is named explicitly rather than inherited through Tina::Physics2D, so the
# dependency does not silently disappear when that feature gate is off.
target_link_libraries(tina_asset
    PRIVATE Tina::Serialization
    PUBLIC Tina::Core Tina::Math Tina::AssetTypes Tina::AssetFormat Tina::Task Tina::Render Tina::Navigation2D Tina::Localization
    PRIVATE "$<BUILD_INTERFACE:Tina::ProjectOptions>" Tina::Audio
)
if (TINA_BUILD_PHYSICS2D)
    target_link_libraries(tina_asset PUBLIC Tina::Physics2D)
endif ()
set_target_properties(tina_asset PROPERTIES CXX_EXTENSIONS OFF)
